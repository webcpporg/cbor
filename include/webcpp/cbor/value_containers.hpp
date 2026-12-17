// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_VALUE_CONTAINERS_HPP
#define WEBCPP_CBOR_VALUE_CONTAINERS_HPP

#include <webcpp/cbor/config.hpp>

#include <algorithm>
#include <initializer_list>
#include <utility>
#include <webcpp/cbor/value_types.hpp>

namespace webcpp::cbor {
/** An editable CBOR tree using Allocator for dynamic storage. */
template <class Allocator = value_allocator>
class basic_value;

/** Contiguous values in insertion order.
 @tparam Allocator The parent allocation domain.
*/
template <class Allocator>
class basic_array {
public:
    /** The recursively owned element. */
    using value_type = basic_value<Allocator>;

private:
    using alloc_type = detail::child_allocator<Allocator, value_type>;
    using storage = boost::container::vector<value_type, alloc_type>;
    storage items_;

    template <detail::integer_input I>
    [[nodiscard]] bool valid_index(I i) const noexcept {
        return static_cast<std::uint64_t>(i) < size();
    }

public:
    /** Iterator over editable elements. */
    using iterator = storage::iterator;
    /** Iterator over read-only elements. */
    using const_iterator = storage::const_iterator;

    /** Create an empty sequence with a default allocation domain. */
    basic_array()
        requires std::default_initializable<Allocator>
    = default;

    /** Create an empty sequence.
     @param a Allocation domain for the new storage.
    */
    explicit basic_array(Allocator const& a) : items_(alloc_type(a)) {}

    /** Copy each element into the destination domain.
     @param items Initial sequence in input order.
     @param a Allocation domain for the new storage.
    */
    basic_array(std::initializer_list<value_type> items, Allocator const& a = Allocator{})
        : basic_array(a) {
        reserve(items.size());
        for (auto const& v : items) {
            push_back(v);
        }
    }

    /** Copy into an explicit allocation domain.
     @param other Source of the operation.
     @param a Allocation domain for the new storage.
    */
    basic_array(basic_array const& other, Allocator const& a) : basic_array(a) {
        reserve(other.size());
        for (auto const& v : other) {
            push_back(v);
        }
    }

    /** Transfer a compatible buffer, rebuilding children when allocators differ.
     @param other Source of the operation.
     @param a Allocation domain for the new storage.
    */
    basic_array(basic_array&& other, Allocator const& a) : basic_array(a) {
        if (items_.get_allocator() == other.items_.get_allocator()) {
            items_.swap(other.items_);
        } else {
            reserve(other.size());
            for (auto& v : other) {
                push_back(std::move(v));
            }
        }
    }

    /** Read the document allocator.
     @return A copy of the associated allocator.
    */
    [[nodiscard]] Allocator get_allocator() const noexcept {
        return Allocator(items_.get_allocator());
    }

    /** Append an independent copy.
     @param v Source value.
    */
    void push_back(value_type const& v) { items_.push_back(value_type(v, get_allocator())); }

    /** Append a moved value in the same domain.
     @param v Source value.
    */
    void push_back(value_type&& v) { items_.push_back(value_type(std::move(v), get_allocator())); }

    /** Construct an element using the array allocator.
     @param args Arguments used to construct the child.
     @return A reference to the newly stored payload.
     @tparam Args Types forwarded to the child constructor.
    */
    template <class... Args>
    value_type& emplace_back(Args&&... args) {
        items_.push_back(value_type(std::forward<Args>(args)..., get_allocator()));
        return items_.back();
    }

    /** Return the number of child values.
     @return The current element count.
    */
    [[nodiscard]] auto size() const noexcept { return items_.size(); }

    /** Check for zero children.
     @return True when the container is empty.
    */
    [[nodiscard]] bool empty() const noexcept { return items_.empty(); }

    /** Discard all elements. */
    void clear() noexcept { items_.clear(); }

