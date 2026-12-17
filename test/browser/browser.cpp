// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <emscripten/emscripten.h>
#include <malloc.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>
#include <webcpp/cbor/dom.hpp>
#include "../corpus_data.hpp"

namespace cbor = webcpp::cbor;

// Browser-only entry points. Input, size and capacity are supplied by compare.mjs.
extern "C" {

/** Size of the corpus exercised by the acceptance program in the same module. */
EMSCRIPTEN_KEEPALIVE std::size_t fixture_count() {
    return corpus::cases.size();
}

/** Read an owned value and write it back. Negative values distinguish decoding
    failures from failures in the rest of the benchmark. */
EMSCRIPTEN_KEEPALIVE int roundtrip(std::uint8_t const* input, std::size_t size,
                                   std::uint8_t* output, std::size_t capacity) {
    auto value = cbor::try_parse({input, size});
    if (!value) {
        return -value.error().code.value();
    }
    auto encoded = cbor::try_serialize(*value);
    if (!encoded || encoded->empty() || (output != nullptr && encoded->size() > capacity)) {
        return 0;
    }
    if (output != nullptr) {
        std::ranges::copy(*encoded, output);
    }
    return static_cast<int>(encoded->size());
}

/** Live bytes in the Emscripten allocator while count independent documents
    remain alive, including the vector that holds them. */
EMSCRIPTEN_KEEPALIVE std::size_t retained(std::uint8_t const* input, std::size_t size,
                                          std::size_t count) {
    const auto before = mallinfo().uordblks;
    std::vector<cbor::value> documents;
    documents.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        auto value = cbor::try_parse({input, size});
        if (!value) {
            return 0;
        }
        documents.push_back(std::move(*value));
    }
    const auto after = mallinfo().uordblks;
    return after > before ? after - before : 0;
}

}  // extern "C"
