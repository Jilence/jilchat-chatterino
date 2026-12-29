#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
#
# SPDX-License-Identifier: MIT

"""Fails if a packaged ELF file has load segments that overlap in memory."""

import struct
import sys
from pathlib import Path

PT_LOAD = 1


def load_segments(data):
    offset = struct.unpack_from("<Q", data, 0x20)[0]
    size, count = struct.unpack_from("<HH", data, 0x36)
    segments = []
    for i in range(count):
        kind, _, _, address, _, _, length, _ = struct.unpack_from(
            "<IIQQQQQQ", data, offset + i * size
        )
        if kind == PT_LOAD:
            segments.append((address, address + length))
    return sorted(segments)


def main():
    checked = 0
    broken = []
    for path in sorted(Path(sys.argv[1]).rglob("*")):
        if path.is_symlink() or not path.is_file():
            continue
        data = path.read_bytes()
        if data[:5] != b"\x7fELF\x02":
            continue
        checked += 1
        segments = load_segments(data)
        if any(a[1] > b[0] for a, b in zip(segments, segments[1:])):
            broken.append(path)
    for path in broken:
        print(f"ERROR: overlapping load segments in {path}")
    print(f"Checked {checked} ELF files, {len(broken)} broken")
    return 1 if broken or not checked else 0


sys.exit(main())
