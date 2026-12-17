// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <iostream>
#include <webcpp/cbor/dom.hpp>

// tag::program[]
int main() {
    namespace cb = webcpp::cbor;
    // Private telemetry schema. Labels 1, 2 and 3 mean time, device and samples.
    cb::map message;
    if (!message.try_emplace(1, cb::tag(1, 1700000000)) ||
        !message.try_emplace(2, cb::byte_string{0, 128, 255}) ||
        !message.try_emplace(3, cb::array{7, 8, 9})) {
        return 1;
    }
    auto frame = cb::try_serialize(message);
    if (!frame) {
        return 1;
    }
    std::cout << message.size() << " fields in " << frame->size() << " bytes\n";
    return 0;
}

// end::program[]
