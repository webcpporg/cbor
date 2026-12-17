// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_DETAIL_DOM_WRITER_HPP
#define WEBCPP_CBOR_DETAIL_DOM_WRITER_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/encoder.hpp>
#include <webcpp/cbor/value.hpp>

#include <boost/container/vector.hpp>

#include <algorithm>
#include <array>
#include <concepts>
#include <memory>
#include <utility>
#include <vector>

namespace webcpp::cbor::detail {

/** The allocation domain is shared by each kind of document root. */
template <class Document>
using document_allocator = decltype(std::declval<Document const&>().get_allocator());

/** Values and their containers can be borrowed directly as document roots. */
template <class Document>
concept dom_root = std::same_as<Document, basic_value<document_allocator<Document>>> ||
                   std::same_as<Document, basic_array<document_allocator<Document>>> ||
                   std::same_as<Document, basic_map<document_allocator<Document>>> ||
                   std::same_as<Document, basic_tag<document_allocator<Document>>>;

/** Writes an editable document without recursion or a second tree. */
template <class Allocator, class ByteAllocator>
class dom_writer {
    /** Borrowed node type for this allocation domain. */
    using node = basic_value<Allocator>;
    /** Returned byte container and contiguous reorder storage. */
    using buffer = std::vector<std::uint8_t, ByteAllocator>;

    /** Appends encoded spans to the caller's eventual output vector. */
    struct buffer_sink {
        /** Output owned by the enclosing serialization call. */
        buffer& output;

        /** Rejects impossible vector sizes before inserting a whole span. */
        result<void> write(bytes_view input) {
            if (input.size() > output.max_size() - output.size()) {
                return failure<default_traits>(errc::size_limit, error_stage::resource);
            }
            if (!input.empty()) {
                output.insert(output.end(), input.begin(), input.end());
            }
            return {};
        }
    };

    /** An open container, whose children are read by index from the unmodified tree. */
    struct frame {
        /** Borrowed array, empty for an open map. */
        basic_array<Allocator> const* elements{};
        /** Borrowed map, empty for an open array. */
        basic_map<Allocator> const* entries{};
        /** Next array element or map pair. */
        std::size_t index{};
        /** First ordering record owned by this map. */
        std::size_t base{};
        /** True after descending into the key and before descending into its mapped value. */
        bool pending{};
    };

    /** Half-open encoded key and pair spans, valid across output reallocations. */
    struct record {
        /** Start of the first key byte, including any tags. */
        std::size_t first{};
        /** End of the key and beginning of its mapped value. */
        std::size_t middle{};
        /** First byte following this pair. */
        std::size_t last{};

        /** Returns a complete encoded key from a stable output span. */
        [[nodiscard]] bytes_view key(bytes_view bytes) const {
            return bytes.subspan(first, middle - first);
        }
    };

    /** Rebinds ordering storage to the allocator selected for the output. */
    using record_allocator = std::allocator_traits<ByteAllocator>::template rebind_alloc<record>;
    /** Desired output order and float policy. */
    encoding_profile profile_;
    /** Mutable bytes, private until the encoder reports a complete item. */
    buffer& output_;
    /** Reused only for maps whose initial order does not match the profile. */
    buffer scratch_;
    /** Simultaneous records of maps with deterministic output. */
    boost::container::vector<record, record_allocator> order_;
    /** Core encoder handles wire headers, checked byte counts and output limits. */
    basic_encoder<buffer_sink> encoder_;
    /** The core encoder checks depth before a new frame is used. */
    std::array<frame, default_traits::max_depth> stack_{};
    /** Number of open containers. */
    std::size_t used_{};

    /** The owning writer sorts encoded spans before publishing, so disable the streaming
        encoder's preordered-key check while preserving all resource limits. */
    static encode_options wire_options(encode_options options) noexcept {
        options.profile = encoding_profile::general;
        return options;
    }

    /** Reorders complete key/value spans after all nested maps have been normalized. */
    result<void> sort_map(std::size_t base) {
        if (order_.size() - base < 2) {
            return {};
        }
        const bytes_view bytes(output_);
        const auto first = order_[base].first;
        const auto begin = order_.begin() + static_cast<std::ptrdiff_t>(base);
        const auto end = order_.end();
        const auto before = [&](record const& left, record const& right) {
            return compare_keys(left.key(bytes), right.key(bytes), profile_) < 0;
        };
        const bool ordered = std::is_sorted(begin, end, before);
        if (!ordered) {
            std::sort(begin, end, before);
        }
        // Preferred encoding can collapse distinct NaN payloads to the same map key.
        for (auto it = begin + 1; it != end; ++it) {
            if (!before(*(it - 1), *it)) {
                return failure<default_traits>(errc::non_deterministic_encoding,
                                               error_stage::validation);
            }
        }
        if (!ordered) {
            scratch_.clear();
            scratch_.reserve(bytes.size() - first);
            for (auto it = begin; it != end; ++it) {
                const auto pair = bytes.subspan(it->first, it->last - it->first);
                scratch_.insert(scratch_.end(), pair.begin(), pair.end());
            }
            std::copy(scratch_.begin(), scratch_.end(), output_.data() + first);
        }
        return {};
    }

