// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <webcpp/cbor/dom.hpp>

#include <boost/core/lightweight_test.hpp>

#include <array>
#include <cstddef>
#include <map>
#include <string>
#include <vector>

namespace cb = webcpp::cbor;

namespace {
struct algorithm {
    int label;
};
}  // namespace

template <>
struct webcpp::cbor::value_traits<algorithm> {
    static cb::result<cb::value> from(algorithm item, cb::value_allocator const& allocator) {
        return cb::value(item.label, allocator);
    }

    static cb::result<algorithm> to(cb::value const& value) {
        auto number = value.try_to_number<int>();
        if (!number) {
            return number.error();
        }
        return algorithm{.label = *number};
    }
};

namespace {
void text_and_bytes() {
    // Scenario: exact extraction of owned text and binary strings.
    // Given equivalent octets represented by distinct CBOR kinds.
    auto const text = cb::try_value_from(std::string("id"));
    if (!BOOST_TEST(text.has_value())) {
        return;
    }
    cb::value const bytes = cb::byte_string{0x69, 0x64};
    // When the native conversions select the matching or opposite kind.
    auto const as_text = cb::try_value_to<std::string>(*text);
    auto const as_bytes = cb::try_value_to<cb::byte_string>(bytes);
    auto const wrong_text = cb::try_value_to<std::string>(bytes);
    auto const wrong_bytes = cb::try_value_to<cb::byte_string>(*text);
    // Then only matching kinds succeed and each mismatch retains its diagnostic.
    BOOST_TEST(as_text && *as_text == "id");
    BOOST_TEST(as_bytes && *as_bytes == bytes.get_bytes());
    BOOST_TEST(!wrong_text && wrong_text.error().code == cb::errc::type_mismatch);
    BOOST_TEST(!wrong_bytes && wrong_bytes.error().code == cb::errc::type_mismatch);
}
}  // namespace

int main() {
    text_and_bytes();
    // Scenario: a protocol type delegates its numeric bounds to the DOM.
    // Given a signed COSE algorithm label.
    auto custom = cb::try_value_from(algorithm{.label = -7});
    // When the caller extracts the customized type.
    if (BOOST_TEST(custom.has_value())) {
        auto restored = cb::try_value_to<algorithm>(*custom);
        // Then the signed label survives and a fractional label fails.
        BOOST_TEST(restored && restored->label == -7);
        BOOST_TEST(!cb::try_value_to<algorithm>(cb::value(0.5)));
    }

    // Scenario: null is independent of pointer and text representations.
    // Given an absent item and an invalid C string.
    char const* const missing = nullptr;
    // When converting either to an owning node.
    auto const null = cb::try_value_from(nullptr);
    auto const invalid = cb::try_value_from(missing);
    // Then only the null literal yields a CBOR null.
    BOOST_TEST(null && null->is_null());
    BOOST_TEST(!invalid && invalid.error().code == cb::errc::unsupported_representation);

    // Scenario: native collections keep typed labels and exact binary fields.
    // Given an ordered map of binary coordinates.
    using coordinate = std::vector<std::byte>;
    using fields = std::map<int, coordinate>;
    fields const source{{-2, {std::byte{0}, std::byte{255}}}, {-3, {std::byte{42}}}};
    // When a user converts a document in memory without an intermediate wire encoding.
    auto tree = cb::try_value_from(source);
    if (BOOST_TEST(tree.has_value())) {
        auto restored = cb::try_value_to<fields>(*tree);
        // Then bytes remain binary and the original data is recovered.
        auto const coordinate_x = tree->get_map().try_at(-2);
        BOOST_TEST(coordinate_x && coordinate_x->is_bytes());
        BOOST_TEST(restored && *restored == source);
        BOOST_TEST(!cb::try_value_to<std::vector<int>>(*tree));
    }
    // Scenario: Binary data is copied only into a destination of the requested size.
    // Given two octets including a zero byte.
    using fixed = std::array<std::byte, 2>;
    fixed const expected{std::byte{0}, std::byte{255}};
    // When the destination is a fixed array of equal or smaller size.
    cb::value const binary = cb::byte_string{0, 255};
    auto const same_size = cb::try_value_to<fixed>(binary);
    auto const smaller = cb::try_value_to<std::array<std::byte, 1>>(binary);
    // Then the equal-sized copy succeeds and the smaller one fails without truncation.
    BOOST_TEST(same_size && *same_size == expected);
    BOOST_TEST(!smaller && smaller.error().code == cb::errc::size_limit);
    auto empty = cb::try_value_from(std::string{});
    BOOST_TEST(empty && empty->is_string());
    auto list = cb::try_value_from(std::vector<int>{1, 2, 3});
    BOOST_TEST(list && list->is_array());
    if (list) {
        auto v = cb::try_value_to<std::vector<int>>(*list);
        BOOST_TEST(v && v->size() == 3 && v->back() == 3);
    }
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    BOOST_TEST(cb::value_to<fields>(cb::value_from(source)) == source);
#endif
    return boost::report_errors();
}