    /** Reserve space for child values.
     @param n Requested number of elements.
    */
    void reserve(std::size_t n) { items_.reserve(n); }

    /** First element position.
     @return The first iterator, equal to end for an empty container.
    */
    auto begin() noexcept { return items_.begin(); }

    /** First immutable element position.
     @return The first iterator, equal to end for an empty container.
    */
    [[nodiscard]] auto begin() const noexcept { return items_.begin(); }

    /** Past the final element.
     @return The past-the-end iterator.
    */
    auto end() noexcept { return items_.end(); }

    /** Past the final immutable element.
     @return The past-the-end iterator.
    */
    [[nodiscard]] auto end() const noexcept { return items_.end(); }

    /** Read a known valid position.
     @param i Zero-based element position.
     @return A reference to the selected child.
    */
    auto const& operator[](std::size_t i) const noexcept { return items_[i]; }

    /** Access a known valid position.
     @param i Zero-based element position.
     @return A reference to the selected child.
    */
    auto& operator[](std::size_t i) noexcept { return items_[i]; }

    /** Read an array position without narrowing an unchecked index.
     @param i Zero-based element position.
     @return A reference to the selected child or a lookup diagnostic.
     @tparam I Integral input type.
    */
    template <detail::integer_input I>
    [[nodiscard]] result<value_type const&> try_at(I i) const& noexcept {
        if (!valid_index(i)) {
            return detail::value_failure(errc::index_out_of_range);
        }
        return items_[static_cast<std::size_t>(i)];
    }

    /** Access an array position for modification.
     @param i Zero-based element position.
     @return A reference to the selected child or a lookup diagnostic.
     @tparam I Integral input type.
    */
    template <detail::integer_input I>
    result<value_type&> try_at(I i) & noexcept {
        if (!valid_index(i)) {
            return detail::value_failure(errc::index_out_of_range);
        }
        return items_[static_cast<std::size_t>(i)];
    }

    /** A temporary array cannot lend an element.
     @tparam I Integral index type.
    */
    template <detail::integer_input I>
    [[nodiscard]] result<value_type const&> try_at(I) const&& = delete;
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Read a checked array position.
     @param i Zero-based element position.
     @return A reference to the selected child.
     @tparam I Integral input type.
    */
    template <detail::integer_input I>
    [[nodiscard]] auto const& at(I i) const& {
        return try_at(i).value();
    }

    /** Modify a checked array position.
     @param i Zero-based element position.
     @return A reference to the selected child.
     @tparam I Integral input type.
    */
    template <detail::integer_input I>
    auto& at(I i) & {
        return try_at(i).value();
    }
#endif
    /** Compare all children in sequence order.
     @param x Left operand.
     @param y Right operand.
     @return True when both operands have equivalent content.
    */
    friend bool operator==(basic_array const& x, basic_array const& y) {
        return x.items_ == y.items_;
    }
};

/** A tag number with a single, separately allocated child.
 @tparam Allocator The document allocation domain.
*/
template <class Allocator>
class basic_tag {
    std::uint64_t number_;
    basic_array<Allocator> child_;

public:
    /** Wrap the child in a tag without interpreting its semantics.
     @param n Unsigned CBOR tag number.
     @param item Single child owned by the tag.
     @param a Allocation domain for the new storage.
    */
    basic_tag(std::uint64_t n, basic_value<Allocator> item, Allocator const& a = Allocator{})
        : number_(n), child_(a) {
        child_.push_back(std::move(item));
    }

    /** Copy a tag into another allocation domain.
     @param other Source of the operation.
     @param a Allocation domain for the new storage.
    */
    basic_tag(basic_tag const& other, Allocator const& a)
        : number_(other.number_), child_(other.child_, a) {}

    /** Move a tag to a selected allocator.
     @param other Source of the operation.
     @param a Allocation domain for the new storage.
    */
    basic_tag(basic_tag&& other, Allocator const& a)
        : number_(other.number_), child_(std::move(other.child_), a) {}

