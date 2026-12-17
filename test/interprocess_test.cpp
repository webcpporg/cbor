// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <webcpp/cbor/parse.hpp>
#include <webcpp/cbor/serialize.hpp>

#include <boost/core/lightweight_test.hpp>
#include <boost/interprocess/allocators/allocator.hpp>
#include <boost/interprocess/managed_external_buffer.hpp>
#include <boost/interprocess/offset_ptr.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {
namespace cb = webcpp::cbor;
namespace ipc = boost::interprocess;
using segment = ipc::managed_external_buffer;
using allocator = ipc::allocator<std::byte, segment::segment_manager>;
using node = cb::basic_value<allocator>;
using buffer = std::array<std::byte, 65536>;
using bytes = std::vector<std::uint8_t>;

static_assert(std::is_same_v<allocator::pointer, ipc::offset_ptr<std::byte>>);

// The original document has a negative integer key and an array key [7, "x"].
// The latter points to tag 100 wrapping a map with a long string value.
bytes fixture() {
    bytes input{0xa2, 0x21, 0x58, 32};
    input.insert(input.end(), 32, 0x42);
    input.insert(input.end(), {
                                  0x82,
                                  7,
                                  0x61,
                                  'x',
                                  0xd8,
                                  100,
                                  0xa1,
                                  0x64,
                                  'n',
                                  'a',
                                  'm',
                                  'e',
                                  0x78,
                                  96,
                              });
    input.insert(input.end(), 96, 'a');
    return input;
}

void verify_owner(segment const& owner, node const& value) {
    BOOST_TEST(owner.belongs_to_segment(std::addressof(value)));
    BOOST_TEST(value.get_allocator().get_segment_manager() == owner.get_segment_manager());
}

void verify_text(segment const& owner, node const& value) {
    verify_owner(owner, value);
    auto const& text = value.as_string();
    BOOST_TEST(text.get_allocator().get_segment_manager() == owner.get_segment_manager());
    BOOST_TEST(owner.belongs_to_segment(text.get().data()));
}

node* verify(segment& owner, bool changed) {
    auto const [document, count] = owner.find<node>("root");
    if (!BOOST_TEST(document != nullptr && count == 1)) {
        return nullptr;
    }
    verify_owner(owner, *document);
    auto const& fields = document->as_map();
    if (!BOOST_TEST(fields.size() == (changed ? 3U : 2U))) {
        return nullptr;
    }
    BOOST_TEST(fields.get_allocator().get_segment_manager() == owner.get_segment_manager());
    auto const& data = fields.at(-2);
    verify_owner(owner, data);
    auto const& blob = data.as_bytes();
    BOOST_TEST(blob.get_allocator().get_segment_manager() == owner.get_segment_manager());
    BOOST_TEST(owner.belongs_to_segment(blob.data()));
    if (!BOOST_TEST(blob.size() == (changed ? 512U : 32U))) {
        return nullptr;
    }
    BOOST_TEST(std::all_of(blob.begin(), blob.begin() + 32, [](auto b) { return b == 0x42; }));
    BOOST_TEST(std::all_of(blob.begin() + 32, blob.end(), [](auto b) { return b == 0xff; }));
    auto const first = fields.begin();
    auto const& key = first[1].key();
    verify_owner(owner, key);
    auto const& elements = key.as_array();
    BOOST_TEST(elements.get_allocator().get_segment_manager() == owner.get_segment_manager());
    verify_owner(owner, elements.at(0));
    BOOST_TEST_EQ(elements.at(0).to_number<int>(), 7);
    auto const& label = elements.at(1);
    verify_text(owner, label);
    BOOST_TEST(label.as_string().get() == "x");
    auto const& tagged = fields.at(key);
    verify_owner(owner, tagged);
    BOOST_TEST_EQ(tagged.as_tag().number(), 100U);
    auto const& child = tagged.as_tag().value();
    verify_owner(owner, child);
    auto const& nested = child.as_map();
    if (!BOOST_TEST(nested.size() == 1)) {
        return nullptr;
    }
    verify_text(owner, nested.begin()->key());
    auto const& name = nested.at("name");
    verify_text(owner, name);
    auto const expected = std::string(96, 'a') + std::string(changed ? 256 : 0, 'b');
    BOOST_TEST(name.as_string().get() == expected);
    if (changed) {
        BOOST_TEST_EQ(fields.at(4).to_number<int>(), 99);
        verify_owner(owner, fields.at(4));
    }
    BOOST_TEST(owner.check_sanity());
    return document;
}

