// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#ifndef WEBCPP_CBOR_ADAPTERS_WIRE_HPP
#define WEBCPP_CBOR_ADAPTERS_WIRE_HPP

// The shared Wire mapping of CBOR (target /webcpp/cbor//wire): the binding and
// push writer, the projection of lazy views, the generic event mapping for push
// parsing and pull cursors, the event writer for wire::forward and the pull
// serializer. The Codecs integration is webcpp/cbor/adapters/wire/codecs.hpp,
// which also needs the /webcpp/cbor//codecs target.

#include <webcpp/cbor/config.hpp>

#include <webcpp/cbor/adapters/wire/binding.hpp>
#include <webcpp/cbor/adapters/wire/cursor.hpp>
#include <webcpp/cbor/adapters/wire/event_writer.hpp>
#include <webcpp/cbor/adapters/wire/events.hpp>
#include <webcpp/cbor/adapters/wire/handler.hpp>
#include <webcpp/cbor/adapters/wire/project.hpp>
#include <webcpp/cbor/adapters/wire/serializer.hpp>

#endif  // WEBCPP_CBOR_ADAPTERS_WIRE_HPP
