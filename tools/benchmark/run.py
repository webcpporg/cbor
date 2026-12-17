# Copyright (c) 2026 WebCpp.org
#
# Distributed under the Boost Software License, Version 1.0. (See
# accompanying file LICENSE_1_0.txt or copy at
# https://www.boost.org/LICENSE_1_0.txt)

"""Measure native CBOR work in separate timing and allocation binaries, or replay a run."""

import argparse
from datetime import datetime, timezone
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import re
import shutil
from statistics import median
import subprocess
import tempfile
from typing import Any


HERE = Path(__file__).resolve().parent
CBOR = HERE.parents[1]
PINS = {
    "jsoncons": "1773acfe7c5f1ae26a500d8a026ec894fa69d754",
    "nlohmann": "46e8cf9927399d9c6d3c17b2cc8eccf490fe29c4",
}
NAMES = {
    "webcpp": "WebCPP value",
    "adapter": "WebCPP to Boost.JSON",
    "jsoncons": "jsoncons",
    "nlohmann": "nlohmann/json",
}
FLAGS = ["-std=c++20", "-O3", "-DNDEBUG", "-Wall", "-Wextra", "-Wpedantic", "-Werror"]
ENV = {k: v for k, v in os.environ.items() if k not in (
    "CPATH", "CPLUS_INCLUDE_PATH", "C_INCLUDE_PATH")}


def run(*argv: str) -> str:
    return subprocess.check_output(argv, env=ENV, text=True).strip()


def source_digest(directory: Path) -> str:
    digest = hashlib.sha256()
    for path in sorted((directory / "include").rglob("*.hpp")):
        digest.update(path.relative_to(directory).as_posix().encode())
        digest.update(path.read_bytes())
    return digest.hexdigest()


def require_revision(path: Path, name: str) -> None:
    head = run("git", "-C", str(path), "rev-parse", "HEAD")
    dirty = run("git", "-C", str(path), "status", "--porcelain", "--", "include")
    if head != PINS[name] or dirty:
        raise SystemExit(f"Use unmodified {name} headers at {PINS[name]}")


def fixtures() -> dict[str, bytes]:
    """Construct fixed common-domain inputs independently of every implementation."""
    jade = (bytes.fromhex("a362696463333635666d6574686f64706765745f626c696e64696e675f6b6579"
                          "66706172616d73a166736372697074560014") + bytes(19) + b"\xff")
    integers = bytes.fromhex("990400") + b"".join(unsigned(i) for i in range(1024))
    records = bytes.fromhex("9880") + b"".join(
        b"\xa3\x62id" + unsigned(i) + b"\x64name\x65caf\xc3\xa9\x65valid"
        + (b"\xf5" if i % 2 else b"\xf4") for i in range(128)
    )
    return {
        "jade": jade,
        "integers": integers,
        "records": records,
        "nested": b"\x81" * 24 + b"\x00",
        "binary": bytes.fromhex("5a00010000") + bytes(range(256)) * 256,
    }


def unsigned(i: int) -> bytes:
    if i < 24:
        return bytes([i])
    if i <= 255:
        return bytes([24, i])
    return b"\x19" + i.to_bytes(2, "big")


def fingerprints(inputs: dict[str, bytes]) -> dict[str, str]:
    return {name: hashlib.sha256(value).hexdigest() for name, value in inputs.items()}


def compile_and_run(args: argparse.Namespace, directory: Path, files: list[str],
                    memory: bool) -> str:
    exe = directory / ("allocations" if memory else "timings")
    includes = [f"-I{lib / 'include'}" for lib in (
        directory, CBOR.parent / "config", CBOR.parent / "codecs", CBOR.parent / "secure")]
    for path in (args.boost, args.jsoncons / "include", args.nlohmann / "include"):
        includes.extend(["-isystem", str(path)])
    sources = [HERE / "measure.cpp", HERE / "observe.cpp", CBOR.parents[1] / "tools/boost_json.cpp"]
    if memory:
        includes.append("-DWEBCPP_CBOR_BENCHMARK_MEMORY")
        sources.append(HERE / "memory.cpp")
    run(args.cxx, *FLAGS, *includes, *map(str, sources), "-o", str(exe))
    return run(str(exe), *files)


def check_row(condition: bool, message: str) -> None:
    if not condition:
        raise SystemExit(message)


