// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <array>
#include <cstdint>
#include <iostream>
#include <webcpp/cbor/dom.hpp>

// tag::program[]
int main() {
    namespace cb = webcpp::cbor;
    // Jade get_blinding_key request with a synthetic script.
    constexpr std::array<std::uint8_t, 70> input{
        0xa3, 0x62, 0x69, 0x64, 0x63, 0x33, 0x36, 0x35, 0x66, 0x6d, 0x65, 0x74, 0x68, 0x6f,
        0x64, 0x70, 0x67, 0x65, 0x74, 0x5f, 0x62, 0x6c, 0x69, 0x6e, 0x64, 0x69, 0x6e, 0x67,
        0x5f, 0x6b, 0x65, 0x79, 0x66, 0x70, 0x61, 0x72, 0x61, 0x6d, 0x73, 0xa1, 0x66, 0x73,
        0x63, 0x72, 0x69, 0x70, 0x74, 0x56, 0x00, 0x14, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff,
    };
    auto request = cb::try_parse(input);
    if (!request) {
        return 1;
    }
    auto copy = *request;
    auto const params = copy.try_at("params");
    if (!params) {
        return 1;
    }
    auto const script = params->try_at("script");
    if (!script || !script->is_bytes() || script->get_bytes().size() != 22) {
        return 1;
    }
    script->get_bytes()[21] = 42;
    auto original = cb::try_serialize(*request);
    auto edited = cb::try_serialize(copy);
    if (!original || !edited || original->size() != input.size() ||
        edited->size() != input.size()) {
        return 1;
    }
    std::cout << "last octet " << static_cast<int>(original->back()) << " -> "
              << static_cast<int>(edited->back()) << '\n';
    return 0;
}

// end::program[]