    /** Encodes one leaf without converting its representation through a JSON model. */
    result<void> leaf(node const& current) {
        switch (current.kind()) {
            case kind::integer: {
                const auto n = current.get_integer();
                return n.negative ? encoder_.negative_integer(n.argument)
                                  : encoder_.unsigned_integer(n.argument);
            }
            case kind::floating_point: {
                const auto f = current.get_floating_point();
                return encoder_.floating_point(
                    profile_ == encoding_profile::general ? f : preferred_float(f));
            }
            case kind::string: return encoder_.text(current.get_string().get());
            case kind::bytes: {
                auto const& bytes = current.get_bytes();
                return encoder_.bytes({bytes.data(), bytes.size()});
            }
            case kind::bool_: return encoder_.boolean(current.get_bool());
            case kind::null: return encoder_.null();
            case kind::undefined: return encoder_.undefined();
            case kind::simple: return encoder_.simple(current.get_simple().get());
            default: return failure<default_traits>(errc::invalid_state, error_stage::output);
        }
    }

    /** Stores the stable source of a newly opened array. */
    result<void> enter(basic_array<Allocator> const* elements) {
        const auto opened = encoder_.begin_array(elements->size());
        if (!opened) {
            return opened.error();
        }
        stack_[used_++] = frame{.elements = elements};
        return {};
    }

    /** Associates the next set of key-ordering records with an open map. */
    result<void> enter(basic_map<Allocator> const* entries) {
        const auto opened = encoder_.begin_map(entries->size());
        if (!opened) {
            return opened.error();
        }
        stack_[used_++] = frame{.entries = entries, .base = order_.size()};
        return {};
    }

    /** Emits a tag chain and either one leaf or a definite-length container header. */
    result<void> enter(node const* current) {
        while (current->is_tag()) {
            auto const& tag = current->get_tag();
            const auto written = encoder_.tag(tag.number());
            if (!written) {
                return written.error();
            }
            current = std::addressof(tag.value());
        }
        if (auto const* elements = current->if_array()) {
            return enter(elements);
        }
        if (auto const* entries = current->if_map()) {
            return enter(entries);
        }
        return leaf(*current);
    }

    /** Starts a document whose outermost tag was supplied separately. */
    result<void> enter(basic_tag<Allocator> const* tag) {
        const auto written = encoder_.tag(tag->number());
        if (!written) {
            return written.error();
        }
        return enter(std::addressof(tag->value()));
    }

    /** Selects the next map child, delimiting its key once all descendants are encoded. */
    result<node const*> next_map(frame& parent) {
        auto const& map = *parent.entries;
        const bool sort = profile_ != encoding_profile::general;
        if (parent.pending) {
            if (sort) {
                order_.back().middle = output_.size();
            }
            parent.pending = false;
            return std::addressof(map.begin()[parent.index++].value());
        }
        if (sort && parent.index != 0) {
            order_.back().last = output_.size();
        }
        if (parent.index != map.size()) {
            if (sort) {
                order_.push_back(record{.first = output_.size()});
            }
            parent.pending = true;
            return std::addressof(map.begin()[parent.index].key());
        }
        if (sort) {
            const auto sorted = sort_map(parent.base);
            if (!sorted) {
                return sorted.error();
            }
            order_.resize(parent.base);
        }
        const auto closed = encoder_.end_map();
        if (!closed) {
            return closed.error();
        }
        --used_;
        return static_cast<node const*>(nullptr);
    }

    /** Returns a borrowed child or a null pointer after closing the current container. */
    result<node const*> advance() {
        auto& parent = stack_[used_ - 1];
        if (parent.entries != nullptr) {
            return next_map(parent);
        }
        auto const& array = *parent.elements;
        if (parent.index != array.size()) {
            return std::addressof(array[parent.index++]);
        }
        const auto closed = encoder_.end_array();
        if (!closed) {
            return closed.error();
        }
        --used_;
        return static_cast<node const*>(nullptr);
    }

public:
    /** Binds empty output storage, its allocation domain and encoding policy. */
    dom_writer(buffer& output, encode_options options)
        : profile_(options.profile),
          output_(output),
          scratch_(output.get_allocator()),
          order_(record_allocator(output.get_allocator())),
          encoder_(buffer_sink{output}, wire_options(options)) {}

    /** Emits exactly one tree and validates completion before the caller publishes it. */
    template <dom_root Document>
    result<std::size_t> write(Document const& root) {
        const auto started = enter(std::addressof(root));
        if (!started) {
            return started.error();
        }
        while (used_ != 0) {
            auto next = advance();
            if (!next) {
                return next.error();
            }
            if (*next != nullptr) {
                const auto entered = enter(*next);
                if (!entered) {
                    return entered.error();
                }
            }
        }
        return encoder_.finish();
    }
};

}  // namespace webcpp::cbor::detail

#endif  // WEBCPP_CBOR_DETAIL_DOM_WRITER_HPP
