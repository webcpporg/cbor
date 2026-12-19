#!/usr/bin/env python3
# Copyright (c) 2026 WebCpp.org
#
# Distributed under the Boost Software License, Version 1.0. (See
# accompanying file LICENSE_1_0.txt or copy at
# https://www.boost.org/LICENSE_1_0.txt)

"""Build and run each bounded LibFuzzer surface, preserving logs and crash inputs."""

import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess


SURFACES = {
    "readers": "fuzz.cpp",
    "semantics": "fuzz_semantics.cpp",
    "encoder": "fuzz_encoder.cpp",
    "dom": "fuzz_dom.cpp",
    "wire": "fuzz_wire.cpp",
}


def seed_inputs(source: Path, surface: str) -> list[bytes]:
    """Combine pinned external bytes with explicit valid and failing path seeds."""
    manifest = json.loads((source / "research/corpus-manifest.json").read_text())
    seeds = [bytes.fromhex(case["hex"]) for case in manifest["fixtures"]]
    if surface == "encoder":
        seeds += [
            bytes([0, 6, 0, 32, 0]),
            bytes([0, 10, 2, 6, 0, 5, 1, 12, 0, 32, 0]),
            bytes([1, 13, 0, 15, 0, 32, 0]),
            bytes([2, 11, 0, 12, 0, 33, 0, 6, 0, 32, 0]),
            bytes([0, 18, 0, 20, 0, 21, 0, 22, 0, 32, 0]),
            bytes([0, 25, 0, 27, 0, 28, 0, 29, 0, 32, 0]),
        ]
    else:
        seeds += [
            bytes.fromhex("d8184100"),
            bytes.fromhex("d8185f4041814100ff"),
            bytes.fromhex("d8185f42d818425f414200ffff"),
            bytes.fromhex("c48221182a"),
            bytes.fromhex("c249010000000000000000"),
            bytes([0xc0, 0x78, 24]) + b"1970-01-01T00:00:00.125Z",
        ]
    return seeds


def build(args: argparse.Namespace, source: Path, surface: str, destination: Path) -> Path:
    """Compile the production headers with the native sanitizer runtime."""
    compiler = shutil.which(args.compiler)
    if compiler is None:
        raise ValueError("The selected compiler is unavailable")
    command = [
        compiler, "-std=c++20", "-O1", "-g", "-fno-omit-frame-pointer",
        "-fsanitize=fuzzer,address,undefined",
        "-fno-sanitize-recover=all",
        "-I" + str(source / "include"),
        "-I" + str(args.webcpp / "libs/config/include"),
        "-isystem", str(args.boost),
    ]
    for library in ["codecs", "secure", "document", "decimal", "wire"]:
        include = args.dependencies / "libs" / library / "include"
        if include.is_dir():
            command.append("-I" + str(include))
    command.append(str(source / "test" / SURFACES[surface]))
    if surface == "dom":
        command.append(str(args.webcpp / "tools/boost_json.cpp"))
        charconv = sorted((args.webcpp / ".local/boost-source/libs/charconv/src").glob("*.cpp"))
        if not charconv:
            raise ValueError("The document bridge requires Boost.Charconv sources")
        command += ["-DBOOST_CHARCONV_SOURCE=1", "-DBOOST_CHARCONV_NO_LIB=1"]
        command += list(map(str, charconv))
    executable = destination / "fuzz"
    command += ["-o", str(executable)]
    with (destination / "build.log").open("w") as log:
        result = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=False)
    if result.returncode:
        print((destination / "build.log").read_text(), flush=True)
        raise RuntimeError(f"{surface}: compiler failed with status {result.returncode}")
    return executable


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--webcpp", type=Path, required=True)
    parser.add_argument("--dependencies", type=Path, required=True)
    parser.add_argument("--boost", type=Path, required=True)
    parser.add_argument("--compiler", required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--runs", type=int, default=50000)
    parser.add_argument("--seed", type=int, default=1511506096)
    parser.add_argument("--surfaces", nargs="+", choices=list(SURFACES), default=list(SURFACES))
    args = parser.parse_args()
    if args.runs <= 0:
        parser.error("--runs must be positive")
    source = Path(__file__).resolve().parents[1]
    for key in ["CPATH", "CPLUS_INCLUDE_PATH", "C_INCLUDE_PATH"]:
        os.environ.pop(key, None)
    for surface in args.surfaces:
        destination = (args.output / surface).resolve()
        destination.mkdir(parents=True, exist_ok=True)
        seeds = destination / "seeds"
        seeds.mkdir(exist_ok=True)
        for index, data in enumerate(seed_inputs(source, surface)):
            (seeds / f"fixture-{index:04d}").write_bytes(data)
        print(f"Building {surface}", flush=True)
        executable = build(args, source, surface, destination)
        print(f"Running {surface}: {args.runs} executions, seed {args.seed}", flush=True)
        command = [
            str(executable), str(seeds), f"-runs={args.runs}", f"-seed={args.seed}",
            "-max_len=4096" if surface == "readers" else "-max_len=1024",
            "-artifact_prefix=" + str(destination) + os.sep,
        ]
        with (destination / "run.log").open("w") as log:
            result = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT, check=False)
        lines = (destination / "run.log").read_text().splitlines()
        if result.returncode:
            print("\n".join(lines[-50:]), flush=True)
            print(f"Failure artifacts preserved in {destination}", flush=True)
            return result.returncode
        summary = [line for line in lines if line.startswith("#" + str(args.runs))]
        print("\n".join(summary + lines[-1:]), flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