void mutate(node& root) {
    auto& fields = root.as_map();
    auto& blob = fields.at(-2).as_bytes();
    blob.resize(512);
    std::fill(blob.begin() + 32, blob.end(), 0xff);
    auto& tagged = fields.begin()[1].value().as_tag();
    auto& nested = tagged.value().as_map();
    auto& name = nested.at("name").as_string();
    BOOST_TEST(name.try_append(std::string(256, 'b')));
    // Force the vector to move its entries, including the immutable composite key.
    fields.reserve(16);
    auto const alloc = root.get_allocator();
    BOOST_TEST(fields.try_emplace(node(4, alloc), node(99, alloc)));
    auto const duplicate = fields.try_emplace(node(4, alloc), node(0, alloc));
    BOOST_TEST(!duplicate && duplicate.error().code == cb::errc::duplicate_key);
}

void relocate(buffer& source, buffer& destination) {
    // Move the entire quiescent segment, including its allocator metadata. Both
    // buffers share this executable's ABI. No individual C++ object is copied.
    std::ranges::copy(source, destination.begin());
    source.fill(std::byte{});
}

void failed_parse_releases_storage() {
    // Scenario: Rejected wire data cannot retain allocations in a long-lived segment.
    // Given a complete map key and a truncated nested string after dynamic allocations.
    alignas(64) buffer storage{};
    segment owner(ipc::create_only, storage.data(), storage.size());
    allocator const alloc(owner.get_segment_manager());
    auto input = fixture();
    input.pop_back();
    // When parsing reports the first missing octet in a nested map value.
    const auto failed = cb::try_parse(input, cb::read_options(), alloc);
    if (BOOST_TEST(failed.has_error())) {
        auto const& error = failed.error();
        BOOST_TEST(error.code == cb::errc::unexpected_eof);
        BOOST_TEST(error.offset == input.size());
        BOOST_TEST_EQ(error.path_size, 2U);
        BOOST_TEST(error.path[0].kind == cb::path_kind::map_value);
        BOOST_TEST_EQ(error.path[0].index, 1U);
        BOOST_TEST(error.path[1].kind == cb::path_kind::map_value);
        BOOST_TEST_EQ(error.path[1].index, 0U);
    }
    // Then the diagnostic remains readable after all temporary nodes have been released.
    BOOST_TEST(owner.check_sanity());
    BOOST_TEST(owner.all_memory_deallocated());
}

void relocatable_document() {
    // Scenario: The native DOM follows its managed segment to a different base.
    // Given a parsed document with nested and separately allocated payloads.
    alignas(64) buffer first{};
    alignas(64) buffer second{};
    const auto input = fixture();
    bytes edited;
    {
        segment owner(ipc::create_only, first.data(), first.size());
        allocator const alloc(owner.get_segment_manager());
        auto tree = cb::try_parse(input, cb::read_options(), alloc);
        if (!BOOST_TEST(tree.has_value())) {
            return;
        }
        owner.construct<node>("root")(std::move(*tree));
        auto const* document = verify(owner, false);
        if (document == nullptr) {
            return;
        }
        BOOST_TEST(cb::serialize(*document) == input);
    }
    // When reopened after erasing the original storage, then grown and serialized.
    relocate(first, second);
    {
        segment owner(ipc::open_only, second.data(), second.size());
        auto* document = verify(owner, false);
        if (document == nullptr) {
            return;
        }
        BOOST_TEST(cb::serialize(*document) == input);
        const auto available = owner.get_free_memory();
        mutate(*document);
        BOOST_TEST(owner.get_free_memory() < available);
        verify(owner, true);
        edited = cb::serialize(*document);
    }
    // Then the updated document survives a second relocation and releases all memory.
    relocate(second, first);
    {
        segment owner(ipc::open_only, first.data(), first.size());
        auto const* document = verify(owner, true);
        if (document == nullptr) {
            return;
        }
        BOOST_TEST(cb::serialize(*document) == edited);
        BOOST_TEST(cb::try_parse(edited).has_value());
        BOOST_TEST(owner.destroy<node>("root"));
        BOOST_TEST(owner.check_sanity());
        BOOST_TEST(owner.all_memory_deallocated());
    }
}
}  // namespace

int main() {
    failed_parse_releases_storage();
    relocatable_document();
    return boost::report_errors();
}
