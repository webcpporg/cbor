// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

// A Wire cursor borrows its input and its events borrow payload, so binding
// a temporary owning range is refused.

#include <webcpp/cbor/adapters/wire/cursor.hpp>

#include <cstdint>
#include <vector>

int main() {
    webcpp::cbor::adapters::wire_cursor cursor(std::vector<std::uint8_t>{0x01});
    return cursor.done() ? 0 : 1;
}
