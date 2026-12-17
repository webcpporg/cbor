// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_DETAIL_DOM_BUILDER_HPP
#define WEBCPP_CBOR_DETAIL_DOM_BUILDER_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/events.hpp>
#include <webcpp/cbor/value.hpp>

#include <boost/container/string.hpp>
#include <boost/container/vector.hpp>

#include <memory>
#include <optional>
#include <utility>

namespace webcpp::cbor::detail {

/** Maximum combined container and tag nesting accepted by an owning parser. */
inline constexpr std::size_t dom_depth_limit =
    default_traits::max_depth + default_traits::max_tags_per_item;

/** Materializes only committed wire items, keeping transport fragments private. */
template <class Allocator>
class dom_builder {
    /** Native allocator-aware node. */
    using node = basic_value<Allocator>;

    /** Reuses the document allocation domain for temporary storage. */
    template <class T>
    using scratch_allocator = std::allocator_traits<Allocator>::template rebind_alloc<T>;

    /** A container whose children are currently being parsed. */
    struct frame {
        /** The incomplete array or map. */
        node container;
        /** Number of tags belonging to this container and its ancestors. */
        std::size_t retained{};
        /** A complete map key has been inserted but still needs its mapped value. */
        bool pending{};
    };

    /** Allocation domain retained across explicit resets. */
    Allocator allocator_;
    /** Open frames grow only with observed depth, never with untrusted length fields. */
    boost::container::vector<frame, growth_allocator<scratch_allocator<frame>>> stack_;
    /** Outer tags survive nested containers and are applied from inside out. */
    boost::container::vector<std::uint64_t, scratch_allocator<std::uint64_t>> tags_;
    /** Text fragments may end within a code point until the SAX parser closes the string. */
    boost::container::basic_string<char, std::char_traits<char>, scratch_allocator<char>> text_;
    /** The current byte string or completed root, never exposed before document completion. */
    std::optional<node> result_;

    /** Preserves the original key offset, including any leading tags. */
    [[nodiscard]] diagnostic located(diagnostic error, event_location where) const {
        error.offset = where.item_offset;
        error.item_offset = where.item_offset;
        for (auto const& current : stack_) {
            if (current.container.is_map()) {
                auto const count = current.container.get_map().size();
                error.append({
                    current.pending ? path_kind::map_value : path_kind::map_key,
                    count - static_cast<std::size_t>(current.pending),
                });
            } else {
                error.append({path_kind::array_element, current.container.get_array().size()});
            }
        }
        return error;
    }

    /** Rejects duplicates when the complete key becomes available, before reading a value. */
    result<event_action> map_child(frame& parent, node child, event_location where) {
        auto& map = parent.container.get_map();
        if (parent.pending) {
            map.begin()[map.size() - 1].value() = std::move(child);
        } else {
            const auto inserted = map.try_emplace(std::move(child), node(allocator_));
            if (!inserted) {
                return located(inserted.error(), where);
            }
        }
        parent.pending = !parent.pending;
        return event_action::proceed;
    }

    /** Wraps the completed child in its own tags and commits it to its immediate parent. */
    result<event_action> attach(node child, event_location where) {
        const auto retained = stack_.empty() ? 0 : stack_.back().retained;
        while (tags_.size() > retained) {
            node outer(allocator_);
            outer.emplace_tag(tags_.back(), std::move(child));
            tags_.pop_back();
            child = std::move(outer);
        }
        if (stack_.empty()) {
            result_.emplace(std::move(child));
            return event_action::proceed;
        }
        auto& parent = stack_.back();
        if (parent.container.is_map()) {
            return map_child(parent, std::move(child), where);
        }
        parent.container.get_array().push_back(std::move(child));
        return event_action::proceed;
    }

