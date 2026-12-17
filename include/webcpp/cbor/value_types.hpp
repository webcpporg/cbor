// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_VALUE_TYPES_HPP
#define WEBCPP_CBOR_VALUE_TYPES_HPP

#include <webcpp/cbor/config.hpp>

#include <boost/container/string.hpp>
#include <boost/container/vector.hpp>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>
#include <utility>
#include <webcpp/cbor/detail/utf8.hpp>
#include <webcpp/cbor/diagnostic.hpp>

namespace webcpp::cbor {
/** The active alternative of an editable document, including outer tags. */
enum class kind {
    /** No payload. */ null,
    /** False or true. */
    // Match boost::json::kind::bool_ without using a reserved keyword.
    // NOLINTNEXTLINE(readability-identifier-naming)
    bool_,
    /** A sign and an unsigned CBOR argument. */ integer,
    /** Width and exact IEEE payload. */ floating_point,
    /** Valid UTF-8. */ string,
    /** Arbitrary octets. */ bytes,
    /** An ordered sequence. */ array,
    /** Typed unique keys. */ map,
    /** A number wrapping one child. */ tag,
    /** The distinct undefined marker. */ undefined,
    /** An unassigned or application simple value. */ simple,
};

/** The payload-free CBOR undefined marker. */
struct undefined_t {};

/** Construct a CBOR undefined value. */
inline constexpr undefined_t undefined{};

namespace detail {
/** The same allocation domain rebound to a child element. */
template <class A, class T>
using child_allocator = std::allocator_traits<A>::template rebind_alloc<T>;

/** Preserve the original allocation domain and fancy pointer, using only standard growth.
    Boost.Container's extended allocation protocol can expand a vector backwards.
    This requires assignment between live elements, which is invalid for immutable keys.
*/
template <class Allocator>
struct construction_allocator : Allocator {
    /** Forward construction from the original allocation domain. */
    using Allocator::Allocator;
    /** Request the allocator protocol that constructs elements in fresh storage. */
    using version = std::integral_constant<unsigned, 1>;
};

/** Adapt only allocators advertising the extended Boost.Container protocol. */
template <class Allocator>
using growth_allocator = std::conditional_t<requires { requires Allocator::version::value == 2; },
                                            construction_allocator<Allocator>, Allocator>;

/** Integer inputs for which no implicit truncation is necessary. */
template <class I>
concept integer_input =
    std::integral<I> && !std::same_as<I, bool> && sizeof(I) <= sizeof(std::uint64_t);

/** Construct a diagnostic for an owner that no longer has a wire offset. */
inline diagnostic value_failure(errc code) noexcept {
    return failure<default_traits>(code, error_stage::conversion);
}
}  // namespace detail

/** A simple code outside the dedicated boolean, null, undefined and reserved range. */
class simple_value {
    std::uint8_t code_;

    explicit simple_value(std::uint8_t code) noexcept : code_(code) {}

public:
    /** Validate the original integer before conversion to an octet.
     @param code A code in [0,19] or [32,255].
     @return The simple value or invalid_simple_value.
    */
    static result<simple_value> try_make(detail::integer_input auto code) noexcept {
        if (static_cast<std::uint64_t>(code) > 255 || (code >= 20 && code <= 31)) {
            return detail::value_failure(errc::invalid_simple_value);
        }
        return simple_value(static_cast<std::uint8_t>(code));
    }

    /** Return the unsigned CBOR simple code.
     @return The validated octet.
    */
    [[nodiscard]] std::uint8_t get() const noexcept { return code_; }

    /** Compare simple codes.
     @return True when both operands have equivalent content.
    */
    friend bool operator==(simple_value, simple_value) = default;
};

/** UTF-8 text whose edits preserve valid Unicode scalar sequences.
 @tparam Allocator The document allocation domain.
*/
template <class Allocator>
class basic_text_string {
    using chars = detail::child_allocator<Allocator, char>;
    boost::container::basic_string<char, std::char_traits<char>, chars> data_;

public:
    /** Create empty text with a default allocation domain. */
    basic_text_string()
        requires std::default_initializable<Allocator>
    = default;

    /** Create empty text in the given allocation domain.
     @param alloc Allocator used for the new storage.
    */
    explicit basic_text_string(Allocator const& alloc) : data_(chars(alloc)) {}

