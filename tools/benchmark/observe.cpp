// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

// Compiled as a separate translation unit without LTO. Passing the address of the
// complete result makes all of its state observable outside the timed translation unit.
void observe_result(void const* /*result*/) noexcept {}
