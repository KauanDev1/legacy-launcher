#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Names the places of a game's "[crash] +0x..." line: crash_stack.py <legacyrecomp-game> <log>. Function names only."""
import bisect
import re
import subprocess
import sys


def main() -> int:
    if len(sys.argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    lines = [l for l in open(sys.argv[2], errors="replace") if l.startswith("[crash]")]
    if not lines:
        print("no [crash] line", file=sys.stderr)
        return 1
    out = subprocess.run(["nm", "-C", "--defined-only", sys.argv[1]], capture_output=True, text=True, check=True).stdout
    symbols = sorted((int(a, 16), name) for a, kind, name in (l.split(" ", 2) for l in out.splitlines() if l[:1] != " ") if kind in "tT")
    for place in re.findall(r"\+0x([0-9a-f]+)", lines[-1]):
        a = int(place, 16)
        i = bisect.bisect_right(symbols, (a, "\uffff")) - 1
        print(f"{symbols[i][1]} +{a - symbols[i][0]:#x}" if i >= 0 else f"+{a:#x}")
    return 0


sys.exit(main())
