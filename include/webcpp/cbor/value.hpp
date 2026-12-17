// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_VALUE_HPP
#define WEBCPP_CBOR_VALUE_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/detail/value_number.hpp>
#include <webcpp/cbor/value_containers.hpp>

#include <boost/assert.hpp>
#include <boost/variant2/variant.hpp>

#include <array>
#include <bit>
#include <concepts>
#include <type_traits>
#include <utility>

namespace webcpp::cbor {
namespace detail {
/** The payload associated with an explicit CBOR document kind. */
template <class A>
using value_storage =
    boost::variant2::variant<std::nullptr_t, bool, integer, float_bits, basic_text_string<A>,
                             basic_byte_string<A>, basic_array<A>, basic_map<A>, basic_tag<A>,
                             undefined_t, simple_value>;
}  // namespace detail

/** A mutable CBOR document or subtree with independent storage for copies.
 @tparam Allocator Rebound for each allocation, including nested strings and keys.
 @par Lifetime
 Accessors borrow from the value until replacement or destruction. Container growth can
 also invalidate element references. Use checked try_ operations with untrusted kinds.
*/
template <class Allocator>
class basic_value {
    using storage = detail::value_storage<Allocator>;
    [[no_unique_address]] Allocator alloc_;
    storage data_{nullptr};
    template <class T>
    static constexpr bool owned =
        std::same_as<T, basic_array<Allocator>> || std::same_as<T, basic_map<Allocator>> ||
        std::same_as<T, basic_text_string<Allocator>> ||
        std::same_as<T, basic_byte_string<Allocator>> || std::same_as<T, basic_tag<Allocator>>;

    template <class T>
    void store(T&& source) {
        using type = std::remove_cvref_t<T>;
        if constexpr (owned<type>) {
            data_.template emplace<type>(std::forward<T>(source), alloc_);
        } else {
            data_.template emplace<type>(source);
        }
    }

    template <class T>
    [[nodiscard]] T* pointer() noexcept {
        return boost::variant2::get_if<T>(&data_);
    }

    template <class T>
    [[nodiscard]] T const* pointer() const noexcept {
        return boost::variant2::get_if<T>(&data_);
    }

    // Each recursive operation follows one owned child at a time. The table is
    // shared by all documents of this type, so nodes store no function pointers.
    // The variant's own alternatives define its order, including custom allocators.
    template <class... T>
    static auto const& operations(boost::variant2::variant<T...> const& payload) noexcept {
        struct handlers {
            void (*copy)(basic_value&, basic_value const&);
            void (*move)(basic_value&, basic_value&);
            bool (*equal)(basic_value const&, basic_value const&) noexcept;
        };

        static constexpr std::array table{
            handlers{
                .copy = [](basic_value& to,
                           basic_value const& from) { to.store(*from.pointer<T>()); },
                .move = [](basic_value& to,
                           basic_value& from) { to.store(std::move(*from.pointer<T>())); },
                .equal = [](basic_value const& x,
                            basic_value const& y) noexcept { return y.matches(*x.pointer<T>()); },
            }...,
        };
        return table[payload.index()];
    }

    // Stateless, interchangeable allocators never require rebuilding moved children.
    static constexpr bool direct_move =
        std::is_empty_v<Allocator> && std::allocator_traits<Allocator>::is_always_equal::value;

    void replace(storage& next) noexcept(std::is_nothrow_move_constructible_v<storage>) {
        boost::variant2::visit(
            [this](auto& item) {
                data_.template emplace<std::remove_cvref_t<decltype(item)>>(std::move(item));
            },
            next);
    }

public:
    /** The allocation domain used for all owned subtrees. */
    using allocator_type = Allocator;
    /** Create a null value with a default allocator. */
    basic_value()
        requires std::default_initializable<Allocator>
    = default;

    /** Create null with an explicit allocator.
     @param a Allocation domain for the new storage.
    */
    explicit basic_value(Allocator const& a) : alloc_(a) {}

    /** Store a null marker.
     @param a Allocation domain for the new storage.
    */
    explicit(false) basic_value(std::nullptr_t, Allocator const& a = Allocator{}) : alloc_(a) {}

    /** Store a boolean without permitting pointer-to-bool conversions.
     @tparam T The exact source type.
     @param input Boolean or integer payload without narrowing.
     @param a Allocation domain for the new storage.
    */
    template <std::same_as<bool> T>
    explicit(false) basic_value(T input, Allocator const& a = Allocator{})
        : alloc_(a), data_(input) {}

