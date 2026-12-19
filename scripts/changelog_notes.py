#!/usr/bin/env python3
"""Extracts the release notes for a version or tag from CHANGELOG.md.

Usage:
    scripts/changelog_notes.py <version-or-tag> [path/to/CHANGELOG.md]
"""

import os
import re
import sys


def extract_notes(text, version):
    target = version[1:] if version.startswith("v") else version
    heading = re.compile(r"^## \[" + re.escape(target) + r"\](?:\s|$)")
    next_section = re.compile(r"^(?:## \[|\[[^\]]+\]:\s*)")

    lines = text.splitlines()
    start = None
    for index, line in enumerate(lines):
        if heading.match(line):
            start = index + 1
            break
    if start is None:
        return None

    end = len(lines)
    for index in range(start, len(lines)):
        if next_section.match(lines[index]):
            end = index
            break

    return "\n".join(lines[start:end]).strip()


def main(argv):
    if len(argv) < 2 or len(argv) > 3:
        print("usage: changelog_notes.py <version-or-tag> [path/to/CHANGELOG.md]", file=sys.stderr)
        return 2

    version = argv[1]
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    path = argv[2] if len(argv) == 3 else os.path.join(root, "CHANGELOG.md")

    with open(path, encoding="utf-8") as handle:
        notes = extract_notes(handle.read(), version)

    if notes is None:
        print(f"error: no section found for {version!r} in {path}", file=sys.stderr)
        return 1
    if not notes:
        print(f"error: section for {version!r} is empty in {path}", file=sys.stderr)
        return 1

    print(notes)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
