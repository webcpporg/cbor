// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_STREAM_PARSER_HPP
#define WEBCPP_CBOR_STREAM_PARSER_HPP

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/detail/dom_builder.hpp>
#include <webcpp/cbor/detail/event_receiver.hpp>
#include <webcpp/cbor/parser.hpp>

#include <memory>
#include <optional>

namespace webcpp::cbor {

/** Builds a mutable CBOR document across arbitrary input partitions.
 @tparam Allocator Allocation domain for the document and transient builder storage.
 @note The parser copies received payloads and never retains a borrowed input span.
 In addition to wire limits, at most 128 arrays, maps and tags may be open in total.
 Known and unknown tags are retained without semantic interpretation.
 Duplicate map keys fail as soon as the complete second key has been read.
 After a failure or release call reset before starting another document.
*/
template <class Allocator = std::allocator<std::byte>>
class basic_stream_parser {
    /** Event adapter shared by full-buffer and fragmented input. */
    using handler = detail::event_receiver<detail::dom_builder<Allocator>, default_traits>;
    /** Single SAX producer for all transport partitions. */
    basic_parser<handler> parser_;
    /** Cumulative offset for strict framing diagnostics. */
    std::size_t offset_{};
    /** True only while a complete root awaits release. */
    bool done_{};
    /** First framing or parse failure, retained until reset. */
    std::optional<diagnostic> failure_;

    /** Retains the first error and revokes access to any partial result. */
    diagnostic fail(diagnostic error) {
        if (!failure_) {
            failure_ = error;
        }
        done_ = false;
        return *failure_;
    }

    /** Rejects trailing data at its first byte across input boundaries. */
    diagnostic trailing() {
        return fail(detail::failure<default_traits>(errc::trailing_data, error_stage::syntax,
                                                    offset_, offset_));
    }

public:
    /** Starts a parser with fixed read limits and a reusable allocator.
     @param options Limits for each document parsed by this instance.
     @param allocator Allocator for the document and temporary storage.
    */
    explicit basic_stream_parser(read_options options = read_options(),
                                 Allocator const& allocator = {})
        : parser_(handler(detail::dom_builder<Allocator>(allocator)), options) {}

    /** Consumes at most one root, leaving the next root to the caller.
     @param input Bytes valid during this call.
     @return The consumed prefix length and completion state, or the first diagnostic.
    */
    [[nodiscard]] result<parse_progress> write_some(bytes_view input) {
        if (failure_) {
            return *failure_;
        }
        auto progress = parser_.write_some(input);
        if (!progress) {
            return fail(progress.error());
        }
        offset_ += progress->consumed;
        done_ = progress->status == parse_status::item_complete;
        return *progress;
    }

    /** Consumes a complete transport fragment of a single document.
     @param input A fragment that must contain no bytes beyond the root.
     @return The number of accepted bytes or a diagnostic, including trailing_data.
    */
    [[nodiscard]] result<std::size_t> write(bytes_view input) {
        if (done_) {
            if (!input.empty()) {
                return trailing();
            }
            return 0U;
        }
        auto progress = write_some(input);
        if (!progress) {
            return progress.error();
        }
        if (progress->consumed != input.size()) {
            return trailing();
        }
        return progress->consumed;
    }

    /** Reports whether a complete document is ready for release.
     @return True after the single root has completed and before release.
    */
    [[nodiscard]] bool done() const noexcept { return done_; }

    /** Signals that no more bytes are available for the current document.
     @return Success for a completed document, or the first error including unexpected_eof.
    */
    [[nodiscard]] result<void> finish() {
        if (failure_) {
            return *failure_;
        }
        const auto finished = parser_.finish();
        if (!finished) {
            return fail(finished.error());
        }
        if (!done_) {
            return fail(detail::failure<default_traits>(errc::invalid_state));
        }
        return {};
    }

    /** Transfers the completed document without exposing partially built state.
     @return The owning document, a prior failure, or invalid_state when no result is ready.
     @note Calling too early does not discard partial input. Use finish to diagnose EOF.
    */
    [[nodiscard]] result<basic_value<Allocator>> try_release() {
        if (failure_) {
            return *failure_;
        }
        if (!done_) {
            return detail::failure<default_traits>(errc::invalid_state);
        }
        done_ = false;
        auto& builder = parser_.handler().consumer();
        return builder.release();
    }

#ifndef WEBCPP_CBOR_NO_EXCEPTIONS
    /** Transfers the completed document using the throwing interface.
     @return The document, independent of both the input and this parser.
     @par Exceptions
     Throws boost::system::system_error if the document failed or is not ready.
    */
    [[nodiscard]] basic_value<Allocator> release() { return try_release().value(); }
#endif

    /** Discards the previous state, retaining the options and allocation domain. */
    void reset() {
        auto& builder = parser_.handler().consumer();
        builder.reset();
        parser_.reset();
        failure_.reset();
        offset_ = 0;
        done_ = false;
    }
};

/** Incremental owning parser with the default document allocator. */
using stream_parser = basic_stream_parser<>;

}  // namespace webcpp::cbor

#endif  // WEBCPP_CBOR_STREAM_PARSER_HPP
