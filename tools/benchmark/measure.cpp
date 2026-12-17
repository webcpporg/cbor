// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <jsoncons_ext/cbor/cbor.hpp>
#include <nlohmann/json.hpp>
#include <webcpp/cbor.hpp>
#include <webcpp/cbor/adapters/boost_json.hpp>
#include <webcpp/cbor/dom.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <new>
#include <string_view>
#include <utility>
#include <vector>

void observe_result(void const* result) noexcept;
#ifdef WEBCPP_CBOR_BENCHMARK_MEMORY
void begin_counting() noexcept;
void report_allocations() noexcept;
#endif

namespace {
namespace cb = webcpp::cbor;
using bytes = std::vector<std::uint8_t>;
using steady = std::chrono::steady_clock;

void check(bool success) {
    if (!success) {
        std::fputs("CBOR benchmark correctness check failed\n", stderr);
        std::abort();
    }
}

template <class Operation>
void measure(char const* input, char const* library, char const* name, Operation operation) {
    std::printf("%s,%s,%s,", input, library, name);
    for (unsigned i = 0; i != 16; ++i)
        operation();
#ifdef WEBCPP_CBOR_BENCHMARK_MEMORY
    begin_counting();
    operation();
    report_allocations();
#else
    auto batch = [&](std::size_t iterations) {
        const auto start = steady::now();
        for (std::size_t i = 0; i != iterations; ++i)
            operation();
        return std::chrono::duration<double, std::nano>(steady::now() - start).count();
    };
    std::size_t iterations = 1;
    while (batch(iterations) < 4'000'000.0)
        iterations *= 2;
    std::printf("%zu", iterations);
    for (unsigned sample = 0; sample != 11; ++sample) {
        const auto ns = batch(iterations);
        std::printf(",%.3f", ns / static_cast<double>(iterations));
    }
    std::putchar('\n');
#endif
}

template <class Result>
auto take(Result&& result) {
    check(result.has_value());
    return *std::move(result);
}

struct webcpp_dom {
    static constexpr auto name = "webcpp";

    static auto decode(bytes const& input) { return take(cb::try_parse(input)); }

    static bytes encode(cb::value const& value) { return take(cb::try_serialize(value)); }

    static bool lookup(cb::value const& value) {
        auto const& field = value.at(127).at("valid");
        return field.as_bool();
    }
};

struct boost_adapter {
    static constexpr auto name = "adapter";

    static auto decode(bytes const& input) {
        return take(webcpp::codecs::decode<boost::json::value>(cb::format{}, input));
    }

    static auto encode(boost::json::value const& value) {
        return take(webcpp::codecs::encode(cb::format{}, value));
    }

    static bool lookup(boost::json::value const& value) {
        auto const& field = value.at(127).at("valid");
        return field.as_bool();
    }
};

struct jsoncons_dom {
    static constexpr auto name = "jsoncons";

    static auto decode(bytes const& input) {
        return jsoncons::cbor::decode_cbor<jsoncons::ojson>(input);
    }

    static bytes encode(jsoncons::ojson const& value) {
        bytes result;
        jsoncons::cbor::encode_cbor(value, result);
        return result;
    }

    static bool lookup(jsoncons::ojson const& value) {
        auto const& field = value.at(127).at("valid");
        return field.as<bool>();
    }
};

struct nlohmann_dom {
    static constexpr auto name = "nlohmann";

    static auto decode(bytes const& input) { return nlohmann::ordered_json::from_cbor(input); }

    static bytes encode(nlohmann::ordered_json const& value) {
        return nlohmann::ordered_json::to_cbor(value);
    }

