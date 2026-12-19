// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_ADAPTERS_WIRE_HPP
#define WEBCPP_CBOR_ADAPTERS_WIRE_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/encoder.hpp>
#include <webcpp/cbor/sink.hpp>
#include <webcpp/cbor/views/container.hpp>
#include <webcpp/cbor/views/item.hpp>
#include <webcpp/cbor/views/string.hpp>

#include <webcpp/wire/destination.hpp>
#include <webcpp/wire/output.hpp>
#include <webcpp/wire/project.hpp>
#include <webcpp/wire/schema.hpp>

#include <boost/system/error_code.hpp>

#include <array>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace webcpp::cbor::adapters {

/** Override the CBOR key of one described data member.

    The default null view defers to webcpp::wire::field_name and then to the
    described identifier. A non-null view is written as a definite text key.
    @tparam Member Pointer to a described public data member.
*/
template <auto Member>
inline constexpr std::string_view field_name{};

namespace detail {

/** A machine integer the mapping converts with an exact range check. */
template <class T>
concept integer_leaf = std::integral<T> && !std::same_as<T, bool> && !std::same_as<T, char> &&
                       !std::same_as<T, wchar_t> && !std::same_as<T, char8_t> &&
                       !std::same_as<T, char16_t> && !std::same_as<T, char32_t> &&
                       std::same_as<T, std::remove_cv_t<T>> && sizeof(T) <= 8;

/** A binary payload: CBOR byte strings map to vectors of std::byte. */
template <class T>
concept byte_leaf = std::same_as<T, std::vector<std::byte>>;

/** IEEE binary32 and binary64 values. */
template <class T>
concept float_leaf = std::same_as<T, float> || std::same_as<T, double>;

/** Bind CBOR to the shared Wire schema.

    std::string is UTF-8 text (major type 3), std::vector<std::byte> a byte
    string, integers use major types 0 and 1 exactly, bool is a simple value
    and float and double keep their IEEE width. Records are maps with text
    keys. Dynamic maps have text or integer keys.
*/
struct wire_binding {
    /** The CBOR override wins over webcpp::wire::field_name. */
    template <auto Member>
    static constexpr std::string_view override_name = field_name<Member>;
    /** Leaves with an exact CBOR representation. */
    template <class T>
    static constexpr bool leaf = integer_leaf<T> || byte_leaf<T> || float_leaf<T> ||
                                 std::same_as<T, bool> || std::same_as<T, std::string>;
    /** Dynamic keys are text or integers. */
    template <class K>
    static constexpr bool map_key = std::same_as<K, std::string> || integer_leaf<K>;

    /** Map shared conditions to the CBOR codes that already name them. */
    static boost::system::error_code error(wire::errc why) noexcept {
        switch (why) {
            case wire::errc::type_mismatch: return errc::type_mismatch;
            case wire::errc::integer_overflow: return errc::number_out_of_range;
            case wire::errc::duplicate_key: return errc::duplicate_key;
            case wire::errc::invalid_text: return errc::invalid_utf8;
            case wire::errc::insufficient_buffer: return errc::output_too_small;
            case wire::errc::invalid_state: return errc::invalid_state;
            case wire::errc::unsupported_value: return errc::unsupported_representation;
            default: return wire::make_error_code(why);
        }
    }
};

/** Encode the head of a key into a small buffer, for profile ordering. */
struct key_head {
    std::array<std::uint8_t, 9> bytes{};
    std::size_t size{};