    /** Store undefined independently of null.
     @param a Allocation domain for the new storage.
    */
    explicit(false) basic_value(undefined_t /*unused*/, Allocator const& a = Allocator{})
        : alloc_(a), data_(undefined) {}

    /** Store a validated simple value.
     @param s Source payload.
     @param a Allocation domain for the new storage.
    */
    explicit(false) basic_value(simple_value s, Allocator const& a = Allocator{})
        : alloc_(a), data_(s) {}

    /** Preserve the full CBOR sign and argument.
     @param i The exact integer payload.
     @param a Allocation domain for the new storage.
    */
    explicit(false) basic_value(integer i, Allocator const& a = Allocator{})
        : alloc_(a), data_(i) {}

    /** Preserve an integral input without a signed or unsigned narrowing step.
     @tparam T The exact source type.
     @param input Boolean or integer payload without narrowing.
     @param a Allocation domain for the new storage.
    */
    template <detail::integer_input T>
    explicit(false) basic_value(T input, Allocator const& a = Allocator{})
        : basic_value(detail::make_integer(input), a) {}

    /** Preserve the original width and raw floating-point bits.
     @param f Floating-point source preserving its original width.
     @param a Allocation domain for the new storage.
     @tparam F Floating-point source preserving its original width.
    */
    template <class F>
        requires(std::same_as<F, float> || std::same_as<F, double>)
    explicit(false) basic_value(F f, Allocator const& a = Allocator{}) : alloc_(a) {
        if constexpr (std::same_as<F, float>) {
            data_.template emplace<float_bits>(
                float_bits{float_width::binary32, std::bit_cast<std::uint32_t>(f)});
        } else {
            data_.template emplace<float_bits>(
                float_bits{float_width::binary64, std::bit_cast<std::uint64_t>(f)});
        }
    }

    /** Take ownership of a container, string or tag in its allocation domain.
     @param x The input payload.
     @tparam T Type of the supplied payload.
    */
    template <class T>
        requires owned<std::remove_cvref_t<T>>
    explicit(false) basic_value(T&& x) : basic_value(std::forward<T>(x), x.get_allocator()) {}

    /** Store a container, string or tag with a selected allocator.
     @param x The input payload.
     @param a Allocation domain for the new storage.
     @tparam T Type of the supplied payload.
    */
    template <class T>
        requires owned<std::remove_cvref_t<T>>
    basic_value(T&& x, Allocator const& a) : alloc_(a) {
        store(std::forward<T>(x));
    }
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Copy validated UTF-8 or report malformed input.
     @param s Source payload.
     @param a Allocation domain for the new storage.
    */
    explicit(false) basic_value(std::string_view s, Allocator const& a = Allocator{})
        : basic_value(basic_text_string<Allocator>::try_make(s, a).value(), a) {}

    /** Copy a non-null, null-terminated UTF-8 string.
     @param s Source payload.
     @param a Allocation domain for the new storage.
    */
    explicit(false) basic_value(char const* s, Allocator const& a = Allocator{})
        : basic_value(std::string_view(s), a) {}
#endif
    /** Copy each node into the specified allocation domain.
     @param other Source of the operation.
     @param a Allocation domain for the new storage.
    */
    basic_value(basic_value const& other, Allocator const& a) : alloc_(a) {
        operations(other.data_).copy(*this, other);
    }

    /** Copy a document using the allocator copy construction policy.
     @param other Source of the operation.
    */
    basic_value(basic_value const& other)
        : basic_value(other,
                      std::allocator_traits<Allocator>::select_on_container_copy_construction(
                          other.alloc_)) {}

    /** Transfer a value, leaving the source null.
     @param other Source of the operation.
    */
    basic_value(basic_value&& other) noexcept(std::is_nothrow_copy_constructible_v<Allocator> &&
                                              std::is_nothrow_move_constructible_v<storage>)
        : alloc_(other.alloc_), data_(std::move(other.data_)) {
        other.emplace_null();
    }

    /** Move or rebuild a value with an explicit allocator.
     @param other Source of the operation.
     @param a Allocation domain for the new storage.
    */
    basic_value(basic_value&& other, Allocator const& a) : alloc_(a) {
        operations(other.data_).move(*this, other);
        other.emplace_null();
    }

    /** Replace a subtree, retaining the destination allocation domain.
     @param other Source of the operation.
     @return The destination value.
    */
    basic_value& operator=(basic_value const& other) {
        if (this != &other) {
            *this = basic_value(other, alloc_);
        }
        return *this;
    }

