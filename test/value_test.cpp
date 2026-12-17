// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <webcpp/cbor/value.hpp>

#include <boost/core/lightweight_test.hpp>

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>
#include <utility>

namespace cb = webcpp::cbor;

namespace {
template <class Owner, class Key>
concept can_borrow_child =
    requires(Owner&& owner, Key const& key) { std::forward<Owner>(owner).try_at(key); };

static_assert(can_borrow_child<cb::value&, std::string_view>);
static_assert(can_borrow_child<cb::value const&, int>);
static_assert(!can_borrow_child<cb::array, int>);
static_assert(!can_borrow_child<cb::map, int>);
static_assert(!can_borrow_child<cb::value, int>);
static_assert(!can_borrow_child<cb::value const, std::size_t>);
static_assert(!can_borrow_child<cb::value, std::string_view>);
static_assert(!can_borrow_child<cb::value const, decltype("id")>);

void exact_numbers() {
    // Scenario: Exact extraction is distinct from conversion.
    // Given an integer outside the range of signed 64-bit types.
    cb::value v = cb::integer{.negative = true, .argument = UINT64_MAX};
    // When reading the mathematical value and converting to double.
    auto const i = v.try_as_integer();
    // Then the full negative argument survives and rounding is rejected.
    BOOST_TEST(i && i->negative && i->argument == UINT64_MAX);
    BOOST_TEST(!v.try_to_number<std::int64_t>());
    auto const limit = v.try_to_number<double>();
    BOOST_TEST(limit && *limit == -0x1p64);
    v = 9007199254740993ULL;
    BOOST_TEST(!v.try_to_number<double>());
    v = -1;
    BOOST_TEST(!v.try_to_number<unsigned>());
    v = 42.5;
    BOOST_TEST(!v.try_to_number<int>());
    v = 0x1p64;
    BOOST_TEST(!v.try_to_number<std::uint64_t>());
    v = 42.0;
    auto const integral = v.try_to_number<int>();
    BOOST_TEST(integral && *integral == 42);
    if (!BOOST_TEST(v.try_emplace_floating_point({cb::float_width::binary16, 0x8000}))) {
        return;
    }
    BOOST_TEST(!v.try_emplace_floating_point({cb::float_width::binary16, 0x10000}));
    BOOST_TEST_EQ(v.get_floating_point().bits, 0x8000U);
}

void typed_keys() {
    // Scenario: Editing a copy of a map preserves types.
    // Given numeric, text and binary keys with the same printed form.
    cb::value v;
    auto& m = v.emplace_map();
    auto text = cb::text_string::try_make("1");
    if (!BOOST_TEST(text.has_value())) {
        return;
    }
    BOOST_TEST(m.try_emplace(1, 7));
    BOOST_TEST(m.try_emplace(*text, 8));
    BOOST_TEST(m.try_emplace(cb::byte_string{0x31}, 9));
    BOOST_TEST(!m.try_emplace(1U, 0));
    BOOST_TEST(!v.try_at(1));
    auto const by_text = v.try_at("1");
    BOOST_TEST(by_text && by_text->is_integer() && by_text->get_integer().argument == 8);
    // When the integer member is replaced in a copy.
    auto copy = v;
    auto const member = copy.get_map().try_at(1);
    if (!BOOST_TEST(member.has_value())) {
        return;
    }
    *member = false;
    // Then the other two members and original still exist.
    auto const original = m.try_at(1);
    BOOST_TEST(original && original->is_integer() && original->get_integer().argument == 7U);
    BOOST_TEST_EQ(copy.get_map().size(), 3U);
    BOOST_TEST(copy != v);
    BOOST_TEST(m.try_emplace(cb::array{1, 2}, 42));
    BOOST_TEST(m.contains(cb::array{1, 2}));
    BOOST_TEST(m.try_emplace(0.0, true));
    BOOST_TEST(!m.try_emplace(-0.0, false));
    BOOST_TEST(m.try_emplace(0, 0));
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    cb::value credentials = cb::map{{-2, cb::byte_string{0, 255}}, {3, -7}, {"id", "jade"}};
    auto const& fields = credentials.as_map();
    auto const& coordinate = fields.at(-2).as_bytes();
    auto const& id = credentials.at("id").as_string();
    BOOST_TEST_EQ(coordinate.size(), 2U);
    BOOST_TEST_EQ(fields.at(3).to_number<int>(), -7);
    BOOST_TEST(id.get() == "jade");
#endif
}

void move_from_child() {
    // Scenario: A child replaces its enclosing document without dangling references.
    // Given a nested value with a separately allocated byte payload.
    cb::value root = cb::array{cb::byte_string{1, 2, 3}};
    auto const child = root.try_at(0);
    if (!BOOST_TEST(child.has_value())) {
        return;
    }
    // When the child becomes the root.
    root = std::move(*child);
    // Then its payload survives the destruction of the enclosing array.
    BOOST_TEST(root.is_bytes() && root.get_bytes().size() == 3U && root.get_bytes()[2] == 3U);
}

void mutation_contracts() {
    // Scenario: Editing payloads cannot invalidate UTF-8 or floating-point metadata.
    // Given a valid text value and an incomplete trailing code point.
    cb::value v;
    auto& text = v.emplace_string();
    BOOST_TEST(text.try_append("id"));
    // When a visitor attempts to append the incomplete code point.
    auto const changed = cb::visit(
        [](auto& payload) {
            using type = std::remove_cvref_t<decltype(payload)>;
            if constexpr (std::same_as<type, cb::float_bits>) {
                static_assert(std::is_const_v<std::remove_reference_t<decltype(payload)>>);
            }
            if constexpr (std::same_as<type, cb::text_string>) {
                return payload.try_append("\xc2").has_value();
            } else {
                return true;
            }
        },
        v);
    // Then the failed edit preserves the previous payload.
    BOOST_TEST(!changed && text.get() == "id");
    BOOST_TEST(v.is_primitive() && !v.is_structured());
    cb::value other = cb::array{1};
    v.swap(other);
    BOOST_TEST(v.is_structured() && v.is_array());
    BOOST_TEST(other.is_string() && other.get_string().get() == "id");
    BOOST_TEST_EQ(cb::visit(
                      [](auto const& item) {
                          return std::is_same_v<std::remove_cvref_t<decltype(item)>, cb::array> ? 1
                                                                                                : 0;
                      },
                      std::as_const(v)),
                  1);
    auto& map = v.emplace_map();
    BOOST_TEST(v.is_structured() && !v.is_primitive());
    map.insert_or_assign(1, 2);
    map.insert_or_assign(1, 3);
    BOOST_TEST_EQ(map.size(), 1U);
    BOOST_TEST(map.contains(1));
    BOOST_TEST(map.erase(1) && !map.erase(1));
}

void payloads() {
    // Scenario: Structure is determined by the outer kind.
    // Given a tag containing a binary child.
    cb::value v;
    BOOST_TEST(v.is_null());
    v.emplace_tag(24, cb::byte_string{0, 255});
    // When inspecting the tag then replacing it with an array.
    BOOST_TEST(v.is_structured() && v.is_tag());
    auto const& child = v.get_tag().value();
    BOOST_TEST(child.is_bytes());
    auto& a = v.emplace_array();
    a.push_back(cb::undefined);
    // Then null, undefined, malformed text and simple values stay distinct.
    auto const first = v.try_at(0);
    BOOST_TEST(first && first->is_undefined());
    BOOST_TEST(!v.try_at(-1));
    BOOST_TEST(!v.try_as_null());
    BOOST_TEST(!cb::text_string::try_make("\xff"));
    BOOST_TEST(!cb::simple_value::try_make(22));
    BOOST_TEST(!cb::simple_value::try_make(31));
    BOOST_TEST(!cb::simple_value::try_make(257));
    BOOST_TEST(cb::simple_value::try_make(255));
}
}  // namespace

int main() {
    exact_numbers();
    typed_keys();
    move_from_child();
    mutation_contracts();
    payloads();
    return boost::report_errors();
}
