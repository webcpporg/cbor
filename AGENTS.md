# Working on cbor

Read the superproject's [AGENTS.md](../../AGENTS.md) and [CODING-GUIDELINES.md](../../CODING-GUIDELINES.md). This is an own, header-only C++20 implementation, not a port or a backend wrapper.

- Keep all view types and factories in webcpp::cbor::views and adapters in webcpp::cbor::adapters.
- Keep core headers free of codecs and DOM dependencies.
- Never introduce recursion, hidden allocation or borrowed diagnostic metadata into bounded core paths.
- Test lazy error timing separately from complete validation and strict materialization.
- Preserve exact raw float bits and physical source offsets.
- Follow the [approved specification](https://github.com/webcpporg/proposals/blob/7f701beca8c23198b1fe3f87bad403a61cd74071/libraries/cbor/openspec/changes/genesis/reference/spec.md); do not silently narrow its acceptance scope.