    /** Handles the scalar payloads supplied by the checked event parser. */
    result<event_action> scalar(event_view const& event) {
        const auto where = event.location();
        switch (event.type()) {
            case event_kind::unsigned_integer:
            case event_kind::negative_integer: {
                const integer number{
                    .negative = event.type() == event_kind::negative_integer,
                    .argument = *event.as_uint64(),
                };
                return attach(node(number, allocator_), where);
            }
            case event_kind::boolean: return attach(node(*event.as_bool(), allocator_), where);
            case event_kind::null: return attach(node(allocator_), where);
            case event_kind::undefined: return attach(node(undefined, allocator_), where);
            case event_kind::simple: {
                auto value = simple_value::try_make(*event.as_simple());
                if (!value) {
                    return located(value.error(), where);
                }
                return attach(node(*value, allocator_), where);
            }
            case event_kind::floating_point: {
                node value(allocator_);
                const auto stored = value.try_emplace_floating_point(*event.as_float_bits());
                if (!stored) {
                    return located(stored.error(), where);
                }
                return attach(std::move(value), where);
            }
            default: return located(failure<default_traits>(errc::invalid_state), where);
        }
    }

    /** Transfers an owned string only after the parser has checked every UTF-8 chunk. */
    result<event_action> end_text(event_location where) {
        auto text =
            basic_text_string<Allocator>::try_make({text_.data(), text_.size()}, allocator_);
        text_.clear();
        if (!text) {
            return located(text.error(), where);
        }
        return attach(node(std::move(*text), allocator_), where);
    }

    /** Accumulates binary data directly in the eventual byte string. */
    result<event_action> bytes_event(event_view const& event) {
        if (event.type() == event_kind::begin_bytes) {
            result_.emplace(allocator_).emplace_bytes();
        } else if (!result_) {
            return located(failure<default_traits>(errc::invalid_state), event.location());
        } else if (event.type() == event_kind::bytes_part) {
            auto& output = result_->get_bytes();
            const auto part = *event.as_bytes_part();
            output.insert(output.end(), part.begin(), part.end());
        } else {
            node child(std::move(*result_));
            result_.reset();
            return attach(std::move(child), event.location());
        }
        return event_action::proceed;
    }

public:
    /** Binds temporary and retained allocations to the same allocator. */
    explicit dom_builder(Allocator const& allocator)
        : allocator_(allocator),
          stack_(growth_allocator<scratch_allocator<frame>>(allocator)),
          tags_(scratch_allocator<std::uint64_t>(allocator)),
          text_(scratch_allocator<char>(allocator)) {}

    /** Processes only events from the owning parser. */
    result<event_action> operator()(event_view const& event) {
        const auto type = event.type();
        if ((type == event_kind::tag || type == event_kind::begin_array ||
             type == event_kind::begin_map) &&
            stack_.size() + tags_.size() >= dom_depth_limit) {
            auto problem =
                located(failure<default_traits>(errc::depth_limit, error_stage::resource),
                        event.location());
            problem.offset = event.location().offset;
            return problem;
        }
        switch (event.type()) {
            case event_kind::tag: tags_.push_back(*event.as_uint64()); break;
            case event_kind::begin_array:
            case event_kind::begin_map: {
                auto& current = stack_.emplace_back(frame{node(allocator_), tags_.size()});
                if (event.type() == event_kind::begin_map) {
                    current.container.emplace_map();
                } else {
                    current.container.emplace_array();
                }
                break;
            }
            case event_kind::end_array:
            case event_kind::end_map: {
                node child(std::move(stack_.back().container));
                stack_.pop_back();
                return attach(std::move(child), event.location());
            }
            case event_kind::text_part: {
                const auto part = *event.as_text_part();
                text_.append(part.data(), part.size());
                break;
            }
            case event_kind::end_text: return end_text(event.location());
            case event_kind::begin_bytes:
            case event_kind::bytes_part:
            case event_kind::end_bytes: return bytes_event(event);
            case event_kind::document_begin:
            case event_kind::document_end:
            case event_kind::begin_text:
            case event_kind::begin_text_chunk:
            case event_kind::end_text_chunk:
            case event_kind::begin_bytes_chunk:
            case event_kind::end_bytes_chunk: break;
            default: return scalar(event);
        }
        return event_action::proceed;
    }

    /** Discards all incomplete state while retaining scratch capacity. */
    void reset() {
        result_.reset();
        stack_.clear();
        tags_.clear();
        text_.clear();
    }

    /** Moves out a completed root exactly once. */
    [[nodiscard]] result<node> release() {
        if (!result_) {
            return failure<default_traits>(errc::invalid_state);
        }
        node out(std::move(*result_));
        result_.reset();
        return out;
    }
};

}  // namespace webcpp::cbor::detail

#endif  // WEBCPP_CBOR_DETAIL_DOM_BUILDER_HPP