    static bool lookup(nlohmann::ordered_json const& value) {
        auto const& field = value.at(127).at("valid");
        return field.get<bool>();
    }
};

template <class Codec>
void compare(char const* label, bytes const& input) {
    auto const parsed = Codec::decode(input);
    check(Codec::encode(parsed) == input);
    measure(label, Codec::name, "parse", [&] {
        auto const value = Codec::decode(input);
        observe_result(&value);
    });
    measure(label, Codec::name, "encode", [&] {
        auto const output = Codec::encode(parsed);
        observe_result(&output);
    });
    if (std::string_view(label) == "records") {
        check(Codec::lookup(parsed));
        measure(label, Codec::name, "lookup", [&] {
            observe_result(&parsed);
            bool const found = Codec::lookup(parsed);
            observe_result(&found);
        });
    }
}

std::size_t push(cb::bytes_view input, std::size_t step) {
    std::size_t events = 0;
    auto count = [&](cb::event_view const&) -> cb::result<cb::event_action> {
        ++events;
        return cb::event_action::proceed;
    };
    cb::basic_parser parser(cb::adapters::event_handler{count});
    while (!input.empty()) {
        const auto chunk = input.first((std::min)(input.size(), step));
        const auto progress = parser.write_some(chunk);
        check(progress && progress->consumed == chunk.size());
        input = input.subspan(progress->consumed);
    }
    check(parser.finish().has_value());
    return events;
}

std::size_t pull(cb::bytes_view input) {
    cb::bytes_cursor cursor(input);
    std::size_t events = 0;
    for (;;) {
        auto const item = cursor.next();
        check(item.has_value());
        if (!*item)
            return events;
        ++events;
    }
}

void validation(bytes const& input, cb::validation_options options = {}) {
    auto const result = cb::views::validate(input, {}, options);
    check(result.has_value());
    observe_result(&result);
}

void wire(char const* label, bytes const& input) {
    check(push(input, input.size()) == pull(input));
    measure(label, "core", "validate", [&] { validation(input); });
    measure(label, "core", "events", [&] {
        auto const events = push(input, input.size());
        observe_result(&events);
    });
    measure(label, "core", "events64", [&] {
        auto const events = push(input, 64);
        observe_result(&events);
    });
    measure(label, "core", "cursor", [&] {
        auto const events = pull(input);
        observe_result(&events);
    });
    if (std::string_view(label) == "records") {
        measure(label, "core", "skip_utf8", [&] { validation(input, {.utf8 = false}); });
        measure(label, "core", "deterministic", [&] {
            constexpr auto profile = cb::encoding_profile::rfc8949_core_deterministic;
            validation(input, {.profile = profile});
        });
    }
}

cb::value fragmented(cb::bytes_view input) {
    cb::stream_parser parser;
    while (!input.empty()) {
        auto chunk = input.first((std::min)(input.size(), std::size_t{64}));
        check(take(parser.write(chunk)) == chunk.size());
        input = input.subspan(chunk.size());
    }
    check(parser.finish().has_value());
    return take(parser.try_release());
}

void record_costs(char const* label, bytes const& input) {
    auto const parsed = webcpp_dom::decode(input);
    auto encode = [&] {
        constexpr auto profile = cb::encoding_profile::rfc8949_core_deterministic;
        return take(cb::try_serialize(parsed, {.profile = profile}));
    };
    check(webcpp_dom::encode(fragmented(input)) == input);
    check(encode() == input);
    measure(label, "webcpp", "fragmented", [&] {
        auto const value = fragmented(input);
        observe_result(&value);
    });
    measure(label, "webcpp", "deterministic", [&] {
        auto const output = encode();
        observe_result(&output);
    });
}

void integer_costs(char const* label, bytes const& input) {
    using numbers = std::vector<std::uint64_t>;
    auto const parsed = webcpp_dom::decode(input);
    auto const native = take(cb::try_value_to<numbers>(parsed));
    check(webcpp_dom::encode(take(cb::try_value_from(native))) == input);
    measure(label, "webcpp", "to_vector", [&] {
        auto const sequence = take(cb::try_value_to<numbers>(parsed));
        observe_result(&sequence);
    });
    measure(label, "webcpp", "from_vector", [&] {
        auto const value = take(cb::try_value_from(native));
        observe_result(&value);
    });
}

void binary_costs(char const* label, bytes const& input) {
    auto borrow = [&] {
        auto const document = take(cb::views::read(input));
        auto const data = take(document.root().as_bytes());
        return take(data.contiguous());
    };
    auto const payload = borrow();
    check(payload.size() == 65536 && payload.data() == input.data() + 5);
    bytes output(input.size());
    auto stream = [&] {
        cb::bytes_encoder encoder{cb::span_sink(output)};
        check(encoder.begin_bytes(payload.size()).has_value());
        for (std::size_t offset = 0; offset < payload.size(); offset += 64)
            check(encoder.bytes_part(payload.subspan(offset, 64)).has_value());
        check(encoder.end_bytes().has_value());
        check(encoder.finish().has_value());
    };
    stream();
    check(output == input);
    measure(label, "webcpp", "borrow", [&] {
        auto const view = borrow();
        observe_result(&view);
    });
    measure(label, "webcpp", "stream", [&] {
        stream();
        observe_result(&output);
    });
}
}  // namespace

int main(int argc, char** argv) {
    check(argc > 1 && argc % 2 == 1);
    std::printf("sizes,%zu,%zu,%zu,%zu\n", sizeof(cb::value), sizeof(boost::json::value),
                sizeof(jsoncons::ojson), sizeof(nlohmann::ordered_json));
#ifdef WEBCPP_CBOR_BENCHMARK_MEMORY
    std::fputs("control,allocations,peak,", stdout);
    begin_counting();
    auto* first = ::operator new(16);
    auto* second = ::operator new(64, std::align_val_t{64});
    observe_result(first);
    observe_result(second);
    ::operator delete(first);
    ::operator delete(second, std::align_val_t{64});
    report_allocations();
#endif
    for (int i = 1; i < argc; i += 2) {
        auto* label = argv[i];
        std::ifstream stream(argv[i + 1], std::ios::binary);
        bytes const input{std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>()};
        check(!input.empty() && !stream.bad());
        compare<webcpp_dom>(label, input);
        compare<jsoncons_dom>(label, input);
        compare<nlohmann_dom>(label, input);
        if (std::string_view(label) != "jade" && std::string_view(label) != "binary") {
            compare<boost_adapter>(label, input);
        }
        wire(label, input);
        if (std::string_view(label) == "records")
            record_costs(label, input);
        if (std::string_view(label) == "integers")
            integer_costs(label, input);
        if (std::string_view(label) == "binary")
            binary_costs(label, input);
    }
}
