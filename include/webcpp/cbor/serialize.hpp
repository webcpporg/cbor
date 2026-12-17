// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_SERIALIZE_HPP
#define WEBCPP_CBOR_SERIALIZE_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/detail/dom_writer.hpp>

namespace webcpp::cbor {

/** Encodes a document as one owning sequence of CBOR bytes.
 @tparam Document A value, array, map or tag borrowed directly without copying.
 @tparam ByteAllocator Allocator of unsigned octets for output and ordering scratch.
 @param document Immutable root to encode.
 @param options Encoding profile and resource limits.
 @param allocator Byte allocator used for all output and temporary storage.
 @return Complete binary output, or a diagnostic without publishing partial data.
 @note General encoding retains map order and floating-point bits. All strings and
 containers have definite lengths. Deterministic output uses preferred floats and
 orders complete encoded keys without changing the document. Allocator exceptions
 can propagate when enabled.
*/
template <class Document, class ByteAllocator = std::allocator<std::uint8_t>>
    requires detail::dom_root<Document>
[[nodiscard]] result<std::vector<std::uint8_t, ByteAllocator>> try_serialize(
    Document const& document, encode_options options = encode_options(),
    ByteAllocator const& allocator = {}) {
    std::vector<std::uint8_t, ByteAllocator> output(allocator);
    detail::dom_writer<detail::document_allocator<Document>, ByteAllocator> writer(output, options);
    const auto written = writer.write(document);
    if (!written) {
        return written.error();
    }
    return output;
}

#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
/** Encodes a document as CBOR with throwing error handling.
 @tparam Document A value, array, map or tag borrowed directly without copying.
 @tparam ByteAllocator Allocator of unsigned octets for output and ordering scratch.
 @param document Immutable root to encode.
 @param options Encoding profile and resource limits.
 @param allocator Byte allocator used for all output and temporary storage.
 @return The complete encoded item.
 @par Exceptions
 Throws boost::system::system_error if encoding fails.
*/
template <class Document, class ByteAllocator = std::allocator<std::uint8_t>>
    requires detail::dom_root<Document>
[[nodiscard]] std::vector<std::uint8_t, ByteAllocator> serialize(
    Document const& document, encode_options options = encode_options(),
    ByteAllocator const& allocator = {}) {
    return try_serialize(document, options, allocator).value();
}
#endif

}  // namespace webcpp::cbor

#endif  // WEBCPP_CBOR_SERIALIZE_HPP
