# Copyright (c) 2026 WebCpp.org
#
# Distributed under the Boost Software License, Version 1.0. (See
# accompanying file LICENSE_1_0.txt or copy at
# https://www.boost.org/LICENSE_1_0.txt)

"""Boost inputs for the standalone verifier and fuzzers."""

import os
from pathlib import Path
import re


def version(root: Path) -> int:
    """Read the version from a header installation or a source tree."""
    header = root / "boost/version.hpp"
    if header.is_file():
        match = re.search(r"^#define\s+BOOST_VERSION\s+(\d+)", header.read_text(), re.MULTILINE)
        if match:
            return int(match[1])
    return 0


def supported_headers(root: Path) -> bool:
    """A source-only tree can contain version.hpp without the rest of Boost."""
    return (root / "boost/system/result.hpp").is_file() and version(root) >= 109300


def json_sources(webcpp: Path, boost: Path) -> list[str]:
    """Boost.JSON 1.93 uses Boost.Charconv to serialize floating-point values."""
    default = boost if (boost / "libs/charconv/src").is_dir() else webcpp / ".local/boost-source"
    source = Path(os.environ.get("BOOST_SOURCE", default))
    charconv = source / "libs/charconv/src"
    if not (charconv / "to_chars.cpp").is_file() or version(source) != version(boost):
        raise ValueError("Set BOOST_SOURCE to the Boost source tree matching --boost")
    return [
        str(webcpp / "tools/boost_json.cpp"),
        "-DBOOST_CHARCONV_SOURCE=1", "-DBOOST_CHARCONV_NO_LIB=1",
        *map(str, sorted(charconv.glob("*.cpp"))),
    ]
