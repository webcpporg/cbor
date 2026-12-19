# webcpp::cbor

Native header-only C++20 CBOR with editable values, incremental events and borrowed views.
The library owns its wire implementation and uses no external CBOR backend.
Core operations use bounded state and explicit caller storage. Optional adapters
map values directly to Boost.JSON and webcpp::document through webcpp::codecs.

## Build

Place this tree at `libs/cbor` in the webcpp superproject. Install Boost 1.92 or
newer and configure B2 toolsets as the superproject's AGENTS.md describes.
The core target depends only on Boost headers and webcpp::config.

Use the dependency commits recorded by the superproject, including codecs'
operation-entry contract for per-conversion diagnostics. Initialize its submodules
before building; no separate CBOR backend is required.

```bash
b2 -a toolset=clang exception-handling=on,off libs/cbor/test libs/cbor/example
b2 -a toolset=emscripten exception-handling=on,off libs/cbor/test libs/cbor/example
b2 -a toolset=clang-wasip2,clang-wasip3 testing.launcher=wasmtime exception-handling=on,off libs/cbor/test libs/cbor/example
b2 libs/cbor/doc
python3 libs/cbor/tools/import_corpus.py --check
```

Include `<webcpp/cbor.hpp>` for the core, or individual responsibility headers.
Include `<webcpp/cbor/dom.hpp>` for `try_parse`, `value`, `stream_parser`,
`try_serialize` and application conversions. This optional tree uses Boost.Variant2
and Boost.Container. It preserves byte strings, tags and arbitrary map keys.
Include `<webcpp/cbor/codecs.hpp>`, `<webcpp/cbor/adapters/boost_json.hpp>` or
`<webcpp/cbor/adapters/document.hpp>` explicitly for optional integration.
The `/webcpp/cbor//wire` target and `<webcpp/cbor/adapters/wire.hpp>` map described
records, sequences and maps through webcpp::wire; with the codecs target as well,
`<webcpp/cbor/adapters/wire/codecs.hpp>` converts them through webcpp::codecs.

## Documentation and examples

The guide source is [doc/cbor.adoc](doc/cbor.adoc); B2 renders it with the generated
API reference at `doc/html/index.html`. After successful superproject integration,
the development page is published at https://webcpporg.github.io/libs/cbor/.
Tagged releases publish the corresponding page at https://webcpp.org/libs/cbor/.

- [build_message.cpp](example/build_message.cpp) builds a tagged telemetry frame.
- [credential.cpp](example/credential.cpp) reads COSE key labels from a WebAuthn example.
- [edit.cpp](example/edit.cpp) edits a Jade request and retains the original.
- [stream.cpp](example/stream.cpp) reconstructs a fragmented message and appends a sample.
- [inspect.cpp](example/inspect.cpp) handles a deferred error while iterating.
- [events.cpp](example/events.cpp) processes a root across transport buffers.
- [codecs.cpp](example/codecs.cpp) converts a Boost.JSON value directly.
- [wire.cpp](example/wire.cpp) maps a described manifest through Wire and Codecs.

See [Boost.JSON interoperability](doc/boost-json.adoc) for the direct JSON
adapter and the differences from the editable tree. The [native comparison](doc/benchmarks.adoc)
reports time and allocation measurements. The [browser comparison](doc/browser.adoc)
explains how to run `b2 toolset=emscripten libs/cbor/test/browser//browser`
in Chrome and Firefox with cborg and cbor-x.

The [corpus manifest](research/corpus-manifest.json) records every fixture,
license, source commit, expected result and deliberate policy difference.
The [accepted proposal](https://github.com/webcpporg/proposals/tree/7f701beca8c23198b1fe3f87bad403a61cd74071/libraries/cbor/openspec/changes/genesis/reference)
records the design, source provenance and reference verification.

Distributed under the Boost Software License, Version 1.0. See LICENSE_1_0.txt.
External test data keeps its original notices under `test/external/`.
## Fuzz verification

Five bounded LibFuzzer targets cover readers, semantic and embedded validation,
encoder states, both DOM bridges and the Wire mapping. The runner retains logs and
crash inputs:

```bash
python3 libs/cbor/tools/fuzz.py --webcpp . --dependencies . --boost <boost-include> --compiler <clang-with-libfuzzer> --output <fuzz-results>
```

The default is 50000 executions per target with a fixed reproducible seed.
