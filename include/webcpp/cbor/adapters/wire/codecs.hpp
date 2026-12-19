// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_ADAPTERS_WIRE_CODECS_HPP
#define WEBCPP_CBOR_ADAPTERS_WIRE_CODECS_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/adapters/wire/binding.hpp>
#include <webcpp/cbor/adapters/wire/handler.hpp>
#include <webcpp/cbor/codecs.hpp>
#include <webcpp/cbor/validate.hpp>

#include <webcpp/wire/project.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <span>
#include <utility>

namespace webcpp::cbor::adapters::detail {

/** Whether a format's value_traits mapping exists for T in either direction.

    Such a type keeps its value_traits codec: the Wire codec never competes.
    @tparam Format A configured CBOR format.
    @tparam T The value type.
*/
template <class Format, class T>
concept has_value_traits = cbor::detail::format_writable<Format, T> ||
                           value_readable<T, basic_value_reader<typename Format::traits_type>,
                                          typename Format::context_type>;

/** A value converted by codecs through the Wire mapping.
    @tparam Format A configured CBOR format.
    @tparam T The value type.
*/
template <class Format, class T>
concept wire_codec_value =
    configured_format<Format> && wire_source<T> && !has_value_traits<Format, T>;

/** The projection policy of a context: its `projection` member when it has one. */
template <class Context>
wire::project_options projection_of(Context const& context) noexcept {
    if constexpr (requires {
                      { context.projection } -> std::convertible_to<wire::project_options>;
                  }) {
        return context.projection;
    } else {
        static_cast<void>(context);
        return {};
    }
}

/** Whether complete validation asks for checks the parser does not make. */
inline bool extra_validation(validation_options const& checks) noexcept {
    return checks.known_tags || checks.unique_keys != key_equivalence::none ||
           (checks.profile && *checks.profile != encoding_profile::general);
}

/** Count and check one complete root without publishing diagnostics. */
template <class Format, class T>
basic_result<std::size_t, typename Format::traits_type> count_wire_value(Format const& format,
                                                                         T const& value) {
    using traits = Format::traits_type;
    cbor::detail::counting_encoder<Format> encoder(
        basic_counting_sink<traits>{}, format.encode_settings(), format.key_workspace());
    auto const written = adapters::write(encoder, value);
    if (!written) {
        return written.error();
    }
    auto const complete = encoder.finish();
    if (!complete) {
        return complete.error();
    }
    return encoder.bytes_written();
}

}  // namespace webcpp::cbor::adapters::detail

namespace webcpp::codecs {

/** Convert a Wire source or destination through its CBOR mapping.

    Selected for described records, sequences, maps and leaves of the Wire
    binding that have no value_traits specialization for the format; a type
    with value_traits in either direction keeps that codec. encode counts
    with the encoder's profile and key workspace, then writes into the
    preflighted span. decode validates further only when the format asks for
    tags, unique keys or a deterministic profile, then parses the single root
    directly into a fresh value without an index; trailing bytes fail. A
    context member `projection` convertible to wire::project_options selects
    the policy for unknown record keys. Every failure is reported to the
    format with its location, then reduced to its code.
    @tparam Format The configured CBOR format.
    @tparam T The application type.
*/
template <cbor::configured_format Format, class T>
    requires cbor::adapters::detail::wire_codec_value<Format, T>
struct value_codec<Format, T> {
    /** CBOR is a binary representation. */
    static constexpr output_kind output = output_kind::bytes;

    /** Report the exact size without touching a diagnostic collector.
        @param format Profile, limits and key workspace.
        @param value Stable source.
        @return The size, SIZE_MAX for a size refusal, or zero for another failure.
    */
    static std::size_t encoded_size(Format const& format, T const& value) {
        auto const size = cbor::adapters::detail::count_wire_value(format, value);
        if (size) {
            return *size;
        }
        return size.error().code == cbor::make_error_code(cbor::errc::size_limit)
                   // NOLINTNEXTLINE(readability-redundant-parentheses)
                   ? (std::numeric_limits<std::size_t>::max)()
                   : 0;
    }

    /** Write one complete root into caller output after an exact count.
        @param format Profile, limits, key workspace and collectors.
        @param value Stable source.
        @param output_buffer Output disjoint from the source and the key workspace.
        @return Bytes written, or the native code after the diagnostic was reported.
    */
    static result<std::size_t> encode(Format const& format, T const& value,
                                      std::span<std::uint8_t> output_buffer) {
        using traits = Format::traits_type;
        auto const size = cbor::adapters::detail::count_wire_value(format, value);
        if (!size) {
            format.report(size.error());
            return size.error().code;
        }
        if (*size > output_buffer.size()) {
            auto const error = cbor::detail::failure<traits>(cbor::errc::output_too_small,
                                                             cbor::error_stage::output);
            format.report(error);
            return error.code;
        }
        cbor::detail::output_encoder<Format> encoder(cbor::basic_span_sink<traits>{output_buffer},
                                                     format.encode_settings(),
                                                     format.key_workspace());
        auto const written = cbor::adapters::write(encoder, value);
        if (!written) {
            format.report(written.error());
            return written.error().code;
        }
        auto const complete = encoder.finish();
        if (!complete) {
            format.report(complete.error());
            return complete.error().code;
        }
        return encoder.bytes_written();
    }

    /** Write for a composed size calculation without reporting.
        @param format Profile, limits and key workspace.
        @param value Stable source.
        @param output_buffer Intermediate storage.
        @return Bytes written or the native code.
    */
    static result<std::size_t> encode_for_size(Format const& format, T const& value,
                                               std::span<std::uint8_t> output_buffer) {
        cbor::detail::sizing_format<Format> const silent{format};
        return value_codec<decltype(silent), T>::encode(silent, value, output_buffer);
    }

    /** Parse one complete root directly into a fresh value.
        @param format Read limits, validation policy, context and collectors.
        @param input_bytes One complete encoded root.
        @return The value, or the native code after the diagnostic was reported.
    */
    static result<T> decode(Format const& format, std::span<std::uint8_t const> input_bytes)
        requires cbor::adapters::wire_destination<T>
    {
        using traits = Format::traits_type;
        if (cbor::adapters::detail::extra_validation(format.validation_settings())) {
            auto const valid = cbor::views::validate<traits>(input_bytes, format.read_settings(),
                                                             format.validation_settings());
            if (!valid) {
                format.report(valid.error());
                return valid.error().code;
            }
        }
        T value{};
        auto const parsed = cbor::adapters::detail::parse_typed<traits>(
            value, input_bytes, format.read_settings(),
            cbor::adapters::detail::projection_of(format.get_context()));
        if (!parsed) {
            format.report(parsed.error());
            return parsed.error().code;
        }
        return value;
    }
};

}  // namespace webcpp::codecs

#endif  // WEBCPP_CBOR_ADAPTERS_WIRE_CODECS_HPP
