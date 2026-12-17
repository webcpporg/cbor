// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_PARSE_HPP
#define WEBCPP_CBOR_PARSE_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/stream_parser.hpp>

namespace webcpp::cbor {

/** Parses one complete CBOR item into an independent mutable document.
 @tparam Allocator Allocation domain of the document and temporary storage.
 @param input Complete CBOR bytes with no trailing data.
 @param options Resource limits for the wire parser.
 @param allocator Storage used by the returned document and its builder.
 @return An owning value or a diagnostic with source position and bounded path.
 @note Opaque tags are retained. The owning limit counts up to 128 nested arrays,
 maps and tags in total. Allocator exceptions can propagate when enabled.
*/
template <class Allocator = std::allocator<std::byte>>
[[nodiscard]] result<basic_value<Allocator>> try_parse(bytes_view input,
                                                       read_options options = read_options(),
                                                       Allocator const& allocator = {}) {
    basic_stream_parser<Allocator> parser(options, allocator);
    const auto written = parser.write(input);
    if (!written) {
        return written.error();
    }
    const auto finished = parser.finish();
    if (!finished) {
        return finished.error();
    }
    return parser.try_release();
}

#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
/** Parses a complete CBOR document with throwing error handling.
 @tparam Allocator Allocation domain of the document and temporary storage.
 @param input Complete bytes of one root with no trailing data.
 @param options Resource limits for the wire parser.
 @param allocator Storage used by the returned document and its builder.
 @return An owning mutable document.
 @par Exceptions
 Throws boost::system::system_error if parsing or validation fails.
*/
template <class Allocator = std::allocator<std::byte>>
[[nodiscard]] basic_value<Allocator> parse(bytes_view input, read_options options = read_options(),
                                           Allocator const& allocator = {}) {
    return try_parse(input, options, allocator).value();
}
#endif

}  // namespace webcpp::cbor

#endif  // WEBCPP_CBOR_PARSE_HPP