    /** Stage the incoming subtree before replacing a possibly enclosing owner.
     @param other Source of the operation.
     @return The destination value.
     @note Unequal allocators may require a fresh allocation for every owned child.
    */
    basic_value& operator=(basic_value&& other) noexcept(
        direct_move && std::is_nothrow_move_constructible_v<storage>) {
        if (this != &other) {
            if constexpr (direct_move) {
                storage next(std::move(other.data_));
                other.emplace_null();
                replace(next);
            } else {
                basic_value next(std::move(other), alloc_);
                replace(next.data_);
            }
        }
        return *this;
    }

    /** Exchange contents without changing either allocation domain.
     @param other Source of the operation.
    */
    void swap(basic_value& other) {
        if (this == &other) {
            return;
        }
        basic_value left(other, alloc_);
        basic_value right(*this, other.alloc_);
        *this = std::move(left);
        other = std::move(right);
    }

    /** Read the allocation domain.
     @return A copy of the associated allocator.
    */
    [[nodiscard]] Allocator get_allocator() const noexcept { return alloc_; }

    /** Report the outer kind, without unwrapping a tag.
     @return The outer document discriminator.
    */
    [[nodiscard]] cbor::kind kind() const noexcept {
        return static_cast<cbor::kind>(data_.index());
    }

    /** Determine whether this value can own child values.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_structured() const noexcept { return is_array() || is_map() || is_tag(); }

    /** Determine whether this is a leaf.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_primitive() const noexcept { return !is_structured(); }

    /** Report a number without interpreting semantic tags.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_number() const noexcept { return is_integer() || is_floating_point(); }

    /** Check the null marker.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_null() const noexcept { return kind() == cbor::kind::null; }

    /** Check the undefined marker.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_undefined() const noexcept { return kind() == cbor::kind::undefined; }

    /** Validate a null marker.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<std::nullptr_t> try_as_null() const noexcept {
        if (!is_null()) {
            return detail::value_failure(errc::type_mismatch);
        }
        return nullptr;
    }

    /** Validate an undefined marker.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<undefined_t> try_as_undefined() const noexcept {
        if (!is_undefined()) {
            return detail::value_failure(errc::type_mismatch);
        }
        return undefined;
    }

    /** Replace with null. */
    void emplace_null() noexcept { data_.template emplace<std::nullptr_t>(nullptr); }

    /** Replace with undefined. */
    void emplace_undefined() noexcept { data_.template emplace<undefined_t>(); }

    /** Replace a value with a floating-point payload only when its width is consistent.
     @param bits IEEE width and payload bits.
     @return Success or an owned diagnostic describing the failure.
    */
    result<void> try_emplace_floating_point(float_bits bits) noexcept {
        if (!detail::valid_float_bits(bits)) {
            return detail::value_failure(errc::number_out_of_range);
        }
        data_.template emplace<float_bits>(bits);
        return {};
    }
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Store validated IEEE payload bits or throw.
     @param bits IEEE width and payload bits.
    */
    void emplace_floating_point(float_bits bits) { try_emplace_floating_point(bits).value(); }
#endif
    /** Replace with a semantic tag, staging the child before mutation.
     @param n Unsigned CBOR tag number.
     @param child Value wrapped by the tag.
     @return A reference to the newly stored payload.
    */
    basic_tag<Allocator>& emplace_tag(std::uint64_t n, basic_value child) {
        return data_.template emplace<basic_tag<Allocator>>(n, std::move(child), alloc_);
    }

    /** Replace with a checked simple code.
     @param s Source payload.
     @return A reference to the newly stored payload.
    */
    simple_value& emplace_simple(simple_value s) noexcept {
        return data_.template emplace<simple_value>(s);
    }

    /** Convert an integer or IEEE payload without rounding or overflow.
     @tparam T A supported native numeric destination.
     @return The converted number or a diagnostic.
    */
    template <detail::number_target T>
    [[nodiscard]] result<T> try_to_number() const noexcept {
        if (is_integer()) {
            return detail::convert_number<T>(get_integer());
        }
        if (is_floating_point()) {
            return detail::convert_number<T>(get_floating_point());
        }
        return detail::value_failure(errc::type_mismatch);
    }
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Return an exactly representable number, throwing on failure.
     @param loc Source location used to report failure.
     @return The exactly converted number.
     @tparam T The destination type.
    */
    template <detail::number_target T>
    [[nodiscard]] T to_number(boost::source_location const& loc = BOOST_CURRENT_LOCATION) const {
        return try_to_number<T>().value(loc);
    }
#endif

