"""
vector_header.py — PlatformIO pre-build extra script for the native envs.

Turns vectors/serial.jsonl into a C header, capi_vectors.h, in the build
directory, so the native tests run every shared test vector. The header is
regenerated on every build and never committed.

Each case becomes {request, line, outcome, expected}:
  - outcome 'e' (expect): `expected` is the parsed line as sorted
    `key=value` items joined by `;`. null is `null`, booleans are
    `true`/`false`, and a MOVE target {"us": 1500} is `target.us=1500`.
  - outcome 'x' (error): `expected` is the ERR's verb, n and reason, the same way.
  - outcome 'i' (ignore): `expected` is empty.

The tests render what the C++ parser read in the same form and compare.
"""

import json
import os

try:
    Import("env")  # noqa: F821 — SCons Import
except NameError:  # run by hand
    env = None


def render_value(value):
    if value is None:
        return "null"
    if value is True:
        return "true"
    if value is False:
        return "false"
    return str(value)


def canonical(fields):
    items = []
    for key, value in fields.items():
        if isinstance(value, dict):
            items.extend("%s.%s=%s" % (key, k, render_value(v)) for k, v in value.items())
        else:
            items.append("%s=%s" % (key, render_value(value)))
    return ";".join(sorted(items))


def c_string(text):
    # JSON string escapes are valid C escapes for printable ASCII.
    return json.dumps(text)


def build_header(vectors_path):
    rows = []
    with open(vectors_path) as vectors:
        for number, text in enumerate(vectors, 1):
            if not text.strip():
                continue
            case = json.loads(text)
            if "expect" in case:
                outcome, expected = "e", canonical(case["expect"])
            elif "error" in case:
                outcome, expected = "x", canonical(case["error"])
            else:
                outcome, expected = "i", ""
            rows.append("  {%d, %s, '%s', %s, %d}," % (
                case["dir"] == "request", c_string(case["line"]), outcome, c_string(expected), number))
    return "\n".join([
        "// Generated from vectors/serial.jsonl by scripts/vector_header.py. Don't edit.",
        "#pragma once",
        "",
        "struct VectorCase {",
        "  bool request;",
        "  const char* line;",
        "  char outcome;  // 'e' expect, 'x' error, 'i' ignore",
        "  const char* expected;",
        "  int lineNumber;",
        "};",
        "",
        "static const VectorCase kVectorCases[] = {",
    ] + rows + ["};", ""])


def write_header(root, out_dir):
    os.makedirs(out_dir, exist_ok=True)
    header = build_header(os.path.join(root, "vectors", "serial.jsonl"))
    path = os.path.join(out_dir, "capi_vectors.h")
    old = open(path).read() if os.path.exists(path) else None
    if header != old:  # leave the file alone when nothing changed, so nothing rebuilds
        with open(path, "w") as out:
            out.write(header)


if env is not None:
    out_dir = os.path.join(env.subst("$BUILD_DIR"), "generated")
    write_header(env.subst("$PROJECT_DIR"), out_dir)
    env.Append(CPPPATH=[out_dir])