    /** Copy text into an explicit domain.
     @param other Source of the operation.
     @param alloc Allocator used for the new storage.
    */
    basic_text_string(basic_text_string const& other, Allocator const& alloc)
        : data_(other.data_, chars(alloc)) {}

    /** Move text into an explicit domain.
     @param other Source of the operation.
     @param alloc Allocator used for the new storage.
    */
    basic_text_string(basic_text_string&& other, Allocator const& alloc)
        : data_(std::move(other.data_), chars(alloc)) {}

    /** Copy a complete UTF-8 string.
     @param text Length-delimited input, possibly including NUL.
     @param alloc Destination allocator.
     @return The owned text or invalid_utf8.
    */
    static result<basic_text_string> try_make(std::string_view text,
                                              Allocator const& alloc = Allocator{}) {
        basic_text_string out(alloc);
        auto const status = out.try_append(text);
        if (!status) {
            return status.error();
        }
        return out;
    }

    /** Validate the entire suffix before changing the text.
     @param suffix Complete UTF-8 code points.
     @return Success or invalid_utf8 with the original text unchanged.
    */
    result<void> try_append(std::string_view suffix) {
        detail::utf8_state state;
        for (char const ch : suffix) {
            if (!state.push(static_cast<std::uint8_t>(ch))) {
                return detail::value_failure(errc::invalid_utf8);
            }
        }
        if (!state.complete()) {
            return detail::value_failure(errc::invalid_utf8);
        }
        if (!suffix.empty()) {
            data_.append(suffix.data(), suffix.size());
        }
        return {};
    }

    /** Return the allocation domain of the payload.
     @return A copy of the associated allocator.
    */
    [[nodiscard]] Allocator get_allocator() const noexcept {
        return Allocator(data_.get_allocator());
    }

    /** Borrow the text until the next mutation or destruction.
     @return A view valid until the next mutation or destruction.
    */
    [[nodiscard]] std::string_view get() const noexcept { return {data_.data(), data_.size()}; }

    /** Return the number of UTF-8 code units.
     @return The current element count.
    */
    [[nodiscard]] std::size_t size() const noexcept { return data_.size(); }

    /** Report whether no code units are present.
     @return True when the container is empty.
    */
    [[nodiscard]] bool empty() const noexcept { return data_.empty(); }

    /** Compare UTF-8 code units without normalization.
     @param x Left operand.
     @param y Right operand.
     @return True when both operands have equivalent content.
    */
    friend bool operator==(basic_text_string const& x, basic_text_string const& y) noexcept {
        return x.get() == y.get();
    }

    /** Compare text with a borrowed key.
     @param x Left operand.
     @param y Right operand.
     @return True when both operands have equivalent content.
    */
    friend bool operator==(basic_text_string const& x, std::string_view y) noexcept {
        return x.get() == y;
    }
};

/** Owning octets with a distinct binary type.
 @tparam Allocator The document allocation domain.
*/
template <class Allocator>
class basic_byte_string {
    using octets = detail::child_allocator<Allocator, std::uint8_t>;
    using container = boost::container::vector<std::uint8_t, octets>;
    container data_;

public:
    /** The binary payload element type. */
    using value_type = std::uint8_t;
    /** Iterator into mutable storage. */
    using iterator = container::iterator;
    /** Iterator into immutable storage. */
    using const_iterator = container::const_iterator;

    /** Create an empty byte string with a default allocation domain. */
    basic_byte_string()
        requires std::default_initializable<Allocator>
    = default;

    /** Create an empty byte string.
     @param alloc Allocator used for the new storage.
    */
    explicit basic_byte_string(Allocator const& alloc) : data_(octets(alloc)) {}

    /** Copy a list of octets.
     @param data Octets copied into the new payload.
     @param alloc Allocator used for the new storage.
    */
    basic_byte_string(std::initializer_list<std::uint8_t> data,
                      Allocator const& alloc = Allocator{})
        : data_(data, octets(alloc)) {}

    /** Copy a borrowed buffer.
     @param data Octets copied into the new payload.
     @param alloc Allocator used for the new storage.
    */
    explicit basic_byte_string(bytes_view data, Allocator const& alloc = Allocator{})
        : basic_byte_string(alloc) {
        if (!data.empty()) {
            data_.assign(data.begin(), data.end());
        }
    }

