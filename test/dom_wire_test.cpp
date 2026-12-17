// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <webcpp/cbor/dom.hpp>
#include <webcpp/cbor/validate.hpp>

#include <boost/core/lightweight_test.hpp>

#include "corpus_data.hpp"
#include "test_trace.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <memory_resource>
#include <string_view>
#include <utility>
#include <vector>

namespace {
namespace cb = webcpp::cbor;

void preserve_payloads_and_materialize_fragments() {
    // Scenario: owned binary data, nested tags and numbers survive transport fragmentation.
    // Given a tagged indefinite map, split Unicode, empty chunks and full-width numbers.
    // When each transport byte is overwritten immediately after it is consumed.
    // Then the completed document owns its content and emits definite lengths.
    const auto input = corpus::unhex(
        "d9d9f7bf215f404200ffff61789f3bfffffffffffffffff97d01f7f3f820f4f5f6"
        "d864c18161717f60"
        "62c2a26121ffffff");
    const auto expected = corpus::unhex(
        "d9d9f7a2214200ff61788a3bfffffffffffffffff97d01f7f3f820f4f5f6"
        "d864c181617163c2a221");
    cb::stream_parser parser;
    for (auto byte : input) {
        const auto written = parser.write({&byte, 1});
        byte = 0;
        if (!BOOST_TEST(written.has_value())) {
            return;
        }
        BOOST_TEST_EQ(*written, 1U);
    }
    BOOST_TEST(parser.done());
    BOOST_TEST(parser.finish().has_value());
    BOOST_TEST(parser.finish().has_value());
    auto tree = parser.try_release();
    if (!BOOST_TEST(tree.has_value())) {
        return;
    }
    BOOST_TEST(!parser.done());
    BOOST_TEST(parser.try_release().has_error());
    auto actual = cb::try_serialize(*tree);
    if (BOOST_TEST(actual.has_value())) {
        BOOST_TEST(*actual == expected);
    }
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    BOOST_TEST(cb::serialize(cb::parse(input)) == expected);
#endif
}

void stream_framing_and_recovery() {
    // Scenario: a framed channel distinguishes a prefix from a complete document.
    // Given a partial header, an unconsumed second root and a parser reset.
    // When an unexpected EOF or trailing bytes poison the parser.
    // Then the original failure survives until reset and no partial value can escape.
    cb::stream_parser parser;
    BOOST_TEST(parser.try_release().has_error());
    const std::array<std::uint8_t, 2> input{0x18, 42};
    BOOST_TEST(parser.write({input.data(), 1}).has_value());
    BOOST_TEST(!parser.done());
    const auto end = parser.finish();
    if (!BOOST_TEST(end.has_error())) {
        return;
    }
    BOOST_TEST(end.error().code == cb::errc::unexpected_eof);
    BOOST_TEST(end.error().offset == 1U);
    const auto again = parser.write(input);
    if (BOOST_TEST(again.has_error())) {
        BOOST_TEST(again.error().code == end.error().code);
    }
    parser.reset();
    const std::array<std::uint8_t, 2> two{0, 1};
    auto prefix = parser.write_some(two);
    if (!BOOST_TEST(prefix.has_value())) {
        return;
    }
    BOOST_TEST_EQ(prefix->consumed, 1U);
    BOOST_TEST(prefix->status == cb::parse_status::item_complete);
    BOOST_TEST(parser.try_release().has_value());
    parser.reset();
    const auto whole = parser.write(two);
    if (BOOST_TEST(whole.has_error())) {
        BOOST_TEST(whole.error().code == cb::errc::trailing_data);
        BOOST_TEST(whole.error().offset == 1U);
    }
    BOOST_TEST(parser.try_release().has_error());
    parser.reset();
    BOOST_TEST(parser.write(input).has_value());
    const auto extra = parser.write(two);
    if (BOOST_TEST(extra.has_error())) {
        BOOST_TEST(extra.error().code == cb::errc::trailing_data);
        BOOST_TEST(extra.error().offset == 2U);
    }
    parser.reset();
    BOOST_TEST(parser.write(input).has_value());
    auto item = parser.try_release();
    if (BOOST_TEST(item.has_value() && item->is_integer())) {
        BOOST_TEST_EQ(item->get_integer().argument, 42U);
    }
}

void duplicate_keys_have_locations() {
    // Scenario: key identity is independent of argument width or string fragmentation.
    // Given duplicate keys inside a map nested in an array.
    // When the second key is completely decoded.
    // Then its initial byte, slot and structural parent are reported.
    constexpr auto cases = std::to_array<std::pair<std::string_view, std::size_t>>({
        {"81a20100180101", 4},
        {"81a26161007f6161ff01", 5},
        {"81a28101009f1801ff01", 5},
        {"81a2c10100c1180101", 5},
    });
    for (auto const& [hex, offset] : cases) {
        const auto tree = cb::try_parse(corpus::unhex(hex));
        if (!BOOST_TEST(tree.has_error())) {
            continue;
        }
        auto const& error = tree.error();
        BOOST_TEST(error.code == cb::errc::duplicate_key);
        BOOST_TEST(error.offset == offset);
        BOOST_TEST(error.item_offset == offset);
        BOOST_TEST_EQ(error.path_size, 2U);
        BOOST_TEST(error.path[0].kind == cb::path_kind::array_element);
        BOOST_TEST(error.path[1].kind == cb::path_kind::map_key);
        BOOST_TEST_EQ(error.path[1].index, 1U);
    }
}

void deterministic_maps_and_limits() {
    // Scenario: deterministic profiles sort complete keys at every nesting level.
    // Given an unsorted map inside a composite key and different key lengths.
    // When profile serialization is requested.
    // Then ordering and float shortening affect the output but never the document.
    const auto raw = corpus::unhex("a3a201020003f93c0020fb3ff0000000000000181800");
    auto tree = cb::try_parse(raw);
    if (!BOOST_TEST(tree.has_value())) {
        return;
    }
    constexpr auto core = cb::encoding_profile::rfc8949_core_deterministic;
    constexpr auto length = cb::encoding_profile::rfc8949_length_first;
    constexpr auto profiles = std::to_array<std::pair<cb::encoding_profile, std::string_view>>({
        {core, "a318180020f93c00a200030102f93c00"},
        {length, "a320f93c00181800a200030102f93c00"},
    });
    for (auto const& [profile, expected] : profiles) {
        auto bytes = cb::try_serialize(*tree, {.profile = profile});
        if (BOOST_TEST(bytes.has_value())) {
            BOOST_TEST(*bytes == corpus::unhex(expected));
            BOOST_TEST(cb::views::validate(*bytes, {}, {.profile = profile}).has_value());
        }
    }
    const auto preserved = cb::try_serialize(*tree);
    BOOST_TEST(preserved && *preserved == raw);
    const auto shallow = cb::try_serialize(*tree, {.max_depth = 1});
    const auto full = cb::try_serialize(*tree, {.max_output_bytes = 2});
    const auto limited = cb::try_parse(raw, {.max_depth = 1});
    BOOST_TEST(!shallow && shallow.error().code == cb::errc::depth_limit);
    BOOST_TEST(!full && full.error().code == cb::errc::size_limit);
    BOOST_TEST(!limited && limited.error().code == cb::errc::depth_limit);
}

void allocation_domains_for_input_and_output() {
    // Scenario: a caller can supply independent memory resources.
    // Given an array containing a map and a tagged byte string.
    // When parsing and deterministic serialization use separate allocation domains.
    // Then the root and the final output identify the requested resources.
    const auto input = corpus::unhex("81a26162d8644200ff616101");
    std::pmr::monotonic_buffer_resource first;
    std::pmr::monotonic_buffer_resource second;
    const std::pmr::polymorphic_allocator<std::byte> document(&first);
    const std::pmr::polymorphic_allocator<std::uint8_t> bytes(&second);
    auto tree = cb::try_parse(input, cb::read_options(), document);
    if (!BOOST_TEST(tree.has_value())) {
        return;
    }
    BOOST_TEST(tree->get_allocator().resource() == &first);
    auto const& map = tree->get_array()[0].get_map();
    const auto from_array = cb::try_serialize(tree->get_array());
    const auto from_map = cb::try_serialize(map);
    auto const& tag = map.begin()->value().get_tag();
    const auto from_tag = cb::try_serialize(tag);
    BOOST_TEST(from_array && *from_array == input);
    BOOST_TEST(from_map && *from_map == corpus::unhex("a26162d8644200ff616101"));
    BOOST_TEST(from_tag && *from_tag == corpus::unhex("d8644200ff"));
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    BOOST_TEST(cb::serialize(tree->get_array()) == input);
#endif
    for (auto const& pair : map) {
        auto const& key = pair.key();
        auto const& value = pair.value();
        auto const& text = key.get_string();
        BOOST_TEST(key.get_allocator().resource() == &first);
        BOOST_TEST(value.get_allocator().resource() == &first);
        BOOST_TEST(text.get_allocator().resource() == &first);
    }
    auto const& binary = tag.value().get_bytes();
    BOOST_TEST(binary.get_allocator().resource() == &first);
    auto output = cb::try_serialize(
        *tree, {.profile = cb::encoding_profile::rfc8949_core_deterministic}, bytes);
    if (!BOOST_TEST(output.has_value())) {
        return;
    }
    BOOST_TEST(output->get_allocator().resource() == &second);
    BOOST_TEST(std::ranges::equal(*output, corpus::unhex("81a26161016162d8644200ff")));
}

void combined_depth_and_hostile_lengths() {
    // Scenario: no allocation trusts an advertised length before payload bytes arrive.
    // Given 64 tag and array pairs and two impossible container lengths.
    // When the owning-depth limit is reached and then exceeded by an extra tag.
    // Then the boundary succeeds and the first extra level has a physical location.
    std::vector<std::uint8_t> nested;
    for (std::size_t i = 0; i < 64; ++i) {
        nested.push_back(0xc0);
        nested.push_back(0x81);
    }
    nested.push_back(0);
    auto tree = cb::try_parse(nested);
    if (BOOST_TEST(tree.has_value())) {
        auto output = cb::try_serialize(*tree);
        BOOST_TEST(output && *output == nested);
    }
    nested.back() = 0xc0;
    nested.push_back(0);
    const auto exceeded = cb::try_parse(nested);
    if (BOOST_TEST(exceeded.has_error())) {
        BOOST_TEST(exceeded.error().code == cb::errc::depth_limit);
        BOOST_TEST(exceeded.error().offset == 128U);
    }
    for (auto const* hex : {"9bffffffffffffffff", "bbffffffffffffffff"}) {
        const auto failed = cb::try_parse(corpus::unhex(hex));
        BOOST_TEST(!failed && failed.error().code == cb::errc::unexpected_eof);
    }
}

void corpus_and_stream_agree() {
    // Scenario: the owning parser uses the same full-framing rules as the SAX engine.
    // Given the pinned RFC and QCBOR corpus.
    // When whole inputs and one-byte fragments are read and emitted again.
    // Then valid values round-trip and malformed input cannot expose a partial tree.
    cb::stream_parser parser;
    for (auto const& fixture : corpus::cases) {
        const auto bytes = corpus::unhex(fixture.hex);
        const auto tree = cb::try_parse(bytes);
        // Semantic interpretation is opt-in. Structurally valid tags remain opaque.
        const bool accepted = fixture.accepted || fixture.semantic;
        BOOST_TEST_EQ(tree.has_value(), accepted);
        parser.reset();
        for (auto const& byte : bytes) {
            if (!parser.write({&byte, 1})) {
                break;
            }
        }
        BOOST_TEST_EQ(parser.finish().has_value(), accepted);
        auto fragmented = parser.try_release();
        if (!tree || !BOOST_TEST(fragmented.has_value())) {
            continue;
        }
        const auto written = cb::try_serialize(*tree);
        auto split = cb::try_serialize(*fragmented);
        if (!BOOST_TEST(written && split)) {
            continue;
        }
        BOOST_TEST(*written == *split);
        const auto parsed = cb::try_parse(*written);
        if (BOOST_TEST(parsed.has_value())) {
            auto encoded = cb::try_serialize(*parsed);
            BOOST_TEST(encoded && *encoded == *written);
        }
    }
}
}  // namespace

int main() {
    preserve_payloads_and_materialize_fragments();
    stream_framing_and_recovery();
    duplicate_keys_have_locations();
    deterministic_maps_and_limits();
    allocation_domains_for_input_and_output();
    combined_depth_and_hostile_lengths();
    corpus_and_stream_agree();
    return boost::report_errors();
}