    /** Return the allocation domain of the child.
     @return A copy of the associated allocator.
    */
    [[nodiscard]] Allocator get_allocator() const noexcept { return child_.get_allocator(); }

    /** Get the unsigned tag number.
     @return The unsigned tag number.
    */
    [[nodiscard]] auto number() const noexcept { return number_; }

    /** Access the wrapped value.
     @return The mutable child.
    */
    basic_value<Allocator>& value() noexcept { return child_[0]; }

    /** Inspect the wrapped value.
     @return The read-only child.
    */
    [[nodiscard]] basic_value<Allocator> const& value() const noexcept { return child_[0]; }

    /** Compare both number and child.
     @return True when both operands have equivalent content.
    */
    friend bool operator==(basic_tag const&, basic_tag const&) = default;
};

/** One entry of a CBOR map with an immutable key.
 @tparam Allocator The allocation domain for both children.
*/
template <class Allocator>
class basic_entry {
public:
    /** An immutable key, also available to structured bindings. */
    basic_value<Allocator> const first;
    /** The editable mapped value. */
    basic_value<Allocator> second;

    /** Keep the map's allocator when a vector copies an entry during growth.
     @param other Source of the operation.
    */
    basic_entry(basic_entry const& other)
        : first(other.first, other.first.get_allocator()),
          second(other.second, other.second.get_allocator()) {}

    /** Preserve immutable keys and transfer the child when growing a map.
     @param other Source of the operation.
    */
    // Copying the immutable key can allocate, even when the mapped value moves.
    // NOLINTNEXTLINE(performance-noexcept-move-constructor,bugprone-exception-escape)
    basic_entry(basic_entry&& other)
        : first(other.first, other.first.get_allocator()), second(std::move(other.second)) {}

    /** Build an entry in the containing map's allocation domain.
     @param key Key or array index to look up.
     @param mapped New mapped value.
     @param a Allocation domain for the new storage.
    */
    basic_entry(basic_value<Allocator> key, basic_value<Allocator> mapped,
                Allocator const& a = Allocator{})
        : first(std::move(key), a), second(std::move(mapped), a) {}

    /** Read the key.
     @return The immutable key.
    */
    [[nodiscard]] auto const& key() const noexcept { return first; }

    /** Read the mapped child.
     @return The read-only mapped value.
    */
    [[nodiscard]] auto const& value() const noexcept { return second; }

    /** Edit the mapped child.
     @return The editable mapped value.
    */
    auto& value() noexcept { return second; }
};

/** Insertion-ordered entries with CBOR key equivalence and linear lookup.
 @tparam Allocator The document allocation domain.
*/
template <class Allocator>
class basic_map {
public:
    /** A key may have any CBOR kind. */
    using key_type = basic_value<Allocator>;
    /** The mapped child. */
    using mapped_type = basic_value<Allocator>;
    /** An immutable key and a mutable mapped value. */
    using value_type = basic_entry<Allocator>;

private:
    using alloc_type = detail::growth_allocator<detail::child_allocator<Allocator, value_type>>;
    using storage = boost::container::vector<value_type, alloc_type>;
    storage entries_;

    template <class Self, class K>
    static auto locate(Self& self, K const& key) noexcept {
        for (auto it = self.begin(); it != self.end(); ++it) {
            if (it->key().matches(key)) {
                return it;
            }
        }
        return self.end();
    }

public:
    /** Iterator over entries. */
    using iterator = storage::iterator;
    /** Read-only entry iterator. */
    using const_iterator = storage::const_iterator;

    /** Create an empty map with a default allocation domain. */
    basic_map()
        requires std::default_initializable<Allocator>
    = default;

