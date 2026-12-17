// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_DETAIL_VALUE_NUMBER_HPP
#define WEBCPP_CBOR_DETAIL_VALUE_NUMBER_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/detail/numeric.hpp>
#include <webcpp/cbor/value_types.hpp>

#include <bit>
#include <cmath>
#include <concepts>
#include <limits>
#include <type_traits>

namespace webcpp::cbor::detail {
/** Numeric destinations with fixed native bounds. */
template <class T>
concept number_target = integer_input<T> || std::same_as<T, float> || std::same_as<T, double>;

/** Compute the argument even for the minimum signed input. */
template <integer_input I>
constexpr integer make_integer(I input) noexcept {
    if constexpr (std::is_signed_v<I>) {
        if (input < 0) {
            return {.negative = true, .argument = static_cast<std::uint64_t>(-(input + 1))};
        }
    }
    return {.negative = false, .argument = static_cast<std::uint64_t>(input)};
}

/** Extract a native number only if its mathematical value survives. */
template <number_target T>
result<T> convert_number(integer n) noexcept {
    if constexpr (std::integral<T>) {
        // Keep max callable when Windows defines a function-like macro with the same name.
        // NOLINTNEXTLINE(readability-redundant-parentheses)
        constexpr auto maximum = (std::numeric_limits<T>::max)();
        if ((n.negative && std::is_unsigned_v<T>) ||
            n.argument > static_cast<std::uint64_t>(maximum)) {
            return value_failure(errc::number_out_of_range);
        }
        if constexpr (std::is_signed_v<T>) {
            if (n.negative) {
                return static_cast<T>(-1 - static_cast<std::int64_t>(n.argument));
            }
        }
        return static_cast<T>(n.argument);
    } else {
        if (n.negative && n.argument == UINT64_MAX) {
            return static_cast<T>(-0x1p64);
        }
        const auto magnitude = n.argument + static_cast<std::uint64_t>(n.negative);
        if (magnitude != 0 && std::bit_width(magnitude) - std::countr_zero(magnitude) >
                                  std::numeric_limits<T>::digits) {
            return value_failure(errc::inexact_conversion);
        }
        return n.negative ? -static_cast<T>(magnitude) : static_cast<T>(magnitude);
    }
}

/** Check the half-open bounds before any float-to-integer cast. */
template <number_target T>
result<T> convert_number(float_bits f) noexcept {
    const double d = as_double(f);
    if constexpr (std::integral<T>) {
        constexpr auto digits = std::numeric_limits<T>::digits;
        const double limit = std::ldexp(1.0, digits);
        if (!(d >= (std::is_signed_v<T> ? -limit : 0.0) && d < limit)) {
            return value_failure(errc::number_out_of_range);
        }
        if (std::trunc(d) != d) {
            return value_failure(errc::inexact_conversion);
        }
        return static_cast<T>(d);
    } else if constexpr (std::same_as<T, double>) {
        return d;
    } else {
        if (f.width == float_width::binary32) {
            return std::bit_cast<float>(static_cast<std::uint32_t>(f.bits));
        }
        // Keep max callable when Windows defines a function-like macro with the same name.
        // NOLINTNEXTLINE(readability-redundant-parentheses)
        constexpr auto maximum = (std::numeric_limits<float>::max)();
        if (std::isfinite(d) && std::abs(d) > maximum) {
            return value_failure(errc::number_out_of_range);
        }
        const auto narrowed = static_cast<float>(d);
        auto const bits = std::bit_cast<std::uint32_t>(narrowed);
        if (binary64_bits({.width = float_width::binary32, .bits = bits}) != binary64_bits(f)) {
            return value_failure(errc::inexact_conversion);
        }
        return narrowed;
    }
}

/** RFC 8949 key equality compares widened payloads, identifying the two zero signs. */
inline bool equal_bits(float_bits x, float_bits y) noexcept {
    auto a = binary64_bits(x);
    auto b = binary64_bits(y);
    return a == b || ((a | b) << 1U) == 0;
}
}  // namespace webcpp::cbor::detail

#endif  // WEBCPP_CBOR_DETAIL_VALUE_NUMBER_HPP