    /** Copy a standard byte span.
     @param data Octets copied into the new payload.
     @param alloc Allocator used for the new storage.
    */
    explicit basic_byte_string(std::span<std::byte const> data,
                               Allocator const& alloc = Allocator{})
        : basic_byte_string(alloc) {
        data_.reserve(data.size());
        for (auto const b : data) {
            data_.push_back(std::to_integer<std::uint8_t>(b));
        }
    }

    /** Copy into another allocation domain.
     @param other Source of the operation.
     @param alloc Allocator used for the new storage.
    */
    basic_byte_string(basic_byte_string const& other, Allocator const& alloc)
        : data_(other.data_, octets(alloc)) {}

    /** Transfer octets to the selected allocator.
     @param other Source of the operation.
     @param alloc Allocator used for the new storage.
    */
    basic_byte_string(basic_byte_string&& other, Allocator const& alloc)
        : data_(std::move(other.data_), octets(alloc)) {}

    /** Return the allocation domain of the payload.
     @return A copy of the associated allocator.
    */
    [[nodiscard]] Allocator get_allocator() const noexcept {
        return Allocator(data_.get_allocator());
    }

    /** Get writable contiguous payload storage.
     @return The payload address, valid until storage changes.
    */
    [[nodiscard]] auto data() noexcept { return std::to_address(data_.data()); }

    /** Get read-only contiguous payload storage.
     @return The payload address, valid until storage changes.
    */
    [[nodiscard]] auto data() const noexcept { return std::to_address(data_.data()); }

    /** Return the number of octets.
     @return The current element count.
    */
    [[nodiscard]] auto size() const noexcept { return data_.size(); }

    /** Test whether the payload has zero length.
     @return True when the container is empty.
    */
    [[nodiscard]] bool empty() const noexcept { return data_.empty(); }

    /** Start traversal.
     @return The first iterator, equal to end for an empty container.
    */
    auto begin() noexcept { return data_.begin(); }

    /** Start read-only traversal.
     @return The first iterator, equal to end for an empty container.
    */
    [[nodiscard]] auto begin() const noexcept { return data_.begin(); }

    /** End traversal.
     @return The past-the-end iterator.
    */
    auto end() noexcept { return data_.end(); }

    /** End read-only traversal.
     @return The past-the-end iterator.
    */
    [[nodiscard]] auto end() const noexcept { return data_.end(); }

    /** Read or replace an octet at a valid index.
     @param pos Position in the byte string.
     @return A reference to the selected child.
    */
    auto& operator[](std::size_t pos) noexcept { return data_[pos]; }

    /** Read an octet at a valid index.
     @param pos Position in the byte string.
     @return A reference to the selected child.
    */
    auto const& operator[](std::size_t pos) const noexcept { return data_[pos]; }

    /** Append an octet.
     @param x The input payload.
    */
    void push_back(std::uint8_t x) { data_.push_back(x); }

    /** Reserve capacity for a known payload size.
     @param n Requested number of elements.
    */
    void reserve(std::size_t n) { data_.reserve(n); }

    /** Change the payload length, filling new bytes with zero.
     @param n Requested number of elements.
    */
    void resize(std::size_t n) { data_.resize(n); }

    /** Insert an independent range of bytes before pos.
     @param pos Position in the byte string.
     @param first First octet to copy.
     @param last End of the source range.
     @return An iterator to the first inserted octet.
     @tparam It Iterator over octets.
    */
    template <class It>
    auto insert(const_iterator const& pos, It first, It last) {
        return data_.insert(pos, first, last);
    }

    /** Compare the complete payload.
     @return True when both operands have equivalent content.
    */
    friend bool operator==(basic_byte_string const&, basic_byte_string const&) = default;
};

/** Default allocation domain for an editable document. */
using value_allocator = std::allocator<std::byte>;
/** Default UTF-8 owner. */
using text_string = basic_text_string<value_allocator>;
/** Default binary owner. */
using byte_string = basic_byte_string<value_allocator>;
}  // namespace webcpp::cbor

#endif  // WEBCPP_CBOR_VALUE_TYPES_HPP
