// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_VALUE_CONVERSION_HPP
#define WEBCPP_CBOR_VALUE_CONVERSION_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/value.hpp>
#include <webcpp/cbor/value_traits.hpp>

#include <concepts>
#include <cstddef>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace webcpp::cbor {
namespace detail {
/** A byte container represents a binary string. Other sequences represent arrays. */
template <class T>
concept binary_range = std::ranges::contiguous_range<T> && std::ranges::sized_range<T> &&
                       std::same_as<std::ranges::range_value_t<T>, std::byte>;
/** A range of typed key-value pairs. */
template <class T>
concept associative_range = std::ranges::input_range<T> && requires {
    typename T::mapped_type;
    typename T::key_type;
};

/** Supply mutually dependent conversion declarations for nested collections. */
template <class T, class A>
result<basic_value<A>> map_from_native(T const& source, A const& alloc);

/** Convert a native sequence to an array of independently owned children. */
template <class T, class A>
result<basic_value<A>> array_from_native(T const& source, A const& alloc);
}  // namespace detail

/** Convert a C++ value without encoding or parsing a binary intermediate.
 @tparam T A scalar, a sequence, a map or a type with a value_traits conversion.
 @tparam A Destination allocation domain.
 @param source The stable source of the conversion.
 @param alloc Destination allocator.
 @return An independent document or a conversion diagnostic.
 @note Specialize value_traits with from(source, alloc) to override the default mapping.
*/
template <class T, class A = value_allocator>
[[nodiscard]] result<basic_value<A>> try_value_from(T const& source, A const& alloc = {}) {
    using node = basic_value<A>;
    if constexpr (requires { value_traits<T>::from(source, alloc); }) {
        return value_traits<T>::from(source, alloc);
    } else if constexpr (std::same_as<T, std::nullptr_t>) {
        return node(nullptr, alloc);
    } else if constexpr (std::convertible_to<T const&, std::string_view>) {
        if constexpr (std::is_pointer_v<T>) {
            if (source == nullptr) {
                return detail::value_failure(errc::unsupported_representation);
            }
        }
        auto text = basic_text_string<A>::try_make(std::string_view(source), alloc);
        if (!text) {
            return text.error();
        }
        return node(std::move(*text), alloc);
    } else if constexpr (detail::binary_range<T>) {
        return node(basic_byte_string<A>(std::span<std::byte const>(source), alloc), alloc);
    } else if constexpr (std::constructible_from<node, T const&, A const&>) {
        return node(source, alloc);
    } else if constexpr (detail::associative_range<T>) {
        return detail::map_from_native(source, alloc);
    } else if constexpr (std::ranges::input_range<T const>) {
        return detail::array_from_native(source, alloc);
    } else {
        return detail::value_failure(errc::unsupported_representation);
    }
}

namespace detail {
/** Preserve typed keys and reject duplicates introduced by conversion. */
template <class T, class A>
result<basic_value<A>> map_from_native(T const& source, A const& alloc) {
    basic_value<A> out(alloc);
    auto& map = out.emplace_map();
    if constexpr (std::ranges::sized_range<T const>) {
        map.reserve(std::ranges::size(source));
    }
    for (auto const& [key, mapped] : source) {
        auto k = try_value_from(key, alloc);
        if (!k) {
            return k.error();
        }
        auto v = try_value_from(mapped, alloc);
        if (!v) {
            return v.error();
        }
        auto const done = map.try_emplace(std::move(*k), std::move(*v));
        if (!done) {
            return done.error();
        }
    }
    return out;
}

/** Materialize an array without requiring a second pass over the source. */
template <class T, class A>
result<basic_value<A>> array_from_native(T const& source, A const& alloc) {
    basic_value<A> out(alloc);
    auto& array = out.emplace_array();
    if constexpr (std::ranges::sized_range<T const>) {
        array.reserve(std::ranges::size(source));
    }
    for (auto const& item : source) {
        auto value = try_value_from(item, alloc);
        if (!value) {
            return value.error();
        }
        array.push_back(std::move(*value));
    }
    return out;
}

/** Copy a binary string into a fixed or resizable byte buffer. */
template <class T, class A>
result<T> bytes_to_native(basic_value<A> const& source) {
    auto const* data = source.if_bytes();
    if (!data) {
        return value_failure(errc::type_mismatch);
    }
    T out{};
    if constexpr (requires { out.resize(data->size()); }) {
        out.resize(data->size());
    }
    if (std::ranges::size(out) != data->size()) {
        return value_failure(errc::size_limit);
    }
    for (std::size_t i = 0; i < data->size(); ++i) {
        std::ranges::data(out)[i] = static_cast<std::byte>((*data)[i]);
    }
    return out;
}

/** Convert a map into a native collection with unique keys. */
template <class T, class A>
result<T> map_to_native(basic_value<A> const& source);

/** Convert an array into a native sequence. */
template <class T, class A>
result<T> array_to_native(basic_value<A> const& source);
}  // namespace detail