    /** Check for the bool alternative.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_bool() const noexcept { return kind() == cbor::kind::bool_; }

    /** Borrow the bool payload or return null on a mismatch.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] bool* if_bool() & noexcept { return pointer<bool>(); }

    /** Borrow the immutable bool payload or return null.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] bool const* if_bool() const& noexcept { return pointer<bool>(); }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] bool const* if_bool() const&& = delete;

    /** Access the bool payload directly.
     @pre is_bool() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] bool& get_bool() & noexcept {
        BOOST_ASSERT(is_bool());
        return *if_bool();
    }

    /** Read the bool payload directly.
     @pre is_bool() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] bool get_bool() const& noexcept {
        BOOST_ASSERT(is_bool());
        return *if_bool();
    }

    /** Check for bool and return its payload or type_mismatch.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<bool&> try_as_bool() & noexcept {
        if (auto* p = if_bool()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Check for bool on an immutable value.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<bool> try_as_bool() const& noexcept {
        if (auto* p = if_bool()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Access the checked bool payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] bool& as_bool(boost::source_location const& loc = BOOST_CURRENT_LOCATION) & {
        return try_as_bool().value(loc);
    }

    /** Read the checked bool payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] bool as_bool(boost::source_location const& loc = BOOST_CURRENT_LOCATION) const& {
        return try_as_bool().value(loc);
    }

#endif

    /** Replace the subtree with a default bool payload.
     @return A reference to the newly stored payload.
    */
    bool& emplace_bool() { return data_.template emplace<bool>(); }

    /** Check for the integer alternative.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_integer() const noexcept { return kind() == cbor::kind::integer; }

    /** Borrow the integer payload or return null on a mismatch.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] integer* if_integer() & noexcept { return pointer<integer>(); }

    /** Borrow the immutable integer payload or return null.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] integer const* if_integer() const& noexcept { return pointer<integer>(); }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] integer const* if_integer() const&& = delete;

    /** Access the integer payload directly.
     @pre is_integer() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] integer& get_integer() & noexcept {
        BOOST_ASSERT(is_integer());
        return *if_integer();
    }

    /** Read the integer payload directly.
     @pre is_integer() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] integer get_integer() const& noexcept {
        BOOST_ASSERT(is_integer());
        return *if_integer();
    }

    /** Check for integer and return its payload or type_mismatch.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<integer&> try_as_integer() & noexcept {
        if (auto* p = if_integer()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Check for integer on an immutable value.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<integer> try_as_integer() const& noexcept {
        if (auto* p = if_integer()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Access the checked integer payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] integer& as_integer(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) & {
        return try_as_integer().value(loc);
    }

    /** Read the checked integer payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] integer as_integer(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) const& {
        return try_as_integer().value(loc);
    }

#endif

    /** Replace the subtree with a default integer payload.
     @return A reference to the newly stored payload.
    */
    integer& emplace_integer() { return data_.template emplace<integer>(); }

    /** Check for the floating_point alternative.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_floating_point() const noexcept {
        return kind() == cbor::kind::floating_point;
    }

    /** Borrow the floating_point payload or return null on a mismatch.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] float_bits const* if_floating_point() & noexcept { return pointer<float_bits>(); }

    /** Borrow the immutable floating_point payload or return null.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] float_bits const* if_floating_point() const& noexcept {
        return pointer<float_bits>();
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] float_bits const* if_floating_point() const&& = delete;

    /** Access the floating_point payload directly.
     @pre is_floating_point() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] float_bits const& get_floating_point() & noexcept {
        BOOST_ASSERT(is_floating_point());
        return *if_floating_point();
    }

    /** Read the floating_point payload directly.
     @pre is_floating_point() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] float_bits const& get_floating_point() const& noexcept {
        BOOST_ASSERT(is_floating_point());
        return *if_floating_point();
    }

    /** Check for floating_point and return its payload or type_mismatch.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<float_bits const&> try_as_floating_point() & noexcept {
        if (auto* p = if_floating_point()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Check for floating_point on an immutable value.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<float_bits const&> try_as_floating_point() const& noexcept {
        if (auto* p = if_floating_point()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] result<float_bits const&> try_as_floating_point() const&& = delete;
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Access the checked floating_point payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] float_bits const& as_floating_point(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) & {
        return try_as_floating_point().value(loc);
    }

    /** Read the checked floating_point payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] float_bits const& as_floating_point(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) const& {
        return try_as_floating_point().value(loc);
    }

#endif

    /** Check for the string alternative.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_string() const noexcept { return kind() == cbor::kind::string; }

    /** Borrow the string payload or return null on a mismatch.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] basic_text_string<Allocator>* if_string() & noexcept {
        return pointer<basic_text_string<Allocator>>();
    }

    /** Borrow the immutable string payload or return null.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] basic_text_string<Allocator> const* if_string() const& noexcept {
        return pointer<basic_text_string<Allocator>>();
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] basic_text_string<Allocator> const* if_string() const&& = delete;

    /** Access the string payload directly.
     @pre is_string() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_text_string<Allocator>& get_string() & noexcept {
        BOOST_ASSERT(is_string());
        return *if_string();
    }

    /** Read the string payload directly.
     @pre is_string() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_text_string<Allocator> const& get_string() const& noexcept {
        BOOST_ASSERT(is_string());
        return *if_string();
    }

    /** Check for string and return its payload or type_mismatch.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<basic_text_string<Allocator>&> try_as_string() & noexcept {
        if (auto* p = if_string()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Check for string on an immutable value.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<basic_text_string<Allocator> const&> try_as_string() const& noexcept {
        if (auto* p = if_string()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] result<basic_text_string<Allocator> const&> try_as_string() const&& = delete;
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Access the checked string payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_text_string<Allocator>& as_string(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) & {
        return try_as_string().value(loc);
    }

    /** Read the checked string payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_text_string<Allocator> const& as_string(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) const& {
        return try_as_string().value(loc);
    }

    /** Transfer the checked string payload.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_text_string<Allocator>&& as_string(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) && {
        return std::move(as_string(loc));
    }
#endif
    /** Transfer the string payload with a known matching kind.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_text_string<Allocator>&& get_string() && noexcept {
        return std::move(get_string());
    }

    /** Replace the subtree with a default string payload.
     @return A reference to the newly stored payload.
    */
    basic_text_string<Allocator>& emplace_string() {
        return data_.template emplace<basic_text_string<Allocator>>(alloc_);
    }

