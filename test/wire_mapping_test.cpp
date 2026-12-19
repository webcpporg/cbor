// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

// The shared Wire schema applied to CBOR: profile key orders, text versus
// byte strings, integer keys, lazy errors and closed records.

#include <webcpp/cbor/adapters/wire.hpp>

#include <boost/core/lightweight_test.hpp>
#include <boost/describe.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace cbor = webcpp::cbor;
namespace wire = webcpp::wire;
using boost::system::error_code;

namespace model {
struct file_entry {
    std::string name;
    std::uint64_t size{};
    bool operator==(file_entry const&) const = default;
};
BOOST_DESCRIBE_STRUCT(file_entry, (), (name, size))

struct sample {
    std::int8_t small{};
    double ratio{};
    bool flag{};
    std::vector<std::byte> blob;
    std::vector<std::int64_t> numbers;
    std::map<std::int64_t, std::string> by_id;
    bool operator==(sample const&) const = default;
};
BOOST_DESCRIBE_STRUCT(sample, (), (small, ratio, flag, blob, numbers, by_id))

struct renamed {
    int a{};
    bool operator==(renamed const&) const = default;
};
BOOST_DESCRIBE_STRUCT(renamed, (), (a))
}  // namespace model

template <>
inline constexpr std::string_view webcpp::wire::field_name<&model::file_entry::size> = "length";
template <>
inline constexpr std::string_view webcpp::wire::field_name<&model::renamed::a> = "shared";
template <>
inline constexpr std::string_view webcpp::cbor::adapters::field_name<&model::renamed::a> = "cbor";

namespace {

std::vector<std::uint8_t> hex(std::string_view text) {
    std::vector<std::uint8_t> out;
    for (std::size_t i = 0; i + 1 < text.size();) {
        if (text[i] == ' ') {
            ++i;
            continue;
        }
        out.push_back(static_cast<std::uint8_t>(std::stoi(std::string(text.substr(i, 2)), nullptr, 16)));
        i += 2;
    }
    return out;
}

template <class T>
std::vector<std::uint8_t> encode(T const& value, cbor::encoding_profile profile) {
    std::array<std::uint8_t, 4096> keys{};
    error_code ec;
    auto bytes = cbor::adapters::encode(value, ec, {.profile = profile},
                                        {.key_bytes = cbor::writable_bytes(keys)});
    BOOST_TEST(!ec);
    return bytes;
}

template <class T>
T decode(std::vector<std::uint8_t> const& bytes, error_code& ec) {
    T out{};
    auto document = cbor::views::read(cbor::bytes_view(bytes));
    if (!document) {
        ec = document.error().code;
        return out;
    }
    cbor::adapters::project(document->root(), out, ec);
    return out;
}

void record_orders() {
    model::file_entry const entry{"demo", 42};
    auto const expected = hex("a2 64 6e 61 6d 65 64 64 65 6d 6f 66 6c 65 6e 67 74 68 18 2a");
    BOOST_TEST(encode(entry, cbor::encoding_profile::rfc8949_core_deterministic) == expected);
    BOOST_TEST(encode(entry, cbor::encoding_profile::rfc8949_length_first) == expected);
    BOOST_TEST(encode(entry, cbor::encoding_profile::general) == expected);
    error_code ec;
    BOOST_TEST(decode<model::file_entry>(expected, ec) == entry);
    BOOST_TEST(!ec);
}

void mixed_integer_keys() {
    // 24 encodes as 18 18 and -1 as 20: core deterministic puts 24 first,
    // length-first puts -1 first.
    std::map<std::int64_t, int> const keys{{24, 1}, {-1, 2}};
    BOOST_TEST(encode(keys, cbor::encoding_profile::rfc8949_core_deterministic) ==
               hex("a2 18 18 01 20 02"));
    BOOST_TEST(encode(keys, cbor::encoding_profile::rfc8949_length_first) ==
               hex("a2 20 02 18 18 01"));
}

void unordered_iteration_independence() {
    std::unordered_map<std::string, int> a, b;
    for (int i = 0; i < 64; ++i)
        a.emplace("k" + std::to_string(i), i);
    for (int i = 63; i >= 0; --i)
        b.emplace("k" + std::to_string(i), i);
    BOOST_TEST(encode(a, cbor::encoding_profile::rfc8949_core_deterministic) ==
               encode(b, cbor::encoding_profile::rfc8949_core_deterministic));
}

void round_trip_leaves() {
    model::sample const value{
        -128, -0.0, true, {std::byte{0}, std::byte{0xff}}, {-1, 0, 1}, {{-5, "x"}, {7, "y"}}};
    for (auto profile : {cbor::encoding_profile::general,
                         cbor::encoding_profile::rfc8949_core_deterministic}) {
        auto bytes = encode(value, profile);
        error_code ec;
        auto back = decode<model::sample>(bytes, ec);
        BOOST_TEST(!ec);
        BOOST_TEST(back == value);
        BOOST_TEST(std::signbit(back.ratio));
    }
}

void precedence() {
    // The CBOR override wins over the shared name.
    BOOST_TEST(encode(model::renamed{1}, cbor::encoding_profile::general) ==
               hex("a1 64 63 62 6f 72 01"));
}

void integer_key_is_not_text() {
    // {1: "demo", "length": 42} must not match the "name" field.
    error_code ec;
    decode<model::file_entry>(hex("a2 01 64 64 65 6d 6f 66 6c 65 6e 67 74 68 18 2a"), ec);
    BOOST_TEST(ec == cbor::errc::type_mismatch);
}

void closed_records() {
    error_code ec;
    // Missing "length".
    decode<model::file_entry>(hex("a1 64 6e 61 6d 65 64 64 65 6d 6f"), ec);
    BOOST_TEST(ec == wire::errc::missing_field);
    // Duplicate "name".
    decode<model::file_entry>(hex("a3 64 6e 61 6d 65 61 61 64 6e 61 6d 65 61 62 66 6c 65 6e 67 74 68 01"), ec);
    BOOST_TEST(ec == cbor::errc::duplicate_key);
    // Unknown "x".
    decode<model::file_entry>(
        hex("a3 64 6e 61 6d 65 61 61 66 6c 65 6e 67 74 68 01 61 78 01"), ec);
    BOOST_TEST(ec == wire::errc::unknown_field);
    // Out of range for an unsigned target.
    decode<model::file_entry>(hex("a2 64 6e 61 6d 65 61 61 66 6c 65 6e 67 74 68 20"), ec);
    BOOST_TEST(ec == cbor::errc::number_out_of_range);
    // A lazily discovered malformed descendant: truncated text.
    decode<model::file_entry>(hex("a2 64 6e 61 6d 65 65 64 65"), ec);
    BOOST_TEST(ec);
}

void text_versus_bytes() {
    // A byte string never initializes std::string.
    error_code ec;
    decode<model::file_entry>(hex("a2 64 6e 61 6d 65 41 61 66 6c 65 6e 67 74 68 01"), ec);
    BOOST_TEST(ec == cbor::errc::type_mismatch);
    // Invalid UTF-8 is refused on output.
    model::file_entry bad{"\xff", 1};
    std::array<std::uint8_t, 64> keys{};
    (void)cbor::adapters::encode(bad, ec, {}, {.key_bytes = cbor::writable_bytes(keys)});
    BOOST_TEST(ec == cbor::errc::invalid_utf8);
}

}  // namespace

int main() {
    record_orders();
    mixed_integer_keys();
    unordered_iteration_independence();
    round_trip_leaves();
    precedence();
    integer_key_is_not_text();
    closed_records();
    text_versus_bytes();
    return boost::report_errors();
}