    key_head(std::uint8_t major, std::uint64_t argument) noexcept {
        auto const base = static_cast<std::uint8_t>(major << 5);
        if (argument < 24) {
            bytes[0] = static_cast<std::uint8_t>(base | argument);
            size = 1;
            return;
        }
        std::size_t width = argument <= 0xff ? 1 : argument <= 0xffff ? 2
                          : argument <= 0xffffffffULL ? 4 : 8;
        bytes[0] = static_cast<std::uint8_t>(base | (width == 1 ? 24 : width == 2 ? 25
                                                    : width == 4 ? 26 : 27));
        for (std::size_t i = 0; i < width; ++i)
            bytes[1 + i] = static_cast<std::uint8_t>(argument >> ((width - 1 - i) * 8));
        size = 1 + width;
    }
};

/** The head and payload of a preferred definite encoding of a key. */
inline key_head head_of(std::string const& text) noexcept { return {3, text.size()}; }

template <integer_leaf K>
key_head head_of(K value) noexcept {
    if constexpr (std::is_signed_v<K>) {
        if (value < 0)
            return {1, static_cast<std::uint64_t>(-(value + 1))};
    }
    return {0, static_cast<std::uint64_t>(value)};
}

inline std::string_view payload_of(std::string const& text) noexcept { return text; }

template <integer_leaf K>
std::string_view payload_of(K) noexcept {
    return {};
}

/** Compare two encoded keys: byte-wise (core deterministic) or length first. */
template <class K>
bool encoded_less(K const& a, K const& b, encoding_profile profile) noexcept {
    auto const ha = head_of(a), hb = head_of(b);
    auto const pa = payload_of(a), pb = payload_of(b);
    if (profile == encoding_profile::rfc8949_length_first) {
        auto const la = ha.size + pa.size(), lb = hb.size + pb.size();
        if (la != lb)
            return la < lb;
    }
    std::string const ea(reinterpret_cast<char const*>(ha.bytes.data()), ha.size);
    std::string const eb(reinterpret_cast<char const*>(hb.bytes.data()), hb.size);
    if (auto const c = wire::compare_bytes(ea, eb); c != 0) {
        // Heads of different size never share a prefix that decides the payload.
        if (ha.size == hb.size || profile != encoding_profile::rfc8949_length_first)
            return c < 0;
    }
    return wire::compare_bytes(pa, pb) < 0;
}

/** Present a CBOR encoder as a Wire structural writer.

    Records and maps are definite maps, sequences are definite arrays when the
    size is known and indefinite otherwise. Under a deterministic profile
    record keys use the length-first permutation (which equals the byte-wise
    order for definite text keys) and dynamic keys are sorted by their
    encodings. The encoder validates the order again.
    @tparam Encoder A CBOR basic_encoder.
*/
template <class Encoder>
struct wire_writer {
    using result_type = basic_result<void, typename Encoder::traits_type>;
    /** Encoder borrowed for one step. */
    Encoder& out;

    result_type begin_record(std::size_t n) { return out.begin_map(n); }
    result_type field(std::string_view name) { return out.text(name); }
    result_type end_record() { return out.end_map(); }
    result_type begin_sequence(std::optional<std::size_t> n) {
        return n ? out.begin_array(*n) : out.begin_array(indefinite);
    }
    result_type end_sequence() { return out.end_array(); }
    result_type begin_map(std::optional<std::size_t> n) {
        return n ? out.begin_map(*n) : out.begin_map(indefinite);
    }
    result_type end_map() { return out.end_map(); }

    template <class T>
    result_type leaf(T const& value) {
        if constexpr (std::same_as<T, bool>) {
            return out.boolean(value);
        } else if constexpr (integer_leaf<T>) {
            if constexpr (std::is_signed_v<T>) {
                if (value < 0)
                    return out.negative_integer(static_cast<std::uint64_t>(-(value + 1)));
            }
            return out.unsigned_integer(static_cast<std::uint64_t>(value));
        } else if constexpr (std::same_as<T, std::string>) {
            return out.text(value);
        } else if constexpr (std::same_as<T, double>) {
            return out.floating_point({float_width::binary64, std::bit_cast<std::uint64_t>(value)});
        } else if constexpr (std::same_as<T, float>) {
            return out.floating_point({float_width::binary32, std::bit_cast<std::uint32_t>(value)});
        } else {
            static_assert(byte_leaf<T>);
            return out.bytes(
                bytes_view(reinterpret_cast<std::uint8_t const*>(value.data()), value.size()));
        }
    }