    /** Check for the bytes alternative.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_bytes() const noexcept { return kind() == cbor::kind::bytes; }

    /** Borrow the bytes payload or return null on a mismatch.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] basic_byte_string<Allocator>* if_bytes() & noexcept {
        return pointer<basic_byte_string<Allocator>>();
    }

    /** Borrow the immutable bytes payload or return null.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] basic_byte_string<Allocator> const* if_bytes() const& noexcept {
        return pointer<basic_byte_string<Allocator>>();
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] basic_byte_string<Allocator> const* if_bytes() const&& = delete;

    /** Access the bytes payload directly.
     @pre is_bytes() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_byte_string<Allocator>& get_bytes() & noexcept {
        BOOST_ASSERT(is_bytes());
        return *if_bytes();
    }

    /** Read the bytes payload directly.
     @pre is_bytes() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_byte_string<Allocator> const& get_bytes() const& noexcept {
        BOOST_ASSERT(is_bytes());
        return *if_bytes();
    }

    /** Check for bytes and return its payload or type_mismatch.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<basic_byte_string<Allocator>&> try_as_bytes() & noexcept {
        if (auto* p = if_bytes()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Check for bytes on an immutable value.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<basic_byte_string<Allocator> const&> try_as_bytes() const& noexcept {
        if (auto* p = if_bytes()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] result<basic_byte_string<Allocator> const&> try_as_bytes() const&& = delete;
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Access the checked bytes payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_byte_string<Allocator>& as_bytes(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) & {
        return try_as_bytes().value(loc);
    }

    /** Read the checked bytes payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_byte_string<Allocator> const& as_bytes(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) const& {
        return try_as_bytes().value(loc);
    }

    /** Transfer the checked bytes payload.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_byte_string<Allocator>&& as_bytes(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) && {
        return std::move(as_bytes(loc));
    }
#endif
    /** Transfer the bytes payload with a known matching kind.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_byte_string<Allocator>&& get_bytes() && noexcept {
        return std::move(get_bytes());
    }

    /** Replace the subtree with a default bytes payload.
     @return A reference to the newly stored payload.
    */
    basic_byte_string<Allocator>& emplace_bytes() {
        return data_.template emplace<basic_byte_string<Allocator>>(alloc_);
    }

