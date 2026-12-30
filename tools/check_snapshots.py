#!/usr/bin/env python3
"""Check the interface snapshots before they are published.

A missing image, a PNG that is really a few bytes, or a picture of nothing all look
the same in a job that only checks exit codes. This looks at the bytes: the file is
a PNG, it is the size of the window it claims to be, and it has enough variation to
be a drawing rather than one flat colour.
"""
import pathlib
import struct
import sys

EXPECTED = ("ui-phone.png", "ui-phone-full.png", "ui-desktop.png")


def check(directory: str) -> int:
    bad = []
    for name in EXPECTED:
        path = pathlib.Path(directory) / name
        if not path.exists():
            bad.append(f"{name}: missing")
            continue
        data = path.read_bytes()
        if not data.startswith(b"\x89PNG"):
            bad.append(f"{name}: not a PNG")
            continue
        width, height = struct.unpack(">II", data[16:24])
        if width < 400 or height < 800:
            bad.append(f"{name}: {width}x{height} is too small to be the window")
        sample = data[1000:60000]
        if len(set(sample)) < 8:
            bad.append(f"{name}: looks blank")
        print(f"{name}: {width}x{height}, {len(data)} bytes")
    for line in bad:
        print(f"::error::{line}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(check(sys.argv[1] if len(sys.argv) > 1 else "shots"))
