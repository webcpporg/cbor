// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_PARSER_HPP
#define WEBCPP_CBOR_PARSER_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/detail/header.hpp>
#include <webcpp/cbor/detail/utf8.hpp>
#include <webcpp/cbor/events.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace webcpp::cbor {

/** The complete concrete handler contract for one diagnostic-capacity policy.
 @tparam Handler The value-owned callback receiver.
 @tparam Traits Fixed storage and diagnostic capacities.
*/
template <class Handler, class Traits>
concept event_handler_for = requires(Handler& handler, event_location location) {
    { handler.on_document_begin(location) } -> std::same_as<basic_result<event_action, Traits>>;
    { handler.on_document_end(location) } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_tag(std::uint64_t{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_unsigned_integer(std::uint64_t{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_negative_integer(std::uint64_t{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_floating_point(float_bits(), location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    { handler.on_boolean(bool{}, location) } -> std::same_as<basic_result<event_action, Traits>>;
    { handler.on_null(location) } -> std::same_as<basic_result<event_action, Traits>>;
    { handler.on_undefined(location) } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_simple(std::uint8_t{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_begin_array(std::optional<std::uint64_t>{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_end_array(std::uint64_t{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_begin_map(std::optional<std::uint64_t>{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_end_map(std::uint64_t{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_begin_text(std::optional<std::uint64_t>{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_begin_text_chunk(std::uint64_t{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_text_part(std::string_view{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    { handler.on_end_text_chunk(location) } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_end_text(std::uint64_t{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_begin_bytes(std::optional<std::uint64_t>{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_begin_bytes_chunk(std::uint64_t{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_bytes_part(bytes_view{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
    { handler.on_end_bytes_chunk(location) } -> std::same_as<basic_result<event_action, Traits>>;
    {
        handler.on_end_bytes(std::uint64_t{}, location)
    } -> std::same_as<basic_result<event_action, Traits>>;
};

/** A bounded incremental event parser owning its concrete handler by value.
 @tparam Handler The receiver implementing every required callback.
 @tparam Traits Fixed storage and diagnostic capacities.
*/
template <class Handler, class Traits = default_traits>
    requires event_handler_for<Handler, Traits>
class basic_parser {
    /** The next event-producing state. */
    enum class phase {
        document_begin,
        header,
        chunk_begin,
        payload,
        chunk_end,
        string_end,
        document_end,
        complete,
    };

    /** Explicit bounded container or string state. */
    struct frame {
        /** Array, map, text or bytes major type. */
        std::uint8_t major{};
        /** Whether the outer value has indefinite length. */
        bool indefinite{};
        /** Declared element, pair or byte count. */
        std::uint64_t declared{};
        /** Observed elements, complete pairs or payload bytes. */
        std::uint64_t observed{};
        /** Whether a map key is waiting for its value. */
        bool value_pending{};
        /** Tagged outer item start. */
        std::size_t item_start{};
        /** Physical untagged opening header. */
        std::size_t header_start{};
        /** Current logical/encoded chunk header. */
        std::size_t chunk_start{};
        /** Current chunk's declared payload bytes. */
        std::uint64_t chunk_declared{};
        /** Remaining payload bytes in the current chunk. */
        std::uint64_t chunk_remaining{};
        /** Current encoded chunk position. */
        std::uint64_t chunk_index{};
        /** Incremental UTF-8 validity for this chunk alone. */
        detail::utf8_state utf8{};

        /** Identifies the actual encoded item affected by a payload failure. */
        [[nodiscard]] std::size_t payload_item_offset() const noexcept {
            return indefinite ? chunk_start : item_start;
        }
    };

    /** Value-owned handler, which may explicitly borrow application storage. */
    Handler handler_;
    /** Runtime limits that never exceed fixed capacities. */
    read_options options_;
    /** State after the last accepted event. */
    phase phase_ = phase::document_begin;
    /** Explicit open frames, plus one terminal string frame. */
    std::array<frame, Traits::max_depth + 1> stack_{};
    /** Open frame count. */
    std::size_t stack_size_{};
    /** Open array/map count. */
    std::size_t depth_{};
    /** Cumulative consumed physical bytes. */
    std::size_t offset_{};
    /** Work counter charged once when each header starts. */
    detail::traversal_state work_{};
    /** At most one wire header is retained between writes. */
    std::array<std::uint8_t, 9> header_bytes_{};
    /** Retained header bytes. */
    std::size_t header_used_{};
    /** Required bytes for the current wire header. */
    std::size_t header_needed_{};
    /** Current physical header start. */
    std::size_t header_start_{};
    /** Current item's first leading-tag/header byte. */
    std::size_t item_start_{};
    /** Current leading tag count. */
    std::size_t tags_{};
    /** First failure retained until reset. */
    std::optional<basic_diagnostic<Traits>> failure_{};
    /** Whether the last returned progress suspended after an accepted event. */
    bool stopped_{};
    /** Whether item_complete was already returned. */
    bool reported_complete_{};

    /** Cursors share cumulative sequence work without exposing parser implementation state.
     @tparam Policy Fixed cursor capacities.
    */
    template <class Policy>
    friend class basic_cursor;

    /** Internal event value. */
    using event_type = basic_event_view<Traits>;
    /** Optional next event, with nullopt meaning more input is needed. */
    using next_result = basic_result<std::optional<event_type>, Traits>;

    /** Adds the currently active root-most structural path. */
    [[nodiscard]] basic_diagnostic<Traits> located(errc code, error_stage stage, std::size_t offset,
                                                   std::size_t item) const {
        auto error = detail::failure<Traits>(code, stage, offset, item);
        for (std::size_t i = 0; i < stack_size_; ++i) {
            auto const& current = stack_[i];
            if (current.major == 4) {
                error.append({path_kind::array_element, current.observed});
            } else if (current.major == 5) {
                error.append({
                    current.value_pending ? path_kind::map_value : path_kind::map_key,
                    current.observed,
                });
            } else if (current.indefinite) {
                error.append({path_kind::string_chunk, current.chunk_index});
            }
        }
        return error;
    }

    /** Preserves the first native or handler-provided diagnostic. */
    basic_diagnostic<Traits> poison(basic_diagnostic<Traits> error) {
        if (!failure_) {
            failure_ = error;
        }
        return *failure_;
    }

    /** Accounts for consumed bytes without overflowing physical offsets. */
    basic_result<void, Traits> consume(std::size_t count, std::size_t& consumed) {
        if (count > options_.max_input_bytes - offset_) {
            return located(errc::size_limit, error_stage::resource, options_.max_input_bytes,
                           item_start_);
        }
        offset_ += count;
        consumed += count;
        return {};
    }

    /** Records a complete value before its callback can suspend processing. */
    void complete_value() noexcept {
        tags_ = 0;
        if (stack_size_ == 0) {
            phase_ = phase::document_end;
            return;
        }
        auto& parent = stack_[stack_size_ - 1];
        if (parent.major == 5 && !parent.value_pending) {
            parent.value_pending = true;
        } else {
            parent.value_pending = false;
            ++parent.observed;
        }
        phase_ = phase::header;
    }

    /** Closes a container and commits its parent position before emitting the event. */
    event_type close_container() {
        const auto current = stack_[--stack_size_];
        --depth_;
        complete_value();
        return event_type(current.major == 4 ? event_kind::end_array : event_kind::end_map,
                          {offset_, current.item_start}, current.observed);
    }

    /** Closes a string and commits its parent position before emitting the event. */
    event_type close_string() {
        const auto current = stack_[--stack_size_];
        complete_value();
        return event_type(current.major == 3 ? event_kind::end_text : event_kind::end_bytes,
                          {offset_, current.item_start}, current.observed);
    }

    /** Recognizes container completion without requiring input for definite end events. */
    [[nodiscard]] bool definite_container_done() const noexcept {
        if (stack_size_ == 0) {
            return false;
        }
        auto const& current = stack_[stack_size_ - 1];
        return current.major >= 4 && !current.indefinite && current.observed == current.declared &&
               !current.value_pending;
    }

    /** Checks whether this header belongs to an encoded indefinite string chunk. */
    [[nodiscard]] bool in_chunks() const noexcept {
        return stack_size_ != 0 && stack_[stack_size_ - 1].major < 4;
    }

    /** Retains only a partial header, never an arbitrary input fragment. */
    basic_result<bool, Traits> gather_header(bytes_view input, std::size_t& consumed) {
        if (header_used_ == 0) {
            if (consumed == input.size()) {
                return false;
            }
            header_start_ = offset_;
            if (tags_ == 0) {
                item_start_ = offset_;
            }
            if (work_.examined == options_.max_items) {
                return located(errc::size_limit, error_stage::resource, offset_, item_start_);
            }
            ++work_.examined;
            const auto additional = input[consumed] & 0x1fU;
            header_needed_ =
                1 +
                (additional >= 24 && additional <= 27 ? std::size_t{1} << (additional - 24U) : 0);
        }
        while (header_used_ != header_needed_ && consumed != input.size()) {
            const auto byte = input[consumed];
            const auto advanced = consume(1, consumed);
            if (!advanced) {
                return advanced.error();
            }
            header_bytes_[header_used_++] = byte;
        }
        return header_used_ == header_needed_;
    }

    /** Reuses the wire decoder and maps its local offsets into the original transport stream. */
    basic_result<detail::header, Traits> decode_header() {
        detail::traversal_state local{};
        auto value = detail::read_wire_header<Traits>(bytes_view(header_bytes_).first(header_used_),
                                                      0, {}, local);
        header_used_ = 0;
        if (!value) {
            return located(static_cast<errc>(value.error().code.value()), value.error().stage,
                           header_start_ + value.error().offset.value_or(0), item_start_);
        }
        value->start = item_start_;
        value->type_offset = header_start_;
        value->payload = offset_;
        value->tag_count = tags_;
        return *value;
    }

    /** Publishes a scalar after committing the completed-item state. */
    next_result scalar(detail::header const& value) {
        const event_location location{.offset = value.type_offset, .item_offset = value.start};
        complete_value();
        switch (value.type) {
            case wire_kind::unsigned_integer:
                return std::optional<event_type>(std::in_place, event_kind::unsigned_integer,
                                                 location, value.argument);
            case wire_kind::negative_integer:
                return std::optional<event_type>(std::in_place, event_kind::negative_integer,
                                                 location, value.argument);
            case wire_kind::floating_point:
                return std::optional<event_type>(std::in_place, event_kind::floating_point,
                                                 location, value.floating());
            case wire_kind::boolean:
                return std::optional<event_type>(std::in_place, event_kind::boolean, location,
                                                 value.argument == 21);
            case wire_kind::null:
                return std::optional<event_type>(std::in_place, event_kind::null, location);
            case wire_kind::undefined:
                return std::optional<event_type>(std::in_place, event_kind::undefined, location);
            case wire_kind::simple:
                return std::optional<event_type>(std::in_place, event_kind::simple, location,
                                                 static_cast<std::uint8_t>(value.argument));
            default:
                return located(errc::invalid_state, error_stage::syntax, value.type_offset,
                               value.start);
        }
    }

    /** Starts an array, map or string without allocating from its advertised count. */
    next_result open_value(detail::header const& value) {
        if (value.major >= 4 && depth_ >= options_.max_depth.value_or(Traits::max_depth)) {
            return located(errc::depth_limit, error_stage::resource, value.type_offset,
                           value.start);
        }
        if (stack_size_ == stack_.size()) {
            return located(errc::depth_limit, error_stage::resource, value.type_offset,
                           value.start);
        }
        if (value.major < 4 && !value.indefinite &&
            (value.argument > options_.max_string_bytes ||
             // NOLINTNEXTLINE(readability-redundant-parentheses)
             value.argument > (std::numeric_limits<std::size_t>::max)())) {
            return located(errc::size_limit, error_stage::resource, value.type_offset, value.start);
        }
        frame current{};
        current.major = value.major;
        current.indefinite = value.indefinite;
        current.declared = value.argument;
        current.item_start = value.start;
        current.header_start = value.type_offset;
        current.chunk_start = value.type_offset;
        current.chunk_declared = value.argument;
        current.chunk_remaining = value.argument;
        stack_[stack_size_++] = current;
        tags_ = 0;
        if (value.major >= 4) {
            ++depth_;
            phase_ = phase::header;
        } else {
            phase_ = value.indefinite ? phase::header : phase::chunk_begin;
        }
        constexpr std::array<event_kind, 4> opening{
            event_kind::begin_bytes,
            event_kind::begin_text,
            event_kind::begin_array,
            event_kind::begin_map,
        };
        const auto event = opening[value.major - 2];
        return std::optional<event_type>(
            std::in_place, event,
            event_location{.offset = value.type_offset, .item_offset = value.start},
            value.declared_size());
    }

    /** Accepts only definite same-kind chunks and checks aggregate size before payload. */
    next_result open_chunk(detail::header const& value) {
        auto& current = stack_[stack_size_ - 1];
        if (value.major != current.major || value.indefinite) {
            return located(errc::invalid_string_chunk, error_stage::syntax, value.type_offset,
                           value.type_offset);
        }
        if (value.argument > options_.max_string_bytes - current.observed ||
            // NOLINTNEXTLINE(readability-redundant-parentheses)
            value.argument > (std::numeric_limits<std::size_t>::max)()) {
            return located(errc::size_limit, error_stage::resource, value.type_offset,
                           value.type_offset);
        }
        current.chunk_start = value.type_offset;
        current.chunk_declared = value.argument;
        current.chunk_remaining = value.argument;
        current.utf8 = {};
        phase_ = phase::payload;
        return std::optional<event_type>(
            std::in_place,
            current.major == 3 ? event_kind::begin_text_chunk : event_kind::begin_bytes_chunk,
            event_location{.offset = value.type_offset, .item_offset = value.type_offset},
            value.argument);
    }

    /** Emits one tag after checking the fixed per-item tag capacity. */
    next_result tag_event(detail::header const& value) {
        if (tags_ >= options_.max_tags_per_item.value_or(Traits::max_tags_per_item)) {
            return located(errc::tag_limit, error_stage::resource, value.type_offset, value.start);
        }
        ++tags_;
        return std::optional<event_type>(
            std::in_place, event_kind::tag,
            event_location{.offset = value.type_offset, .item_offset = value.start},
            value.argument);
    }

    /** Produces a header/boundary event or asks for more transport input. */
    next_result header_event(bytes_view input, std::size_t& consumed) {
        if (header_used_ == 0 && tags_ == 0) {
            if (definite_container_done()) {
                return std::optional<event_type>(close_container());
            }
            if (stack_size_ != 0 && stack_[stack_size_ - 1].indefinite &&
                consumed != input.size() && input[consumed] == 0xff) {
                auto const& current = stack_[stack_size_ - 1];
                if (current.major == 5 && current.value_pending) {
                    return located(errc::unexpected_break, error_stage::syntax, offset_, offset_);
                }
                const auto advanced = consume(1, consumed);
                if (!advanced) {
                    return advanced.error();
                }
                return std::optional<event_type>(current.major < 4 ? close_string()
                                                                   : close_container());
            }
        }
        const auto gathered = gather_header(input, consumed);
        if (!gathered) {
            return gathered.error();
        }
        if (!*gathered) {
            return std::optional<event_type>{};
        }
        const auto value = decode_header();
        if (!value) {
            return value.error();
        }
        if (in_chunks()) {
            return open_chunk(*value);
        }
        if (value->major == 6) {
            return tag_event(*value);
        }
        if (value->major >= 2 && value->major <= 5) {
            return open_value(*value);
        }
        return scalar(*value);
    }

    /** Validates and delivers a borrowed transport fragment without retaining it. */
    next_result payload_event(bytes_view input, std::size_t& consumed) {
        auto& current = stack_[stack_size_ - 1];
        if (consumed == input.size()) {
            return std::optional<event_type>{};
        }
        const auto length =
            // NOLINTNEXTLINE(readability-redundant-parentheses)
            (std::min)({
                static_cast<std::size_t>(current.chunk_remaining),
                input.size() - consumed,
                options_.max_input_bytes - offset_,
            });
        if (length == 0) {
            return located(errc::size_limit, error_stage::resource, offset_,
                           current.payload_item_offset());
        }
        const auto payload = input.subspan(consumed, length);
        const auto start = offset_;
        if (current.major == 3) {
            for (std::size_t i = 0; i < length; ++i) {
                if (!current.utf8.push(payload[i])) {
                    const auto advanced = consume(i + 1, consumed);
                    if (!advanced) {
                        return advanced.error();
                    }
                    return located(errc::invalid_utf8, error_stage::text, start + i,
                                   current.payload_item_offset());
                }
            }
        }
        const auto advanced = consume(length, consumed);
        if (!advanced) {
            return advanced.error();
        }
        current.chunk_remaining -= length;
        current.observed += length;
        if (current.chunk_remaining == 0) {
            phase_ = phase::chunk_end;
        }
        const event_location location{start, current.chunk_start};
        if (current.major == 3) {
            return std::optional<event_type>(
                std::in_place, event_kind::text_part, location,
                std::string_view(reinterpret_cast<char const*>(payload.data()), payload.size()));
        }
        return std::optional<event_type>(std::in_place, event_kind::bytes_part, location, payload);
    }

    /** Drains zero-byte end events before reporting need_input. */
    next_result next_event(bytes_view input, std::size_t& consumed) {
        for (;;) {
            switch (phase_) {
                case phase::document_begin:
                    phase_ = phase::header;
                    return std::optional<event_type>(std::in_place, event_kind::document_begin,
                                                     event_location{.offset = 0, .item_offset = 0});
                case phase::header: return header_event(input, consumed);
                case phase::chunk_begin: {
                    auto const& current = stack_[stack_size_ - 1];
                    phase_ = phase::payload;
                    return std::optional<event_type>(
                        std::in_place,
                        current.major == 3 ? event_kind::begin_text_chunk
                                           : event_kind::begin_bytes_chunk,
                        event_location{current.chunk_start, current.chunk_start},
                        current.chunk_declared);
                }
                case phase::payload:
                    if (stack_[stack_size_ - 1].chunk_remaining == 0) {
                        phase_ = phase::chunk_end;
                        continue;
                    }
                    return payload_event(input, consumed);
                case phase::chunk_end: {
                    auto& current = stack_[stack_size_ - 1];
                    if (current.major == 3 && !current.utf8.complete()) {
                        return located(errc::invalid_utf8, error_stage::text, offset_,
                                       current.payload_item_offset());
                    }
                    phase_ = current.indefinite ? phase::header : phase::string_end;
                    ++current.chunk_index;
                    return std::optional<event_type>(std::in_place,
                                                     current.major == 3
                                                         ? event_kind::end_text_chunk
                                                         : event_kind::end_bytes_chunk,
                                                     event_location{offset_, current.chunk_start});
                }
                case phase::string_end: return std::optional<event_type>(close_string());
                case phase::document_end:
                    phase_ = phase::complete;
                    return std::optional<event_type>(
                        std::in_place, event_kind::document_end,
                        event_location{.offset = offset_, .item_offset = 0});
                case phase::complete: return std::optional<event_type>{};
            }
        }
    }

    /** Calls the concrete handler for an internally well-typed event. */
    basic_result<event_action, Traits> dispatch(event_type const& event) {
        switch (event.type()) {
            case event_kind::document_begin: return handler_.on_document_begin(event.location());
            case event_kind::document_end: return handler_.on_document_end(event.location());
            case event_kind::tag: return handler_.on_tag(*event.as_uint64(), event.location());
            case event_kind::unsigned_integer:
                return handler_.on_unsigned_integer(*event.as_uint64(), event.location());
            case event_kind::negative_integer:
                return handler_.on_negative_integer(*event.as_uint64(), event.location());
            case event_kind::floating_point:
                return handler_.on_floating_point(*event.as_float_bits(), event.location());
            case event_kind::boolean:
                return handler_.on_boolean(*event.as_bool(), event.location());
            case event_kind::null: return handler_.on_null(event.location());
            case event_kind::undefined: return handler_.on_undefined(event.location());
            case event_kind::simple:
                return handler_.on_simple(*event.as_simple(), event.location());
            case event_kind::begin_array:
                return handler_.on_begin_array(*event.as_count(), event.location());
            case event_kind::end_array:
                return handler_.on_end_array(*event.as_uint64(), event.location());
            case event_kind::begin_map:
                return handler_.on_begin_map(*event.as_count(), event.location());
            case event_kind::end_map:
                return handler_.on_end_map(*event.as_uint64(), event.location());
            case event_kind::begin_text:
                return handler_.on_begin_text(*event.as_count(), event.location());
            case event_kind::begin_text_chunk:
                return handler_.on_begin_text_chunk(*event.as_uint64(), event.location());
            case event_kind::text_part:
                return handler_.on_text_part(*event.as_text_part(), event.location());
            case event_kind::end_text_chunk: return handler_.on_end_text_chunk(event.location());
            case event_kind::end_text:
                return handler_.on_end_text(*event.as_uint64(), event.location());
            case event_kind::begin_bytes:
                return handler_.on_begin_bytes(*event.as_count(), event.location());
            case event_kind::begin_bytes_chunk:
                return handler_.on_begin_bytes_chunk(*event.as_uint64(), event.location());
            case event_kind::bytes_part:
                return handler_.on_bytes_part(*event.as_bytes_part(), event.location());
            case event_kind::end_bytes_chunk: return handler_.on_end_bytes_chunk(event.location());
            case event_kind::end_bytes:
                return handler_.on_end_bytes(*event.as_uint64(), event.location());
        }
        return detail::failure<Traits>(errc::invalid_state, error_stage::syntax);
    }

public:
    /** Takes ownership of a concrete handler and bounded read policy.
     @param handler The callback receiver, which may be move-only.
     @param options Runtime limits checked on the first consuming operation.
    */
    explicit basic_parser(Handler handler, read_options options = {})
        : handler_(std::move(handler)), options_(options) {}

    /** Accesses mutable handler-owned output state.
     @return The handler owned by this parser.
    */
    Handler& handler() noexcept { return handler_; }

    /** Accesses immutable handler-owned output state.
     @return The handler owned by this parser.
    */
    [[nodiscard]] Handler const& handler() const noexcept { return handler_; }

    /** Consumes one root while preserving partial headers and UTF-8 across writes.
     @param input Borrowed transport input valid during this call and its callbacks.
     @return Consumed bytes and progress, or the first sticky diagnostic.
    */
    [[nodiscard]] basic_result<parse_progress, Traits> write_some(bytes_view input) {
        if (failure_) {
            return *failure_;
        }
        const auto configuration = detail::check_read_options<Traits>(options_, 0);
        if (!configuration) {
            return poison(configuration.error());
        }
        if (reported_complete_) {
            return poison(located(errc::invalid_state, error_stage::syntax, offset_, 0));
        }
        stopped_ = false;
        std::size_t consumed = 0;
        for (;;) {
            if (phase_ == phase::complete) {
                reported_complete_ = true;
                return parse_progress{.consumed = consumed, .status = parse_status::item_complete};
            }
            const auto event = next_event(input, consumed);
            if (!event) {
                return poison(event.error());
            }
            if (!*event) {
                return parse_progress{.consumed = consumed, .status = parse_status::need_input};
            }
            const auto action = dispatch(**event);
            if (!action) {
                return poison(action.error());
            }
            if (*action == event_action::stop) {
                stopped_ = true;
                return parse_progress{.consumed = consumed, .status = parse_status::stopped};
            }
        }
    }

    /** Asserts final input without invoking any handler callback.
     @return Success only after item_complete, otherwise a sticky state/EOF diagnostic.
    */
    [[nodiscard]] basic_result<void, Traits> finish() {
        if (failure_) {
            return *failure_;
        }
        const auto configuration = detail::check_read_options<Traits>(options_, 0);
        if (!configuration) {
            return poison(configuration.error());
        }
        if (stopped_) {
            return poison(located(errc::invalid_state, error_stage::syntax, offset_, item_start_));
        }
        if (reported_complete_) {
            return {};
        }
        std::size_t item = header_used_ != 0 || tags_ != 0 ? item_start_ : offset_;
        if (stack_size_ != 0 && stack_[stack_size_ - 1].major < 4 && phase_ == phase::payload) {
            item = stack_[stack_size_ - 1].payload_item_offset();
        }
        return poison(located(errc::unexpected_eof, error_stage::syntax, offset_, item));
    }

    /** Clears parser state and offsets without resetting or calling the handler. */
    void reset() {
        phase_ = phase::document_begin;
        stack_ = {};
        stack_size_ = 0;
        depth_ = 0;
        offset_ = 0;
        work_ = {};
        header_used_ = 0;
        header_needed_ = 0;
        header_start_ = 0;
        item_start_ = 0;
        tags_ = 0;
        failure_.reset();
        stopped_ = false;
        reported_complete_ = false;
    }
};

}  // namespace webcpp::cbor

#endif  // WEBCPP_CBOR_PARSER_HPP