/** Convert a document directly to an independent native object.
 @tparam T Destination scalar, owning sequence, map or customized type.
 @tparam A Allocation domain of the source.
 @param source The immutable input node.
 @return An exact conversion or an owned diagnostic.
 @note A value_traits specialization can supply to(source) to handle application types.
*/
template <class T, class A>
[[nodiscard]] result<T> try_value_to(basic_value<A> const& source) {
    if constexpr (requires { value_traits<T>::to(source); }) {
        return value_traits<T>::to(source);
    } else if constexpr (detail::number_target<T>) {
        return source.template try_to_number<T>();
    } else if constexpr (std::same_as<T, bool>) {
        return source.try_as_bool();
    } else if constexpr (std::same_as<T, integer>) {
        return source.try_as_integer();
    } else if constexpr (std::same_as<T, std::nullptr_t>) {
        return source.try_as_null();
    } else if constexpr (std::same_as<T, undefined_t>) {
        return source.try_as_undefined();
    } else if constexpr (std::same_as<T, std::string>) {
        if (auto* text = source.if_string()) {
            return std::string(text->get());
        }
        return detail::value_failure(errc::type_mismatch);
    } else if constexpr (std::same_as<T, basic_value<A>>) {
        return source;
    } else if constexpr (std::same_as<T, basic_byte_string<A>>) {
        if (auto* data = source.if_bytes()) {
            return *data;
        }
        return detail::value_failure(errc::type_mismatch);
    } else if constexpr (detail::binary_range<T> && !std::ranges::view<T>) {
        return detail::bytes_to_native<T>(source);
    } else if constexpr (detail::associative_range<T>) {
        return detail::map_to_native<T>(source);
    } else if constexpr (requires(T& out, T::value_type x) { out.push_back(std::move(x)); }) {
        return detail::array_to_native<T>(source);
    } else {
        return detail::value_failure(errc::unsupported_representation);
    }
}

namespace detail {
/** Reject collisions after converting keys to the destination type. */
template <class T, class A>
result<T> map_to_native(basic_value<A> const& source) {
    auto const* map = source.if_map();
    if (!map) {
        return value_failure(errc::type_mismatch);
    }
    T out;
    for (auto const& entry : *map) {
        auto key = try_value_to<typename T::key_type>(entry.key());
        if (!key) {
            return key.error();
        }
        auto val = try_value_to<typename T::mapped_type>(entry.value());
        if (!val) {
            return val.error();
        }
        if (!out.emplace(std::move(*key), std::move(*val)).second) {
            return value_failure(errc::duplicate_key);
        }
    }
    return out;
}

/** Append converted elements in input order. */
template <class T, class A>
result<T> array_to_native(basic_value<A> const& source) {
    auto const* array = source.if_array();
    if (!array) {
        return value_failure(errc::type_mismatch);
    }
    T out;
    if constexpr (requires { out.reserve(array->size()); }) {
        out.reserve(array->size());
    }
    for (auto const& item : *array) {
        auto value = try_value_to<typename T::value_type>(item);
        if (!value) {
            return value.error();
        }
        out.push_back(std::move(*value));
    }
    return out;
}
}  // namespace detail

#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
/** Convert an application object, throwing on failure.
 @tparam T Source type.
 @tparam A Allocation domain of the document.
 @param source Application object to copy.
 @param alloc Destination allocator.
 @return The independent CBOR value.
*/
template <class T, class A = value_allocator>
[[nodiscard]] basic_value<A> value_from(T const& source, A const& alloc = {}) {
    return try_value_from(source, alloc).value();
}

/** Convert a document to the requested C++ type, throwing on failure.
 @tparam T Destination type.
 @tparam A Document allocation domain.
 @param source Document to inspect.
 @return The converted object.
*/
template <class T, class A>
[[nodiscard]] T value_to(basic_value<A> const& source) {
    return try_value_to<T>(source).value();
}
#endif
}  // namespace webcpp::cbor

#endif  // WEBCPP_CBOR_VALUE_CONVERSION_HPP