def collect(args: argparse.Namespace) -> dict[str, Any]:
    for name in PINS:
        require_revision(getattr(args, name), name)
    version = (args.boost / "boost/version.hpp").read_text()
    match = re.search(r'#define BOOST_LIB_VERSION "([0-9_]+)"', version)
    if not match:
        raise SystemExit("Missing BOOST_LIB_VERSION")
    cases = fixtures()
    with tempfile.TemporaryDirectory(prefix="cbor-bench-") as temporary:
        folder = Path(temporary)
        # Both compilations must see the very same headers, including during development.
        shutil.copytree(CBOR / "include", folder / "include")
        digest = source_digest(folder)
        check_row(source_digest(CBOR) == digest, "CBOR headers changed during snapshot")
        files = []
        for name, payload in cases.items():
            path = folder / name
            path.write_bytes(payload)
            files.extend((name, str(path)))
        timing = compile_and_run(args, folder, files, False)
        memory = compile_and_run(args, folder, files, True)
    types, timing = timing.split("\n", 1)
    types_check, memory = memory.split("\n", 1)
    check_row(types == types_check, "Object layouts differ between builds")
    sizes = dict(zip(NAMES, map(int, types.split(",")[1:])))
    lines = memory.splitlines()
    check_row(lines[0] == "control,allocations,peak,2,80", "Allocator self-test failed")
    rows = []
    check_row(len(lines) == 1 + len(timing.splitlines()), "Inconsistent result counts")
    for t, m in zip(timing.splitlines(), lines[1:]):
        case, impl, op, loops, *ns = t.split(",")
        sample = [float(x) for x in ns]
        check_row(len(sample) == 11 and all(math.isfinite(x) and x > 0 for x in sample),
                  f"Invalid samples in {t}")
        key = m.split(",")
        check_row(key[:3] == [case, impl, op], f"Mismatched rows {m} and {t}")
        rows.append(dict(case=case, implementation=impl, operation=op, iterations=int(loops),
                         ns=sample, allocations=int(key[3]), peak=int(key[4])))
    cpu = (run("sysctl", "-n", "machdep.cpu.brand_string") if platform.system() == "Darwin"
           else platform.processor() or platform.machine())
    os_name = ("macOS " + platform.mac_ver()[0] if platform.system() == "Darwin"
               else platform.system() + " " + platform.release())
    return dict(date=datetime.now(timezone.utc).date().isoformat(), system=os_name,
                arch=platform.machine(), cpu=cpu, sizes=sizes,
                compiler=run(args.cxx, "--version").splitlines()[0],
                flags=FLAGS, boost=match.group(1).replace("_", "."), revisions=PINS,
                webcpp=run("git", "-C", str(CBOR.parents[1]), "rev-parse", "HEAD"),
                cbor_headers_sha256=digest, fixtures_sha256=fingerprints(cases), rows=rows)