    /** Create an empty map.
     @param a Allocation domain for the new storage.
    */
    explicit basic_map(Allocator const& a) : entries_(alloc_type(a)) {}
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Create a unique map, reporting a duplicate key through Boost.System.
     @param pairs Initial key and value pairs.
     @param a Allocation domain for the new storage.
    */
    basic_map(std::initializer_list<value_type> pairs, Allocator const& a = Allocator{})
        : basic_map(a) {
        reserve(pairs.size());
        for (auto const& pair : pairs) {
            try_emplace(pair.key(), pair.value()).value();
        }
    }
#endif
    /** Copy all entries into the requested allocation domain.
     @param other Source of the operation.
     @param a Allocation domain for the new storage.
    */
    basic_map(basic_map const& other, Allocator const& a) : basic_map(a) {
        reserve(other.size());
        for (auto const& e : other) {
            entries_.emplace_back(e.key(), e.value(), a);
        }
    }

    /** Transfer compatible storage or rebuild the entries.
     @param other Source of the operation.
     @param a Allocation domain for the new storage.
    */
    basic_map(basic_map&& other, Allocator const& a) : basic_map(a) {
        if (entries_.get_allocator() == other.entries_.get_allocator()) {
            entries_.swap(other.entries_);
        } else {
            reserve(other.size());
            for (auto& e : other) {
                entries_.emplace_back(e.key(), std::move(e.value()), a);
            }
        }
    }

    /** Copy entries, retaining the destination allocator.
     @param other Source of the operation.
     @return The destination value.
    */
    basic_map& operator=(basic_map const& other) {
        if (this != &other) {
            basic_map copy(other, get_allocator());
            entries_.swap(copy.entries_);
        }
        return *this;
    }

    /** Move entries, retaining the destination allocator.
     @param other Source of the operation.
     @return The destination value.
    */
    // Unequal allocation domains can require a fresh buffer and new child storage.
    basic_map& operator=(basic_map&& other) noexcept(
        std::allocator_traits<Allocator>::is_always_equal::value) {
        if (this != &other) {
            basic_map moved(std::move(other), get_allocator());
            entries_.swap(moved.entries_);
        }
        return *this;
    }

    /** Copy all entries using the selected allocation domain.
     @param other Source of the operation.
    */
    basic_map(basic_map const& other) : basic_map(other, other.get_allocator()) {}

    /** Transfer the underlying storage. */
    basic_map(basic_map&&) = default;

    /** Read the document allocator.
     @return A copy of the associated allocator.
    */
    [[nodiscard]] Allocator get_allocator() const noexcept {
        return Allocator(entries_.get_allocator());
    }

    /** Return the number of pairs.
     @return The current element count.
    */
    [[nodiscard]] auto size() const noexcept { return entries_.size(); }

    /** Test for zero entries.
     @return True when the container is empty.
    */
    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }

    /** Reserve storage for entries.
     @param n Requested number of elements.
    */
    void reserve(std::size_t n) { entries_.reserve(n); }

    /** Remove all entries. */
    void clear() noexcept { entries_.clear(); }

    /** First entry position.
     @return The first iterator, equal to end for an empty container.
    */
    auto begin() noexcept { return entries_.begin(); }

    /** First immutable entry position.
     @return The first iterator, equal to end for an empty container.
    */
    [[nodiscard]] auto begin() const noexcept { return entries_.begin(); }

    /** End position.
     @return The past-the-end iterator.
    */
    auto end() noexcept { return entries_.end(); }

    /** Read-only end position.
     @return The past-the-end iterator.
    */
    [[nodiscard]] auto end() const noexcept { return entries_.end(); }

    /** Locate a typed key without inserting it.
     @param key Key or array index to look up.
     @return The matching entry or the past-the-end iterator.
     @tparam K The lookup argument type.
    */
    template <class K>
    auto find(K const& key) noexcept {
        return locate(*this, key);
    }

    /** Locate a typed key for reading.
     @param key Key or array index to look up.
     @return The matching entry or the past-the-end iterator.
     @tparam K The lookup argument type.
    */
    template <class K>
    [[nodiscard]] auto find(K const& key) const noexcept {
        return locate(*this, key);
    }

