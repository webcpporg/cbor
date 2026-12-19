// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_ADAPTERS_WIRE_EVENT_WRITER_HPP
#define WEBCPP_CBOR_ADAPTERS_WIRE_EVENT_WRITER_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/adapters/wire/events.hpp>
#include <webcpp/cbor/encoder.hpp>

#include <webcpp/wire/bridge.hpp>
#include <webcpp/wire/bytes.hpp>

#include <boost/system/error_code.hpp>

#include <cstdint>
#include <optional>
#include <string_view>

namespace webcpp::cbor::adapters {

/** Write generic events into a CBOR encoder, for wire::forward.

    It declares the operations CBOR represents exactly: containers with a
    declared count or of indefinite length, null, undefined, booleans,
    integers with a sign and a 64-bit argument, floats of width 16, 32 or 64
    with their raw bits, complete text and byte strings, tags, and native
    events with simple_value_subtype. wire::forward therefore refuses, with
    unsupported_value and without writing, a partial string fragment (an
    indefinite string, or a string split by a transport), a decimal integer
    beyond 64 bits and an extension. A float of another width, a native event
    of another subtype or a malformed simple value encoding is refused with
    unsupported_representation. The encoder checks the sequence and its
    profile. Forwarding the events of a wire_cursor reproduces the input
    exactly when it uses preferred serialization with no indefinite string.
    @tparam Encoder A CBOR basic_encoder.
*/
template <class Encoder>
struct event_writer {
    /** The encoder's result type. */
    using result_type = basic_result<void, typename Encoder::traits_type>;

    /** The borrowed encoder. */
    Encoder& out;

    /** Open an array of a declared count, or of indefinite length.
        @param count Declared element count, or nullopt for indefinite length.
        @return Success or the encoder's first diagnostic.
    */
    result_type begin_array(std::optional<std::uint64_t> count) {
        return count ? out.begin_array(*count) : out.begin_array(indefinite);
    }

    /** Close an array.
        @return Success or the encoder's first diagnostic.
    */
    result_type end_array() { return out.end_array(); }

    /** Open a map of a declared pair count, or of indefinite length.
        @param count Declared pair count, or nullopt for indefinite length.
        @return Success or the encoder's first diagnostic.
    */
    result_type begin_map(std::optional<std::uint64_t> count) {
        return count ? out.begin_map(*count) : out.begin_map(indefinite);
    }

    /** Close a map.
        @return Success or the encoder's first diagnostic.
    */
    result_type end_map() { return out.end_map(); }

    /** Write null.
        @return Success or the encoder's first diagnostic.
    */
    result_type null() { return out.null(); }

    /** Write undefined.
        @return Success or the encoder's first diagnostic.
    */
    result_type undefined() { return out.undefined(); }

    /** Write a boolean.
        @param value The boolean.
        @return Success or the encoder's first diagnostic.
    */
    result_type boolean(bool value) { return out.boolean(value); }

    /** Write the integer argument or -1 - argument.
        @param negative Whether the value is -1 - argument.
        @param argument The unsigned argument.
        @return Success or the encoder's first diagnostic.
    */
    result_type integer(bool negative, std::uint64_t argument) {
        return negative ? out.negative_integer(argument) : out.unsigned_integer(argument);
    }

    /** Write a float with its raw bits.
        @param width 16, 32 or 64; another width is refused.
        @param bits Raw IEEE bits in the low bits.
        @return Success, unsupported_representation or the encoder's first diagnostic.
    */
    result_type floating(std::uint8_t width, std::uint64_t bits) {
        switch (width) {
            case 16: return out.floating_point({float_width::binary16, bits});
            case 32: return out.floating_point({float_width::binary32, bits});
            case 64: return out.floating_point({float_width::binary64, bits});
            default: return refuse();
        }
    }

    /** Write a complete text string.
        @param value UTF-8 text.
        @return Success or the encoder's first diagnostic.
    */
    result_type text(std::string_view value) { return out.text(value); }

    /** Write a complete byte string.
        @param value Octets.
        @return Success or the encoder's first diagnostic.
    */
    result_type bytes(wire::byte_view value) {
        return out.bytes(
            bytes_view(reinterpret_cast<std::uint8_t const*>(value.data()), value.size()));
    }

    /** Write a tag of the next value.
        @param number Tag number.
        @return Success or the encoder's first diagnostic.
    */
    result_type tag(std::uint64_t number) { return out.tag(number); }

    /** Write a simple value from its exact encoding.
        @param subtype simple_value_subtype; another subtype is refused.
        @param encoding The one or two encoded bytes of the simple value.
        @return Success, unsupported_representation or the encoder's first diagnostic.
    */
    result_type native(std::int64_t subtype, wire::byte_view encoding) {
        if (subtype != simple_value_subtype || encoding.empty()) {
            return refuse();
        }
        auto const initial = std::to_integer<unsigned>(encoding[0]);
        if (encoding.size() == 1 && initial >= 0xe0U && initial < 0xf4U) {
            return out.simple(static_cast<std::uint8_t>(initial - 0xe0U));
        }
        if (encoding.size() == 2 && initial == 0xf8U &&
            std::to_integer<unsigned>(encoding[1]) >= 32U) {
            return out.simple(std::to_integer<std::uint8_t>(encoding[1]));
        }
        return refuse();
    }

    /** The error code of a failed result.
        @param result A failed result of this writer.
        @return Its CBOR code.
    */
    [[nodiscard]] boost::system::error_code error_of(result_type const& result) const {
        return result.error().code;
    }

private:
    static result_type refuse() {
        return cbor::detail::failure<typename Encoder::traits_type>(
            errc::unsupported_representation, error_stage::conversion);
    }
};

}  // namespace webcpp::cbor::adapters

#endif  // WEBCPP_CBOR_ADAPTERS_WIRE_EVENT_WRITER_HPP