    /** Check for the array alternative.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_array() const noexcept { return kind() == cbor::kind::array; }

    /** Borrow the array payload or return null on a mismatch.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] basic_array<Allocator>* if_array() & noexcept {
        return pointer<basic_array<Allocator>>();
    }

    /** Borrow the immutable array payload or return null.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] basic_array<Allocator> const* if_array() const& noexcept {
        return pointer<basic_array<Allocator>>();
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] basic_array<Allocator> const* if_array() const&& = delete;

    /** Access the array payload directly.
     @pre is_array() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_array<Allocator>& get_array() & noexcept {
        BOOST_ASSERT(is_array());
        return *if_array();
    }

    /** Read the array payload directly.
     @pre is_array() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_array<Allocator> const& get_array() const& noexcept {
        BOOST_ASSERT(is_array());
        return *if_array();
    }

    /** Check for array and return its payload or type_mismatch.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<basic_array<Allocator>&> try_as_array() & noexcept {
        if (auto* p = if_array()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Check for array on an immutable value.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<basic_array<Allocator> const&> try_as_array() const& noexcept {
        if (auto* p = if_array()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] result<basic_array<Allocator> const&> try_as_array() const&& = delete;
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Access the checked array payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_array<Allocator>& as_array(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) & {
        return try_as_array().value(loc);
    }

    /** Read the checked array payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_array<Allocator> const& as_array(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) const& {
        return try_as_array().value(loc);
    }

    /** Transfer the checked array payload.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_array<Allocator>&& as_array(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) && {
        return std::move(as_array(loc));
    }
#endif
    /** Transfer the array payload with a known matching kind.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_array<Allocator>&& get_array() && noexcept {
        return std::move(get_array());
    }

    /** Replace the subtree with a default array payload.
     @return A reference to the newly stored payload.
    */
    basic_array<Allocator>& emplace_array() {
        return data_.template emplace<basic_array<Allocator>>(alloc_);
    }

    /** Check for the map alternative.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_map() const noexcept { return kind() == cbor::kind::map; }

    /** Borrow the map payload or return null on a mismatch.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] basic_map<Allocator>* if_map() & noexcept {
        return pointer<basic_map<Allocator>>();
    }

    /** Borrow the immutable map payload or return null.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] basic_map<Allocator> const* if_map() const& noexcept {
        return pointer<basic_map<Allocator>>();
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] basic_map<Allocator> const* if_map() const&& = delete;

    /** Access the map payload directly.
     @pre is_map() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_map<Allocator>& get_map() & noexcept {
        BOOST_ASSERT(is_map());
        return *if_map();
    }

    /** Read the map payload directly.
     @pre is_map() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_map<Allocator> const& get_map() const& noexcept {
        BOOST_ASSERT(is_map());
        return *if_map();
    }

    /** Check for map and return its payload or type_mismatch.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<basic_map<Allocator>&> try_as_map() & noexcept {
        if (auto* p = if_map()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Check for map on an immutable value.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<basic_map<Allocator> const&> try_as_map() const& noexcept {
        if (auto* p = if_map()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] result<basic_map<Allocator> const&> try_as_map() const&& = delete;
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Access the checked map payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_map<Allocator>& as_map(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) & {
        return try_as_map().value(loc);
    }

    /** Read the checked map payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_map<Allocator> const& as_map(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) const& {
        return try_as_map().value(loc);
    }

    /** Transfer the checked map payload.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_map<Allocator>&& as_map(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) && {
        return std::move(as_map(loc));
    }
#endif
    /** Transfer the map payload with a known matching kind.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_map<Allocator>&& get_map() && noexcept { return std::move(get_map()); }

    /** Replace the subtree with a default map payload.
     @return A reference to the newly stored payload.
    */
    basic_map<Allocator>& emplace_map() {
        return data_.template emplace<basic_map<Allocator>>(alloc_);
    }

    /** Check for the tag alternative.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_tag() const noexcept { return kind() == cbor::kind::tag; }

    /** Borrow the tag payload or return null on a mismatch.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] basic_tag<Allocator>* if_tag() & noexcept {
        return pointer<basic_tag<Allocator>>();
    }

    /** Borrow the immutable tag payload or return null.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] basic_tag<Allocator> const* if_tag() const& noexcept {
        return pointer<basic_tag<Allocator>>();
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] basic_tag<Allocator> const* if_tag() const&& = delete;

    /** Access the tag payload directly.
     @pre is_tag() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_tag<Allocator>& get_tag() & noexcept {
        BOOST_ASSERT(is_tag());
        return *if_tag();
    }

    /** Read the tag payload directly.
     @pre is_tag() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_tag<Allocator> const& get_tag() const& noexcept {
        BOOST_ASSERT(is_tag());
        return *if_tag();
    }

    /** Check for tag and return its payload or type_mismatch.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<basic_tag<Allocator>&> try_as_tag() & noexcept {
        if (auto* p = if_tag()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Check for tag on an immutable value.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<basic_tag<Allocator> const&> try_as_tag() const& noexcept {
        if (auto* p = if_tag()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] result<basic_tag<Allocator> const&> try_as_tag() const&& = delete;
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Access the checked tag payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_tag<Allocator>& as_tag(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) & {
        return try_as_tag().value(loc);
    }

    /** Read the checked tag payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_tag<Allocator> const& as_tag(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) const& {
        return try_as_tag().value(loc);
    }

    /** Transfer the checked tag payload.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_tag<Allocator>&& as_tag(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) && {
        return std::move(as_tag(loc));
    }
#endif
    /** Transfer the tag payload with a known matching kind.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] basic_tag<Allocator>&& get_tag() && noexcept { return std::move(get_tag()); }

    /** Check for the simple alternative.
     @return True when the value satisfies this predicate.
    */
    [[nodiscard]] bool is_simple() const noexcept { return kind() == cbor::kind::simple; }

