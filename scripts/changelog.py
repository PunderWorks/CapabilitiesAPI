#!/usr/bin/env python3
"""changelog.py: reads CHANGELOG.md, the source of every release's notes.

Each release is a level-2 heading with its version and date, newest first:

    ## [0.5.1](https://github.com/PunderWorks/CapabilitiesAPI/releases/tag/v0.5.1) - 2026-12-19

(the link is optional: `## 0.5.1 - 2026-12-19` works too). Everything up to the
next level-2 heading is that release's notes. Headings inside ``` code fences
don't count.

Every entry is a release: there's no `## Unreleased` section. Notes are written
in the PR that bumps the version, so what's in the changelog is what shipped
(or what the bump PR is about to ship).

The version lives in three files that must agree: library.json,
library.properties and rust/Cargo.toml.

Commands:
    changelog.py check            the three version files agree, and CHANGELOG.md
                                  has a dated, non-empty entry for that version
                                  (CI runs this, so a version bump has to bring
                                  its entry)
    changelog.py notes [VERSION]  print a release's notes (default: the library's
                                  version)
"""

import json
import os
import re
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RELEASES_URL = "https://github.com/PunderWorks/CapabilitiesAPI/releases/tag/v"

_HEADING = re.compile(
    r"^##\s+\[?(?P<version>\d+\.\d+\.\d+)\]?(?:\([^)]*\))?"
    r"(?:\s+-\s+(?P<date>.+?))?\s*$",
    re.IGNORECASE,
)
_DATE = re.compile(r"^\d{4}-\d{2}-\d{2}$")
_UNRELEASED = re.compile(r"unreleased", re.IGNORECASE)


class Entry:
    def __init__(self, version, date, body, line):
        self.version = version  # "0.5.1"
        self.date = date        # "2026-12-19", or None
        self.body = body        # the notes, stripped
        self.line = line        # 1-based line of the heading

    def __repr__(self):
        return "Entry(%r, %r, line %d)" % (self.version, self.date, self.line)


def parse(text):
    """The entries in CHANGELOG.md text, in file order. Raises ValueError on a
    level-2 heading that isn't a version heading."""
    entries = []
    fence = False
    current = None
    body = []
    for n, line in enumerate(text.replace("\r\n", "\n").split("\n"), 1):
        if line.startswith("```"):
            fence = not fence
        if not fence and line.startswith("## "):
            m = _HEADING.match(line)
            if not m and _UNRELEASED.search(line):
                raise ValueError("line %d: no 'Unreleased' section: every entry is a "
                                 "release, written in the PR that bumps the version" % n)
            if not m:
                raise ValueError("line %d: %r isn't a release heading "
                                 "(want '## [X.Y.Z](link) - YYYY-MM-DD')" % (n, line))
            if current:
                entries.append(Entry(current[0], current[1], "\n".join(body).strip(), current[2]))
            current = (m.group("version"), m.group("date"), n)
            body = []
        elif current:
            body.append(line)
    if current:
        entries.append(Entry(current[0], current[1], "\n".join(body).strip(), current[2]))
    return entries


def _key(version):
    return tuple(int(p) for p in version.split("."))


def find(entries, version):
    version = version.lstrip("vV")
    for e in entries:
        if e.version == version:
            return e
    return None


def notes(text, version):
    """A release's notes, or None when CHANGELOG.md has no entry for it."""
    e = find(parse(text), version)
    return e.body if e else None


def problems(text, version):
    """What's wrong with CHANGELOG.md for releasing `version`; empty when fine."""
    try:
        entries = parse(text)
    except ValueError as err:
        return [str(err)]
    found = []
    seen = set()
    for e in entries:
        if e.version in seen:
            found.append("line %d: %s appears twice" % (e.line, e.version))
        seen.add(e.version)
        if not e.date or not _DATE.match(e.date):
            found.append("line %d: %s needs a date as YYYY-MM-DD" % (e.line, e.version))
    for a, b in zip(entries, entries[1:]):
        if _key(a.version) <= _key(b.version):
            found.append("line %d: %s comes after %s, but entries go newest first"
                         % (b.line, b.version, a.version))
    e = find(entries, version)
    if e is None:
        found.append("no entry for %s, the library's version: add a "
                     "'## [%s](%s%s) - YYYY-MM-DD' section with its notes"
                     % (version, version, RELEASES_URL, version))
    elif not e.body:
        found.append("line %d: the %s entry has no notes" % (e.line, version))
    return found


def _read(repo_root, path):
    with open(os.path.join(repo_root, path), encoding="utf-8") as f:
        return f.read()


def versions(repo_root=REPO_ROOT):
    """The version each version file names, as {path: version or None}."""
    found = {}
    found["library.json"] = json.loads(_read(repo_root, "library.json")).get("version")
    m = re.search(r"^version\s*=\s*(\S+)\s*$", _read(repo_root, "library.properties"), re.M)
    found["library.properties"] = m.group(1) if m else None
    # The first `version` in Cargo.toml is the [package] one: it comes before
    # any dependency table.
    m = re.search(r'^version\s*=\s*"([^"]+)"', _read(repo_root, "rust/Cargo.toml"), re.M)
    found["rust/Cargo.toml"] = m.group(1) if m else None
    return found


def version_problems(found):
    """What's wrong with the version files; empty when they all name one version."""
    missing = [p for p, v in found.items() if not v]
    if missing:
        return ["no version found in " + ", ".join(missing)]
    if len(set(found.values())) > 1:
        return ["the version files disagree (%s): bump them together"
                % ", ".join("%s %s" % (p, v) for p, v in found.items())]
    return []


def library_version(repo_root=REPO_ROOT):
    """The library's version. Raises ValueError when the version files disagree."""
    found = versions(repo_root)
    bad = version_problems(found)
    if bad:
        raise ValueError(bad[0])
    return found["library.json"]


def read(repo_root=REPO_ROOT):
    return _read(repo_root, "CHANGELOG.md")


def main(argv):
    if not argv or argv[0] not in ("check", "notes"):
        print(__doc__.strip(), file=sys.stderr)
        return 2
    text = read()
    if argv[0] == "check":
        found = versions()
        bad = version_problems(found)
        if not bad:
            bad = ["CHANGELOG.md: " + p for p in problems(text, found["library.json"])]
        for p in bad:
            print(p, file=sys.stderr)
        if not bad:
            print("CHANGELOG.md has an entry for %s." % found["library.json"])
        return 1 if bad else 0
    if len(argv) > 1:
        version = argv[1]
    else:
        try:
            version = library_version()
        except ValueError as err:
            print(err, file=sys.stderr)
            return 1
    body = notes(text, version)
    if body is None:
        print("CHANGELOG.md: no entry for %s" % version, file=sys.stderr)
        return 1
    print(body)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