    template <class K>
    result_type map_key(K const& key) {
        return leaf(key);
    }

    [[nodiscard]] wire::key_order record_order() const noexcept {
        return out.profile() == encoding_profile::general ? wire::key_order::declaration
                                                           : wire::key_order::length_first;
    }

    [[nodiscard]] bool sort_map_keys() const noexcept {
        return out.profile() != encoding_profile::general;
    }

    template <class K>
    [[nodiscard]] bool map_key_less(K const& a, K const& b) const noexcept {
        return encoded_less(a, b, out.profile());
    }
};

/** Navigate lazy CBOR item views for the shared projection algorithm. */
template <class Traits>
struct view_binding : wire_binding {
    using item = views::basic_item_view<Traits>;
    using code = boost::system::error_code;

    template <class F>
    static void each_entry(item const& v, F&& f, code& ec) {
        auto map = v.as_map();
        if (!map) {
            ec = map.error().code;
            return;
        }
        for (auto entry : *map) {
            if (!entry) {
                ec = entry.error().code;
                return;
            }
            if (!f(entry->key, entry->value))
                return;
        }
    }

    template <class F>
    static void each_element(item const& v, F&& f, code& ec) {
        auto array = v.as_array();
        if (!array) {
            ec = array.error().code;
            return;
        }
        for (auto element : *array) {
            if (!element) {
                ec = element.error().code;
                return;
            }
            if (!f(*element))
                return;
        }
    }

    static std::optional<std::size_t> element_count(item const& v) {
        auto array = v.as_array();
        if (!array)
            return std::nullopt;
        auto declared = array->declared_size();
        if (!declared || *declared > (std::numeric_limits<std::size_t>::max)())
            return std::nullopt;
        return static_cast<std::size_t>(*declared);
    }

    /** A record key must be definite text; an integer key is never coerced. */
    static std::optional<std::string_view> record_key(item const& key) {
        if (key.type() != kind::text_string)
            return std::nullopt;
        auto text = key.as_text();
        if (!text)
            return std::nullopt;
        auto payload = text->contiguous();
        if (!payload)
            return std::nullopt;
        return std::string_view(*payload);
    }

    template <class K>
    static void read_key(item const& key, K& out, code& ec) {
        read_leaf(key, out, ec);
    }

    template <class T>
    static void read_leaf(item const& v, T& out, code& ec) {
        if constexpr (std::same_as<T, bool>) {
            auto b = v.as_bool();
            if (!b)
                ec = b.error().code;
            else
                out = *b;
        } else if constexpr (integer_leaf<T>) {
            auto n = v.as_integer();
            if (!n) {
                ec = n.error().code;
                return;
            }
            if (n->negative) {
                // The value is -1 - argument.
                if constexpr (std::is_signed_v<T>) {
                    using U = std::make_unsigned_t<T>;
                    auto const limit = static_cast<std::uint64_t>(
                        static_cast<U>(-(std::numeric_limits<T>::min() + 1)));
                    if (n->argument > limit) {
                        ec = errc::number_out_of_range;
                        return;
                    }
                    out = static_cast<T>(-static_cast<T>(n->argument) - 1);
                } else {
                    ec = errc::number_out_of_range;
                }
            } else if (!std::in_range<T>(n->argument)) {
                ec = errc::number_out_of_range;
            } else {
                out = static_cast<T>(n->argument);
            }
        } else if constexpr (std::same_as<T, std::string>) {
            auto text = v.as_text();
            if (!text) {
                ec = text.error().code;
                return;
            }
            out.clear();
            for (auto chunk : text->chunks()) {
                if (!chunk) {
                    ec = chunk.error().code;
                    return;
                }
                out.append(std::string_view(*chunk));
            }
        } else if constexpr (byte_leaf<T>) {
            auto bytes = v.as_bytes();
            if (!bytes) {
                ec = bytes.error().code;
                return;
            }
            out.clear();
            for (auto chunk : bytes->chunks()) {
                if (!chunk) {
                    ec = chunk.error().code;
                    return;
                }
                auto const part = *chunk;
                auto const offset = out.size();
                out.resize(offset + part.size());
                if (!part.empty())
                    std::memcpy(out.data() + offset, part.data(), part.size());
            }
        } else {
            static_assert(float_leaf<T>);
            auto bits = v.as_float_bits();
            if (!bits) {
                ec = bits.error().code;
                return;
            }
            if constexpr (std::same_as<T, double>) {
                if (bits->width == float_width::binary64) {
                    out = std::bit_cast<double>(bits->bits);
                    return;
                }
            } else {
                if (bits->width == float_width::binary32) {
                    out = std::bit_cast<float>(static_cast<std::uint32_t>(bits->bits));
                    return;
                }
            }
            auto d = v.as_double();
            if (!d) {
                ec = d.error().code;
                return;
            }
            if constexpr (std::same_as<T, double>) {
                out = *d;
            } else {
                auto const f = static_cast<float>(*d);
                if (static_cast<double>(f) != *d && !(f != f && *d != *d)) {
                    ec = errc::unsupported_representation;
                    return;
                }
                out = f;
            }
        }
    }
};

}  // namespace detail

