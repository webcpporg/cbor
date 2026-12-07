// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_CURSOR_HPP
#define WEBCPP_CBOR_CURSOR_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/detail/event_receiver.hpp>
#include <webcpp/cbor/parser.hpp>

#include <ranges>

namespace webcpp::cbor {

/** Explicit complete-buffer cursor framing. */
enum class cursor_mode {
    /** Require exactly one root and reject trailing bytes. */ single,
    /** Accept zero or more consecutive complete roots. */ sequence,
};

namespace detail {

/** Value-owned capture state with no pointer back into its owning cursor. */
template <class Traits>
struct cursor_capture {
    /** The accepted event awaiting delivery to the cursor caller. */
    std::optional<basic_event_view<Traits>> event{};

    /** Accepts exactly one event before suspending the shared parser. */
    basic_result<event_action, Traits> operator()(basic_event_view<Traits> value) {
        event = value;
        return event_action::stop;
    }
};

}  // namespace detail

/** A complete-buffer pull cursor sharing the incremental parser's event engine.
 @tparam Traits Fixed storage and diagnostic capacities.
*/
template <class Traits = default_traits>
class basic_cursor {
    /** Concrete event-capture handler. */
    using receiver_type = detail::event_receiver<detail::cursor_capture<Traits>, Traits>;
    /** Shared bounded parser implementation. */
    using parser_type = basic_parser<receiver_type, Traits>;
    /** Original immutable encoded input. */
    bytes_view input_;
    /** Runtime policy for the entire cursor traversal. */
    read_options options_;
    /** Selected single-item or sequence framing. */
    cursor_mode mode_;
    /** Physical next byte in original input. */
    std::size_t position_{};
    /** Original physical offset of the current parser root. */
    std::size_t root_origin_{};
    /** Header work completed by prior sequence roots. */
    std::uint64_t prior_items_{};
    /** Parser with independent value-owned capture state. */
    parser_type parser_;
    /** Sticky first cursor diagnostic. */
    std::optional<basic_diagnostic<Traits>> failure_{};
    /** Normal end remains distinct from an error. */
    bool ended_{};

    /** Relocates a parser diagnostic into original sequence input. */
    [[nodiscard]] basic_diagnostic<Traits> relocate(basic_diagnostic<Traits> error) const {
        if (error.offset) {
            *error.offset += root_origin_;
        }
        if (error.item_offset) {
            *error.item_offset += root_origin_;
        }
        return error;
    }

public:
    /** Binds immutable input without retaining external parser scratch.
     @param input Encoded bytes that outlive the cursor and borrowed event payloads.
     @param options Limits for the full cursor traversal.
     @param mode Explicit root framing.
    */
    explicit basic_cursor(bytes_view input, read_options options = read_options(),
                          cursor_mode mode = cursor_mode::single)
        : input_(input),
          options_(options),
          mode_(mode),
          parser_(receiver_type(detail::cursor_capture<Traits>{}), options) {}

    /** Refuses borrowing a temporary owning contiguous range.
     @tparam Range The rejected owning range.
     @param input The rejected temporary.
     @param options Runtime limits.
     @param mode Explicit root framing.
    */
    template <class Range>
        requires(std::ranges::contiguous_range<Range> && !std::ranges::borrowed_range<Range>)
    basic_cursor(Range&& input, read_options options = read_options(),
                 cursor_mode mode = cursor_mode::single) = delete;

    /** Delivers one accepted event, normal end or the sticky first failure.
     @return An event descriptor, nullopt for normal end, or an owned diagnostic.
     @note Payloads borrow the original immutable input; no transport buffer is owned.
    */
    [[nodiscard]] basic_result<std::optional<basic_event_view<Traits>>, Traits> next() {
        if (failure_) {
            return *failure_;
        }
        if (ended_) {
            return std::optional<basic_event_view<Traits>>{};
        }
        const auto configuration = detail::check_read_options<Traits>(options_, input_.size());
        if (!configuration) {
            failure_ = configuration.error();
            return *failure_;
        }
        for (;;) {
            if (mode_ == cursor_mode::sequence && position_ == input_.size() &&
                parser_.phase_ == parser_type::phase::document_begin) {
                ended_ = true;
                return std::optional<basic_event_view<Traits>>{};
            }
            auto& captured = parser_.handler().consumer().event;
            captured.reset();
            const auto progress = parser_.write_some(input_.subspan(position_));
            if (!progress) {
                failure_ = relocate(progress.error());
                return *failure_;
            }
            position_ += progress->consumed;
            if (captured) {
                auto event = *captured;
                event.location_.offset += root_origin_;
                event.location_.item_offset += root_origin_;
                return std::optional<basic_event_view<Traits>>(event);
            }
            if (progress->status == parse_status::need_input) {
                const auto finished = parser_.finish();
                if (!finished) {
                    failure_ = relocate(finished.error());
                    return *failure_;
                }
            }
            if (mode_ == cursor_mode::single) {
                if (position_ != input_.size()) {
                    failure_ = detail::failure<Traits>(errc::trailing_data, error_stage::syntax,
                                                       position_, position_);
                    return *failure_;
                }
                ended_ = true;
                return std::optional<basic_event_view<Traits>>{};
            }
            prior_items_ += parser_.work_.examined;
            root_origin_ = position_;
            parser_.reset();
            parser_.options_.max_items = options_.max_items - prior_items_;
        }
    }

    /** Starts a new traversal over replacement input with the current options and mode.
     @param input New borrowed immutable bytes.
    */
    void reset(bytes_view input) { reset(input, options_, mode_); }

    /** Rebinds input, options and framing for a new independent traversal.
     @param input New borrowed immutable bytes.
     @param options New runtime limits.
     @param mode New framing mode.
    */
    void reset(bytes_view input, read_options options, cursor_mode mode) {
        input_ = input;
        options_ = options;
        mode_ = mode;
        position_ = 0;
        root_origin_ = 0;
        prior_items_ = 0;
        parser_ = parser_type(receiver_type(detail::cursor_capture<Traits>{}), options);
        failure_.reset();
        ended_ = false;
    }
};

/** Default-capacity complete-buffer cursor. */
using bytes_cursor = basic_cursor<>;

}  // namespace webcpp::cbor

#endif  // WEBCPP_CBOR_CURSOR_HPP
