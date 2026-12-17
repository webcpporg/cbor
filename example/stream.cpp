// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <array>
#include <cstdint>
#include <iostream>
#include <vector>
#include <webcpp/cbor/dom.hpp>

// tag::program[]
int main() {
    namespace cb = webcpp::cbor;
    // The second sample's argument is in the next transport buffer.
    constexpr std::array<std::uint8_t, 3> first{0x83, 1, 0x18};
    constexpr std::array<std::uint8_t, 2> last{42, 3};
    cb::stream_parser parser;
    if (!parser.write(first) || parser.done()) {
        return 1;
    }
    if (!parser.write(last) || !parser.finish()) {
        return 1;
    }
    auto document = parser.try_release();
    if (!document) {
        return 1;
    }
    auto samples = cb::try_value_to<std::vector<int>>(*document);
    if (!samples) {
        return 1;
    }
    samples->push_back(4);
    auto outgoing = cb::try_value_from(*samples);
    if (!outgoing) {
        return 1;
    }
    auto encoded = cb::try_serialize(*outgoing);
    if (!encoded) {
        return 1;
    }
    std::cout << samples->size() << " samples in " << encoded->size() << " bytes\n";
    return 0;
}

// end::program[]