    /** Borrow the simple payload or return null on a mismatch.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] simple_value* if_simple() & noexcept { return pointer<simple_value>(); }

    /** Borrow the immutable simple payload or return null.
     @return A borrowed pointer on a match, otherwise null.
    */
    [[nodiscard]] simple_value const* if_simple() const& noexcept {
        return pointer<simple_value>();
    }

    /** Prevent a borrowed result from outliving a temporary owner. */
    [[nodiscard]] simple_value const* if_simple() const&& = delete;

    /** Access the simple payload directly.
     @pre is_simple() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] simple_value& get_simple() & noexcept {
        BOOST_ASSERT(is_simple());
        return *if_simple();
    }

    /** Read the simple payload directly.
     @pre is_simple() is true.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] simple_value get_simple() const& noexcept {
        BOOST_ASSERT(is_simple());
        return *if_simple();
    }

    /** Check for simple and return its payload or type_mismatch.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<simple_value&> try_as_simple() & noexcept {
        if (auto* p = if_simple()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

    /** Check for simple on an immutable value.
     @return The exact payload on a match, or type_mismatch.
    */
    [[nodiscard]] result<simple_value> try_as_simple() const& noexcept {
        if (auto* p = if_simple()) {
            return *p;
        }
        return detail::value_failure(errc::type_mismatch);
    }

#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Access the checked simple payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] simple_value& as_simple(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) & {
        return try_as_simple().value(loc);
    }

    /** Read the checked simple payload or throw.
     @param loc Source location used to report failure.
     @return The stored payload without numeric conversion or tag interpretation.
    */
    [[nodiscard]] simple_value as_simple(
        boost::source_location const& loc = BOOST_CURRENT_LOCATION) const& {
        return try_as_simple().value(loc);
    }

#endif

    /** Look up a UTF-8 map key without insertion.
     @param name UTF-8 key, compared by content.
     @return A reference to the selected child or a lookup diagnostic.
    */
    result<basic_value&> try_at(std::string_view name) & noexcept {
        if (!is_map()) {
            return detail::value_failure(errc::type_mismatch);
        }
        return get_map().try_at(name);
    }

    /** Look up a UTF-8 map key for reading.
     @param name UTF-8 key, compared by content.
     @return A reference to the selected child or a lookup diagnostic.
    */
    [[nodiscard]] result<basic_value const&> try_at(std::string_view name) const& noexcept {
        if (!is_map()) {
            return detail::value_failure(errc::type_mismatch);
        }
        return get_map().try_at(name);
    }

    /** Read an array index, using explicit map access for integer keys.
     @param i Zero-based element position.
     @return A reference to the selected child or a lookup diagnostic.
     @tparam I Integral input type.
    */
    template <detail::integer_input I>
    [[nodiscard]] result<basic_value const&> try_at(I i) const& noexcept {
        if (!is_array()) {
            return detail::value_failure(errc::type_mismatch);
        }
        return get_array().try_at(i);
    }

    /** Access an array index for modification.
     @param i Zero-based element position.
     @return A reference to the selected child or a lookup diagnostic.
     @tparam I Integral input type.
    */
    template <detail::integer_input I>
    result<basic_value&> try_at(I i) & noexcept {
        if (!is_array()) {
            return detail::value_failure(errc::type_mismatch);
        }
        return get_array().try_at(i);
    }
    /** Prevent a borrowed result from outliving a temporary owner.
     @tparam K The lookup argument type.
    */
    template <class K>
    [[nodiscard]] result<basic_value const&> try_at(K const&) const&& = delete;
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Look up a text key or an array index, throwing on failure.
     @param key Key or array index to look up.
     @param loc Source location used to report failure.
     @return A reference to the selected child.
     @tparam K The lookup argument type.
    */
    template <class K>
    basic_value& at(K const& key, boost::source_location const& loc = BOOST_CURRENT_LOCATION) & {
        return try_at(key).value(loc);
    }