    /** Check membership without conversion of non-text keys to text.
     @param key Key or array index to look up.
     @return True if an equivalent key exists.
     @tparam K The lookup argument type.
    */
    template <class K>
    [[nodiscard]] bool contains(K const& key) const noexcept {
        return find(key) != end();
    }

    /** Access an existing mapped value.
     @param key Key or array index to look up.
     @return A reference to the selected child or a lookup diagnostic.
     @tparam K The lookup argument type.
    */
    template <class K>
    result<mapped_type&> try_at(K const& key) & noexcept {
        auto const pos = find(key);
        if (pos == end()) {
            return detail::value_failure(errc::key_not_found);
        }
        return pos->value();
    }

    /** Read an existing mapped value.
     @param key Key or array index to look up.
     @return A reference to the selected child or a lookup diagnostic.
     @tparam K The lookup argument type.
    */
    template <class K>
    [[nodiscard]] result<mapped_type const&> try_at(K const& key) const& noexcept {
        auto const pos = find(key);
        if (pos == end()) {
            return detail::value_failure(errc::key_not_found);
        }
        return pos->value();
    }

    /** A temporary map cannot lend a mapped value.
     @tparam K Lookup key type.
    */
    template <class K>
    [[nodiscard]] result<mapped_type const&> try_at(K const&) const&& = delete;

    /** Insert only if no equivalent key exists.
     @param key Key or array index to look up.
     @param mapped New mapped value.
     @return Success or an owned diagnostic describing the failure.
    */
    result<void> try_emplace(key_type key, mapped_type mapped) {
        if (contains(key)) {
            return detail::value_failure(errc::duplicate_key);
        }
        entries_.emplace_back(std::move(key), std::move(mapped), get_allocator());
        return {};
    }

    /** Insert a new key or explicitly replace its value.
     @param key Key or array index to look up.
     @param mapped New mapped value.
    */
    void insert_or_assign(key_type key, mapped_type mapped) {
        auto const pos = find(key);
        if (pos == end()) {
            entries_.emplace_back(std::move(key), std::move(mapped), get_allocator());
        } else {
            pos->value() = std::move(mapped);
        }
    }

    /** Erase one key preserving order and invalidating outstanding iterators.
     @param key Key or array index to look up.
     @return True if an entry was removed.
     @tparam K The lookup argument type.
    */
    template <class K>
    bool erase(K const& key) {
        auto const pos = find(key);
        if (pos == end()) {
            return false;
        }
        basic_map replacement(get_allocator());
        replacement.reserve(size() - 1);
        for (auto it = begin(); it != end(); ++it) {
            if (it != pos) {
                replacement.entries_.push_back(*it);
            }
        }
        entries_.swap(replacement.entries_);
        return true;
    }
#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Access an existing key or throw.
     @param key Key or array index to look up.
     @return A reference to the selected child.
     @tparam K The lookup argument type.
    */
    template <class K>
    auto& at(K const& key) & {
        return try_at(key).value();
    }

    /** Read an existing key or throw.
     @param key Key or array index to look up.
     @return A reference to the selected child.
     @tparam K The lookup argument type.
    */
    template <class K>
    [[nodiscard]] auto const& at(K const& key) const& {
        return try_at(key).value();
    }

    /** Insert a unique key or throw on a duplicate.
     @param key Key or array index to look up.
     @param mapped New mapped value.
    */
    void emplace(key_type key, mapped_type mapped) {
        try_emplace(std::move(key), std::move(mapped)).value();
    }
#endif
    /** Compare maps independently of their insertion order.
     @param x Left operand.
     @param y Right operand.
     @return True when both operands have equivalent content.
    */
    friend bool operator==(basic_map const& x, basic_map const& y) noexcept {
        if (x.size() != y.size()) {
            return false;
        }
        return std::all_of(x.begin(), x.end(), [&](auto const& e) {
            auto const pos = y.find(e.key());
            return pos != y.end() && e.value() == pos->value();
        });
    }
};
}  // namespace webcpp::cbor

#endif  // WEBCPP_CBOR_VALUE_CONTAINERS_HPP