def render(data: dict[str, Any]) -> str:
    cases = fixtures()
    check_row(data["fixtures_sha256"] == fingerprints(cases), "Fixture definitions changed")
    check_row(data["revisions"] == PINS, "Comparison revisions changed")
    rows = {(r["case"], r["implementation"], r["operation"]): r for r in data["rows"]}
    latency = []
    heap = []
    core = []
    for name, payload in cases.items():
        for impl, title in NAMES.items():
            if impl == "adapter" and name in ("jade", "binary"):
                continue
            parse = rows[(name, impl, "parse")]
            encode = rows[(name, impl, "encode")]
            p = median(parse["ns"])
            e = median(encode["ns"])
            scale = len(payload) * 1e9 / 1048576
            label = f"| {name} | {title}"
            latency.append(f"{label} | {p/1000:.3f} | {e/1000:.3f}"
                           f" | {scale/p:.1f} | {scale/e:.1f}")
            heap.append(f"{label} | {parse['allocations']} | {parse['peak']}"
                        f" | {encode['allocations']} | {encode['peak']}")
        costs = []
        for op in ("validate", "events", "events64", "cursor"):
            row = rows[(name, "core", op)]
            costs.append(f"{median(row['ns'])/1000:.3f}")
        core.append(f"| {name} | {len(payload)} | " + " | ".join(costs))
    plain = median(rows[("records", "core", "skip_utf8")]["ns"]) / 1000
    ordered = median(rows[("records", "core", "deterministic")]["ns"]) / 1000
    peak = max(r["peak"] for r in data["rows"] if r["implementation"] == "core")
    stream = rows[("records", "webcpp", "fragmented")]
    sorted_output = rows[("records", "webcpp", "deterministic")]
    records = [rows[("records", name, "parse")] for name in ("webcpp", "jsoncons", "nlohmann")]
    local, jsoncons, nlohmann = [median(row["ns"]) for row in records]
    events = median(rows[("records", "core", "events")]["ns"])
    conversions = []
    for dataset, name, title in (
            ("integers", "to_vector", "Document to vector"),
            ("integers", "from_vector", "Vector to document"),
            ("binary", "borrow", "Borrow contiguous payload"),
            ("binary", "stream", "Write 64-byte slices")):
        row = rows[(dataset, "webcpp", name)]
        conversions.append(f"| {dataset} | {title} | {median(row['ns'])/1e3:.3f}"
                           f" | {row['allocations']} | {row['peak']}")
    sizes = data["sizes"]
    lookup = []
    for name, title in NAMES.items():
        hit = rows[("records", name, "lookup")]
        lookup.append(f"| {title} | {median(hit['ns']):.2f} | {hit['allocations']} | {hit['peak']}")
    return f"""// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

// Generated by tools/benchmark/run.py. Regenerate from the raw samples.
[#cbor-benchmark-timing]
=== Native time and throughput

Measured on {data['date']} UTC with {data['cpu']} ({data['arch']}), {data['system']},
{data['compiler']} and Boost {data['boost']}.
The compiler driver used `{' '.join(data['flags'])}` for both compilation and linking.
The WebCPP superproject revision was `{data['webcpp'][:12]}`.
The CBOR include tree has SHA-256 `{data['cbor_headers_sha256']}`.

[cols="1,2,>1,>1,>1,>1",options="header"]
|===
| Input | Document | Parse µs | Encode µs | Parse MiB/s | Encode MiB/s
{os.linesep.join(latency)}
|===

In a separate WebCPP measurement using the same `records` input,
building a document from 64-byte slices took {median(stream['ns'])/1000:.3f} µs.
Core deterministic serialization took {median(sorted_output['ns'])/1000:.3f} µs.
The input already has ordered keys, so both encodings produced the same bytes.

[#cbor-benchmark-memory]
=== Native heap requests

Calls count allocations and peaks are in bytes.

[cols="1,2,>1,>1,>1,>1",options="header"]
|===
| Input | Document | Parse calls | Parse peak B | Encode calls | Encode peak B
{os.linesep.join(heap)}
|===

On `records`, parsing into WebCPP value took {local/jsoncons:.2f} times the
jsoncons time and {local/nlohmann:.2f} times the nlohmann/json time. Peak requested
space for WebCPP was {records[0]["peak"]/records[1]["peak"]:.2f} times the jsoncons
peak and {records[0]["peak"]/records[2]["peak"]:.2f} times the nlohmann/json peak.
If all you need is the event count, the WebCPP SAX callback processed this
input in {events/1e3:.3f} µs without retaining the 128 maps.

The root object itself occupies {sizes['webcpp']} bytes for WebCPP,
{sizes['adapter']} for Boost.JSON, {sizes['jsoncons']} for jsoncons and
{sizes['nlohmann']} for nlohmann/json in this build. The separate fragmented parse
peaked at {stream['peak']} requested bytes and deterministic serialization
at {sorted_output['peak']} requested bytes.

[#cbor-benchmark-lookup]
=== A lookup after parsing

Each iteration reads the last record, looks up its third member by name and
extracts a boolean. Construction and destruction of the tree happen outside
the sample. These short measurements include the opaque calls around lookup.

[cols="2,>1,>1,>1",options="header"]
|===
| Document | Lookup ns | Calls | Peak B
{os.linesep.join(lookup)}
|===

[#cbor-benchmark-wire]
=== Reading without a document

[cols="1,>1,>1,>1,>1,>1",options="header"]
|===
| Input | Bytes | Validate µs | Events µs | Events in 64-byte slices µs | Cursor µs
{os.linesep.join(core)}
|===

The largest measured peak across these WebCPP wire operations was {peak} requested
heap bytes. On `records`, validation with UTF-8 checking disabled took {plain:.3f} µs
and validation with UTF-8 and RFC 8949 core deterministic checks took {ordered:.3f} µs.

[#cbor-benchmark-conversions]
=== Converting values and working with buffers

The first two WebCPP operations convert an existing value to a fresh
`std::vector<std::uint64_t>` and vice versa with `try_value_to` and `try_value_from`.
These operations do not read or write wire bytes. The third borrows a span from
the original CBOR input using `views::read` and `contiguous`. The runner checks
that the span starts immediately after the five-byte header. The last operation
feeds the borrowed payload to `bytes_encoder` in slices and writes the whole CBOR
item into a preallocated buffer. The buffer counts toward application memory
even though it is allocated outside the measurement.

[cols="1,2,>1,>1,>1",options="header"]
|===
| Input | Operation | Time µs | Calls | Peak B
{os.linesep.join(conversions)}
|===
"""


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--boost", type=Path, help="Directory containing boost/version.hpp")
    parser.add_argument("--jsoncons", type=Path, help="Pinned jsoncons checkout")
    parser.add_argument("--nlohmann", type=Path, help="Pinned nlohmann/json checkout")
    parser.add_argument("--cxx", default=os.environ.get("CXX", "clang++"))
    parser.add_argument("--save", type=Path, help="Write raw JSON samples")
    parser.add_argument("--replay", type=Path, help="Render a saved run without recompiling")
    parser.add_argument("--adoc", type=Path, help="Write AsciiDoc instead of printing")
    args = parser.parse_args()
    if args.replay:
        data = json.loads(args.replay.read_text())
    else:
        if not args.jsoncons or not args.nlohmann or not args.boost:
            parser.error("--boost, --jsoncons and --nlohmann are required for measurements")
        data = collect(args)
    report = render(data)
    if args.save:
        args.save.write_text(json.dumps(data, indent=2) + "\n")
    if args.adoc:
        args.adoc.write_text(report)
    else:
        print(report, end="")


if __name__ == "__main__":
    main()