/** A value with a finite CBOR mapping through Wire. */
template <class T>
concept wire_source = wire::source_for<T, detail::wire_binding>;

/** A value whose schema supports checked CBOR projection. */
template <class T>
concept wire_destination = wire::destination_for<T, detail::wire_binding>;

/** Write one application value as a complete CBOR root.

    The traversal submits one encoder operation per step and never builds a
    document. The encoder's profile selects the record and map key order.
    @param encoder Encoder positioned before a root.
    @param source Value kept alive and unchanged during the call.
    @return Success, or the encoder's first diagnostic.
*/
template <class Sink, class Traits, wire_source T>
[[nodiscard]] basic_result<void, Traits> write(basic_encoder<Sink, Traits>& encoder,
                                               T const& source) {
    wire::output_traversal<T, detail::wire_binding> traversal(source);
    detail::wire_writer<basic_encoder<Sink, Traits>> writer{encoder};
    do {
        auto status = traversal(writer);
        if (!status)
            return status;
    } while (!traversal.done());
    return {};
}

/** Encode one application value into an owned byte vector.
    @param source Value kept alive and unchanged during the call.
    @param ec Cleared on success, else the first failure.
    @param options Profile and limits.
    @param workspace Key storage required by deterministic profiles.
    @return The encoded bytes, or an empty vector on failure.
*/
template <wire_source T>
[[nodiscard]] std::vector<std::uint8_t> encode(T const& source, boost::system::error_code& ec,
                                            encode_options options = {},
                                            encoding_workspace workspace = {}) {
    ec.clear();
    basic_counting_sink<> counter;
    basic_encoder<basic_counting_sink<>> measure(counter, options, workspace);
    if (auto r = adapters::write(measure, source); !r) {
        ec = r.error().code;
        return {};
    }
    std::vector<std::uint8_t> bytes(measure.bytes_written());
    basic_encoder<basic_span_sink<>> writer(basic_span_sink<>(writable_bytes(bytes)), options,
                                            workspace);
    if (auto r = adapters::write(writer, source); !r) {
        ec = r.error().code;
        return {};
    }
    return bytes;
}

/** Project a lazily checked item into an application destination.

    Descendant errors are discovered during the projection and reported with
    their CBOR code. Records require definite text keys; an integer key is a
    type mismatch, never a text key. Unknown keys are rejected by default.
    @param v Item of a live view over stable input.
    @param out Destination.
    @param ec Cleared on success, else the first failure.
    @param opt Projection policy.
*/
template <class Traits, wire_destination T>
void project(views::basic_item_view<Traits> const& v, T& out, boost::system::error_code& ec,
             wire::project_options opt = {}) {
    wire::project<detail::view_binding<Traits>>(v, out, ec, opt);
}

}  // namespace webcpp::cbor::adapters

#endif  // WEBCPP_CBOR_ADAPTERS_WIRE_HPP
