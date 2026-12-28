#!/usr/bin/env python3
"""Verify BetterSort's expected-byte windows against D2R game image dumps.

The plugin hooks the AutoSort planner and pins two more pipeline windows.
This script parses the byte arrays out of src/better-sort.cpp (the same
source of truth the plugin loads) and checks, for each dump given on the
command line:

  1. the bytes at each pinned RVA match the plugin's expected window;
  2. the hook window and the wrapper window are unique in the image
     (the packet-sender window is only matched, not required unique).

Usage:
    python3 -I tests/check_bytes.py <dump.bin> [<dump2.bin> ...]

The repo dumps are flat images (file offset == RVA). Exits nonzero on any
mismatch, so it can gate a release.
"""

import pathlib
import re
import sys

SRC = pathlib.Path(__file__).resolve().parent.parent / "src" / "better-sort.cpp"

# name -> (RVA, require_unique)
WINDOWS = {
    "ExpectedAutoSortPlanner": (0x15E790, True),
    "ExpectedAutoSortWrapper": (0x160B00, True),
    "ExpectedSendAutoSortPacket": (0xECC70, False),
}


def parse_windows(src: str) -> dict[str, bytes]:
    """Extract the `static const std::uint8_t Name[] { ... }` byte arrays."""
    windows = {}
    for name in WINDOWS:
        body = re.search(
            rf"{name}\s*\[\s*\]\s*\{{(.*?)\}};", src, re.DOTALL
        )
        if not body:
            raise SystemExit(f"check_bytes: {name} not found in {SRC}")
        # Strip line comments, then read the 0x.. byte literals.
        text = re.sub(r"//[^\n]*", "", body.group(1))
        windows[name] = bytes(int(tok, 16) for tok in re.findall(r"0x([0-9A-Fa-f]{2})", text))
    return windows


def main(argv: list[str]) -> int:
    dumps = argv[1:]
    if not dumps:
        print(__doc__)
        return 2
    windows = parse_windows(SRC.read_text(encoding="utf-8"))

    failed = False
    for dump_path in dumps:
        image = pathlib.Path(dump_path).read_bytes()
        for name, (rva, require_unique) in WINDOWS.items():
            expected = windows[name]
            actual = image[rva : rva + len(expected)]
            if actual != expected:
                print(f"FAIL {dump_path}: {name} @ 0x{rva:X} does not match "
                      f"(expected {expected.hex(' ')}, got {actual.hex(' ')})")
                failed = True
                continue
            occurrences = 0
            index = image.find(expected)
            while index != -1:
                occurrences += 1
                index = image.find(expected, index + 1)
            uniqueness = "unique" if occurrences == 1 else f"{occurrences} occurrences"
            if require_unique and occurrences != 1:
                print(f"FAIL {dump_path}: {name} @ 0x{rva:X} is not unique ({uniqueness})")
                failed = True
                continue
            print(f"ok   {dump_path}: {name} @ 0x{rva:X} matches ({uniqueness}, "
                  f"{len(expected)} bytes)")

    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
