# Copyright (c) 2026 WebCpp.org
#
# Distributed under the Boost Software License, Version 1.0. (See
# accompanying file LICENSE_1_0.txt or copy at
# https://www.boost.org/LICENSE_1_0.txt)

"""Compile and execute named reference tests against real dependency headers."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--webcpp", type=Path, required=True)
    parser.add_argument("--boost", type=Path)
    parser.add_argument("--dependencies", type=Path)
    parser.add_argument("--compiler", default=os.environ.get("CXX", "clang++"))
    parser.add_argument("--no-exceptions", action="store_true")
    parser.add_argument("--sanitize", action="store_true")
    parser.add_argument("tests", nargs="+")
    args = parser.parse_args()
    source = Path(__file__).resolve().parents[1]
    compiler = shutil.which(args.compiler)
    if compiler is None:
        parser.error("C++ compiler is unavailable")
    boost = args.boost
    if boost is None:
        candidates = [
            args.webcpp / ".local/boost-source",
            Path("/opt/homebrew/opt/boost/include"),
            Path("/usr/include"),
        ]
        boost = next((p for p in candidates if (p / "boost/system/result.hpp").is_file()), None)
    if boost is None:
        parser.error("Boost headers are unavailable; pass --boost")
    tests = sorted((source / "test").glob("*_test.cpp")) if "all" in args.tests else [
        source / "test" / f"{name}_test.cpp" for name in args.tests
    ]
    if args.no_exceptions and "all" in args.tests:
        # Boost.Interprocess requires exceptions. Match the native-only B2 target.
        tests = [test for test in tests if test.stem != "interprocess_test"]
    if not tests:
        parser.error("No tests selected")
    flags = [
        "-std=c++20", "-Wall", "-Wextra", "-Wpedantic", "-Werror",
        "-I" + str(source / "include"),
        "-I" + str(args.webcpp / "libs/config/include"),
        "-isystem", str(boost),
    ]
    if args.dependencies:
        for library in ["codecs","secure","document","decimal"]:
            include = args.dependencies / "libs" / library / "include"
            if include.is_dir():
                flags += ["-I" + str(include)]
    if args.no_exceptions:
        flags += ["-fno-exceptions", "-DWEBCPP_NO_EXCEPTIONS"]
    if args.sanitize:
        flags += [
            "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-fno-omit-frame-pointer",
        ]
    with tempfile.TemporaryDirectory(prefix="webcpp-cbor-") as temporary:
        for test in tests:
            if not test.is_file():
                parser.error(f"Test does not exist: {test.name}")
            executable = Path(temporary) / test.stem
            command = [compiler, *flags, str(test)]
            if test.stem == "allocation_test":
                command.append(str(source / "test/allocation_support/hooks.cpp"))
            if test.stem in {"boost_json_test", "document_test", "corpus_test"}:
                command.append(str(args.webcpp / "tools/boost_json.cpp"))
            if test.stem in {"document_test", "corpus_test"}:
                charconv_root = args.webcpp / ".local/boost-source/libs/charconv/src"
                charconv = sorted(charconv_root.glob("*.cpp"))
                if not charconv:
                    parser.error(
                        "Document tests require Boost.Charconv sources in .local/boost-source"
                    )
                command += [
                    "-DBOOST_CHARCONV_SOURCE=1", "-DBOOST_CHARCONV_NO_LIB=1", *map(str, charconv)
                ]
            if args.no_exceptions:
                command.append(str(args.webcpp / "tools/throw_exception.cpp"))
            command += ["-o", str(executable)]
            print(f"Compiling {test.name}", flush=True)
            built = subprocess.run(command, check=False)
            if built.returncode:
                return built.returncode
            completed = subprocess.run([str(executable)], check=False)
            if completed.returncode:
                return completed.returncode
    print(f"PASS: {len(tests)} test executable(s)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
