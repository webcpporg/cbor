// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <algorithm>
#include <array>
#include <bit>
#include <boost/container/string.hpp>
#include <boost/container/vector.hpp>
#include <boost/core/lightweight_test.hpp>
#include <boost/system/error_code.hpp>
#include <boost/system/result.hpp>
#include <boost/system/system_error.hpp>
#include <boost/throw_exception.hpp>
#include <boost/variant2/variant.hpp>
#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>
#include <webcpp/cbor/config.hpp>
#include <webcpp/config.hpp>

// Scenario: Windows-style min and max macros are present before the public core.
// Given standard and Boost dependencies loaded as a Windows application may load them.
// The Windows compatibility fixture requires this exact macro name.
// NOLINTNEXTLINE(readability-identifier-naming)
#define min(a, b) WEBCPP_CBOR_UNGUARDED_MIN
// The Windows compatibility fixture requires this exact macro name.
// NOLINTNEXTLINE(readability-identifier-naming)
#define max(a, b) WEBCPP_CBOR_UNGUARDED_MAX
// When the core public headers are included.
#include <webcpp/cbor.hpp>
#include <webcpp/cbor/dom.hpp>
#undef min
#undef max

int main() {
    // Then valid default limits and parsing remain available without macro substitution.
    const std::array<std::uint8_t, 1> input{0};
    BOOST_TEST(webcpp::cbor::views::read(input).has_value());
    BOOST_TEST(webcpp::cbor::try_parse(input).has_value());
    return boost::report_errors();
}