    /** Read a text key or an array index, throwing on failure.
     @param key Key or array index to look up.
     @param loc Source location used to report failure.
     @return A reference to the selected child.
     @tparam K The lookup argument type.
    */
    template <class K>
    [[nodiscard]] basic_value const& at(
        K const& key, boost::source_location const& loc = BOOST_CURRENT_LOCATION) const& {
        return try_at(key).value(loc);
    }

    /** Transfer a selected child from a temporary document.
     @param key Key or array index to look up.
     @param loc Source location used to report failure.
     @return A reference to the selected child.
     @tparam K The lookup argument type.
    */
    template <class K>
    basic_value&& at(K const& key, boost::source_location const& loc = BOOST_CURRENT_LOCATION) && {
        return std::move(at(key, loc));
    }
#endif
    /** Compare a typed lookup key directly with this value.
     @param key Key or array index to look up.
     @return True when both keys are equivalent.
     @tparam K The lookup argument type.
    */
    template <class K>
    [[nodiscard]] bool matches(K const& key) const noexcept {
        if constexpr (std::same_as<K, basic_value>) {
            return *this == key;
        } else if constexpr (detail::integer_input<K>) {
            return matches(detail::make_integer(key));
        } else if constexpr (std::same_as<K, integer>) {
            return is_integer() && get_integer().negative == key.negative &&
                   get_integer().argument == key.argument;
        } else if constexpr (std::same_as<K, bool>) {
            return is_bool() && get_bool() == key;
        } else if constexpr (std::same_as<K, std::nullptr_t>) {
            return is_null();
        } else if constexpr (std::same_as<K, undefined_t>) {
            return is_undefined();
        } else if constexpr (std::same_as<K, float> || std::same_as<K, double>) {
            return *this == basic_value(key, alloc_);
        } else if constexpr (std::convertible_to<K const&, std::string_view>) {
            return is_string() && get_string().get() == std::string_view(key);
        } else if constexpr (std::same_as<K, float_bits>) {
            return is_floating_point() && detail::equal_bits(get_floating_point(), key);
        } else {
            auto* p = pointer<K>();
            return p && *p == key;
        }
    }

    /** Compare typed CBOR data independently of integer widths and map order.
     @param x Left operand.
     @param y Right operand.
     @return True when both operands have equivalent content.
    */
    friend bool operator==(basic_value const& x, basic_value const& y) noexcept {
        if (x.kind() != y.kind()) {
            return false;
        }
        return operations(x.data_).equal(x, y);
    }

    /** Visit the active type, preserving the constness of immutable float bits.
     @param f Function invoked for the active alternative.
     @return The result returned by the matching visitor overload.
     @tparam F The visitor type.
    */
    template <class F>
    decltype(auto) apply(F&& f) & {
        return boost::variant2::visit(
            [&](auto& item) -> decltype(auto) {
                if constexpr (std::same_as<std::remove_cvref_t<decltype(item)>, float_bits>) {
                    return std::forward<F>(f)(std::as_const(item));
                } else {
                    return std::forward<F>(f)(item);
                }
            },
            data_);
    }

    /** Visit the active alternative as a read-only value.
     @param f Function invoked for the active alternative.
     @return The result returned by the matching visitor overload.
     @tparam F The visitor type.
    */
    template <class F>
    decltype(auto) apply(F&& f) const& {
        return boost::variant2::visit(std::forward<F>(f), data_);
    }
};

/** The default editable document type. */
using value = basic_value<value_allocator>;
/** The default array type. */
using array = basic_array<value_allocator>;
/** The default map type. */
using map = basic_map<value_allocator>;
/** The default tag type. */
using tag = basic_tag<value_allocator>;

/** Invoke a visitor on a mutable value.
 @param f Function invoked for the active alternative.
 @param v Source value.
 @return The result returned by the matching visitor overload.
 @tparam A Allocation domain for the document.
 @tparam F The visitor type.
*/
template <class F, class A>
decltype(auto) visit(F&& f, basic_value<A>& v) {
    return v.apply(std::forward<F>(f));
}

/** Invoke a visitor on an immutable value.
 @param f Function invoked for the active alternative.
 @param v Source value.
 @return The result returned by the matching visitor overload.
 @tparam A Allocation domain for the document.
 @tparam F The visitor type.
*/
template <class F, class A>
decltype(auto) visit(F&& f, basic_value<A> const& v) {
    return v.apply(std::forward<F>(f));
}
}  // namespace webcpp::cbor

#endif  // WEBCPP_CBOR_VALUE_HPP
