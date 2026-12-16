#!/usr/bin/env python3
"""Checks vectors/serial.jsonl itself, before any implementation runs it (docs/serial.md#test-vectors).

- Every case is valid JSON with a known `dir`, a `line`, and exactly one of `expect`, `error`
  or `ignore`.
- Every line is printable ASCII.
- Every reply that isn't ignored carries a correct checksum and fits in 179 characters.
- Every request that isn't ignored fits in 63 characters, and any checksum it carries is correct.

Exits non-zero, listing the problems, if any case fails.
"""

import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from capi_checksum import split  # noqa: E402

LIMITS = {"request": 63, "reply": 179}
OUTCOMES = ("expect", "error", "ignore")


def check_case(case):
    problems = []
    direction = case.get("dir")
    line = case.get("line")
    if direction not in LIMITS:
        return ["unknown dir %r" % direction]
    if not isinstance(line, str) or not line:
        return ["missing line"]
    if sum(key in case for key in OUTCOMES) != 1:
        problems.append("needs exactly one of %s" % ", ".join(OUTCOMES))
    if direction == "reply" and "error" in case:
        problems.append("a reply can't have an error outcome")
    if any(not 0x20 <= ord(c) <= 0x7E for c in line):
        problems.append("not printable ASCII")
    if case.get("ignore"):
        return problems

    if len(line) > LIMITS[direction]:
        problems.append("%d characters, over %d" % (len(line), LIMITS[direction]))
    _, checksum_ok = split(line)
    if checksum_ok is False:
        problems.append("wrong checksum")
    if direction == "reply" and checksum_ok is None:
        problems.append("reply without a checksum")
    return problems


def main(path):
    failures = 0
    with open(path) as vectors:
        for number, text in enumerate(vectors, 1):
            if not text.strip():
                continue
            try:
                case = json.loads(text)
            except ValueError as err:
                print("%s:%d: invalid JSON: %s" % (path, number, err))
                failures += 1
                continue
            for problem in check_case(case):
                print("%s:%d: %s: %s" % (path, number, problem, case.get("line")))
                failures += 1
    if failures:
        print("%d problem(s)" % failures)
        return 1
    print("%s: OK" % path)
    return 0


if __name__ == "__main__":
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "vectors", "serial.jsonl")))
