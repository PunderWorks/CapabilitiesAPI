# CapabilitiesAPI

[![CI](https://github.com/PunderWorks/CapabilitiesAPI/actions/workflows/ci.yml/badge.svg)](https://github.com/PunderWorks/CapabilitiesAPI/actions/workflows/ci.yml)

The Droid Capabilities schema and interfaces. A PunderWorks droid controller or board uses it to
describe what it can do, so every device describes itself the same way. The schema is
language-neutral, because boards implement it in C++ or in Rust. This repo holds the definition
and a C++ library for ESP32 and Arduino boards; it has no hardware of its own.

## Status

**Spec agreed. The C++ line parser and formatter are done. The board and client side are next.**

| Document | Contents |
|---|---|
| [docs/model.md](docs/model.md) | The data model: what a board reports, and the SERVO and CMD capabilities |
| [docs/serial.md](docs/serial.md) | The line encoding: `CAPI,...` text lines with a checksum, on serial and on CAN |
| [vectors/serial.jsonl](vectors/serial.jsonl) | Shared test vectors that every implementation must pass |
| [docs/boards.md](docs/boards.md) | What every board and bridge must do |
| [docs/design.md](docs/design.md) | Decisions, with their reasons |

Next: the PunderCAN service for CAN, then the C++ implementation in its own PRs. Then v0.1.0 gets tagged. A Rust implementation follows in this repo.

## Supported targets

| Target | Toolchain | Checked in CI |
|---|---|---|
| ESP32-S3, ESP32-C3 | Arduino on ESP-IDF (pioarduino) | Compile |
| Arduino Uno and other AVR boards | avr-gcc, C++11 | Compile |
| Native (host) | GCC or clang | Unit tests, ASan, UBSan, coverage |

## Using it

### PlatformIO

Add it to an environment with a pinned tag:

```ini
lib_deps =
	https://github.com/PunderWorks/CapabilitiesAPI.git#v0.1.0
```

### Arduino IDE

Install the repository as a library (Sketch → Include Library → Add .ZIP Library), then:

```cpp
#include <CapabilitiesAPI.h>

using namespace capabilities;

// A board reads a request line...
Request request;
RequestStatus status = parseRequest(line, length, "BOARDA", kServoCapability, request);

// ...and writes its reply, with the checksum, into a buffer.
char out[kReplyBufferSize];
size_t outLength = formatReply(reply, out, sizeof(out));
```

[examples/answer_roll_call](examples/answer_roll_call) is a complete sketch: a board that answers
the roll call and discovery.

### The C++ library

The library reads and writes CAPI lines. It uses no heap: a parsed line's text fields are spans
into the caller's buffer.

| Function | For |
|---|---|
| `parseRequest`, `formatReply` | Boards: read a request, write the reply |
| `formatRequest`, `parseReply` | Clients: write a request, read the replies |
| `LineWriter` | Building a line field by field, with its checksum |
| `crc8`, `checkChecksum`, `writeChecksum` | The `*HH` checksum on its own |

A board's request handling and a client's discovery come in a later release, with the CAN adapter.

## Development

Requires [PlatformIO](https://platformio.org/) Core, and [gcovr](https://gcovr.com/) for coverage.

```bash
# Unit tests (no hardware), with AddressSanitizer and UndefinedBehaviorSanitizer
pio test -e native

# The same with a coverage report in coverage/ (CI fails below 80 % of lines)
scripts/coverage.sh --fail-under 80

# Compile the example for a board, as CI does
pio ci examples/answer_roll_call --lib . --board uno
```

## Repository layout

| Path | Contents |
|---|---|
| [`src/CapabilitiesAPI.h`](src/CapabilitiesAPI.h) | Umbrella header for the Arduino IDE |
| [`src/capabilities/`](src/capabilities) | The library's portable core |
| [`test/`](test) | Native unit tests |
| [`examples/`](examples) | Sketches; CI compiles them for every supported board |
| [`docs/`](docs) | The spec, design notes and decisions |
| [`vectors/`](vectors) | Test vectors for the encodings |
| [`scripts/`](scripts) | Test, coverage and test-vector scripts |

## License

MIT. See [LICENSE](LICENSE).
