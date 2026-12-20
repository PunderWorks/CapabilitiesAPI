# CapabilitiesAPI

[![CI](https://github.com/PunderWorks/CapabilitiesAPI/actions/workflows/ci.yml/badge.svg)](https://github.com/PunderWorks/CapabilitiesAPI/actions/workflows/ci.yml)

The Droid Capabilities schema and interfaces. A PunderWorks droid controller or board uses it to
describe what it can do, so every device describes itself the same way. The schema is
language-neutral, because boards implement it in C++ or in Rust. This repo holds the definition,
a C++ library for ESP32 and Arduino boards, and a Rust crate for Rust firmware; it has no hardware
of its own.

## Status

**v0.5.1: the C++ library (both sides, on serial, CAN, and WCB ESP-NOW mesh) and the Rust `no_std`
crate (line codec and board side). Adds portable `BoardLink` + WCB adapter, `SYS` v1 (with silent
broadcast `STOP`), `CMD` v1 templates/groups/flags, expanded `PREFIX` (16×16 + `I`/`W` flags),
`LIGHT` v1, `AXIS` v1, `TELEM` v1, `PARAM` v1, and `WIFIAP` v2 status/ON/OFF control.**

| Document | Contents |
|---|---|
| [docs/model.md](docs/model.md) | The data model: what a board reports, and the `SERVO`, `CMD`, `SYS`, `LIGHT`, `AXIS`, `TELEM`, `PARAM`, and `WIFIAP` capabilities |
| [docs/serial.md](docs/serial.md) | The line encoding: `CAPI,...` text lines with a checksum, on serial and on CAN |
| [vectors/serial.jsonl](vectors/serial.jsonl) | Shared test vectors that every implementation must pass |
| [docs/boards.md](docs/boards.md) | What every board and bridge must do |
| [docs/design.md](docs/design.md) | Decisions, with their reasons |
| [CHANGELOG.md](CHANGELOG.md) | Release history and breaking-change notes |


## Supported targets

| Target | Toolchain | Checked in CI |
|---|---|---|
| ESP32-S3, ESP32-C3 | Arduino on ESP-IDF (pioarduino) | Compile |
| Arduino Uno and other AVR boards | avr-gcc, C++11 | Compile |
| Native (host) | GCC or clang | Unit tests, ASan, UBSan, coverage |
| Rust, `no_std` (e.g. ESP32-C5, `riscv32imac-unknown-none-elf`) | Rust 1.100.1 | Build, plus tests, clippy and coverage on the host |

## Using it

### PlatformIO

Add it to an environment with a pinned tag:

```ini
lib_deps =
	https://github.com/PunderWorks/CapabilitiesAPI.git#v0.5.1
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

[examples/servo_board](examples/servo_board) is a complete sketch: a board with two servos and
two commands, served on its serial port.

### The C++ library

The library reads and writes CAPI lines. It uses no heap: a parsed line's text fields are spans
into the caller's buffer.

| Function | For |
|---|---|
| `parseRequest`, `formatReply` | Boards: read a request, write the reply |
| `formatRequest`, `parseReply` | Clients: write a request, read the replies |
| `LineWriter` | Building a line field by field, with its checksum |
| `crc8`, `checkChecksum`, `writeChecksum` | The `*HH` checksum on its own |
| `Board`, with optional handlers (`ServoHandler`, `CommandHandler`, `SystemHandler`, `LightHandler`, `AxisHandler`, `TelemHandler`, `ParamHandler`, `WifiApHandler`) | Boards: answer every request from the board's description and its handlers. Checks indexes, managed items, bounds, and flags, and keeps `config_rev` and `dirty` |
| `BoardLink`, with your `BoardLinkSink` | Boards: multi-path active-path locking, roll-call delay, and paced on-demand multi-line replies |
| `StreamBoard` (Arduino) | Serves a `Board` on a serial port, with the roll-call delay |
| `WcbBoardLink` (WCB_Client) | Header-only ESP32/Arduino adapter (`capabilities/wcb/board_link.h`) serving a `Board` on a WCB ESP-NOW mesh and optional serial `Stream` |
| `CapiClient`, with your `ClientListener` | Clients: roll call, pings, one request at a time per board on the port it last answered on, duplicate ids, and the change check after each `HERE` |
| `StreamClient` (Arduino) | Connects a `CapiClient` to one or more serial ports |
| `LineReader`, `ReplyLineReader` | Collect serial characters into request or reply lines |
| `CanClientPort`, with your `CanTransport` | A `CapiClient` port on CAN: sends each line to its board's node, or to every online node, and pages through replies |
| `PunderCanBoard`, `PunderCanClientPort` (PunderCAN) | Serve a `Board` on CAN, and give a `CapiClient` a CAN port, through PunderCAN's `punderworks.capi.Exchange` helpers |

`examples/find_boards` is a controller that runs a roll call and pings what it finds.

### CAN

The PunderCAN adapters are in `capabilities/pundercan/exchange.h`, which `CapabilitiesAPI.h`
doesn't include: a sketch that uses CAN includes it and lists PunderCAN in its dependencies.
`Board::answer()` keeps no state between the lines of a reply, so one `Board` serves serial and CAN
at once. [examples/can_board](examples/can_board) and
[examples/can_find_boards](examples/can_find_boards) show both sides on an ESP32. A CAN board needs
both libraries:

```ini
lib_deps =
	https://github.com/PunderWorks/CapabilitiesAPI.git#v0.5.1
	https://github.com/PunderWorks/PunderCAN.git#v0.4.0
```

PunderCAN v0.4.0 is the first release with the `punderworks.capi.Exchange` service.

### Rust

[`rust/`](rust) is the `capabilities` crate: `no_std`, no heap, no dependencies. Add it as a git
dependency with a pinned tag:

```toml
[dependencies]
capabilities = { git = "https://github.com/PunderWorks/CapabilitiesAPI", tag = "v0.5.1" }
```

| Item | For |
|---|---|
| `parse_request`, `format_reply`, `format_request`, `parse_reply` | The line codec. A request or reply body is an enum with one variant per kind of line |
| `LineWriter`, `crc8`, `check_checksum`, `write_checksum` | Building a line field by field, and the checksum on its own |
| `Board`, with optional handlers (`ServoHandler`, `CommandHandler`, `SystemHandler`, `LightHandler`, `AxisHandler`, `TelemHandler`, `ParamHandler`, `WifiApHandler`) | Boards: answer every request from the board's description and its handlers, as C++'s `Board` does. `answer_exchange` is the form for CAN's Exchange |
| `BoardLink`, with your `BoardLinkSink` | Boards: multi-path active-path locking, roll-call delay, and paced on-demand multi-line replies |

There is no Rust client yet: one comes when a Rust controller needs it.

## Development

Requires [PlatformIO](https://platformio.org/) Core, and [gcovr](https://gcovr.com/) for coverage.

```bash
# Unit tests (no hardware), with AddressSanitizer and UndefinedBehaviorSanitizer
pio test -e native

# The same with a coverage report in coverage/ (CI fails below 80 % of lines)
scripts/coverage.sh --fail-under 80

# Compile the example for a board, as CI does
pio ci examples/servo_board --lib . --board uno

# Rust (in rust/): tests, lints, the no_std build and coverage, as CI runs them
cd rust
cargo test
cargo fmt --check && cargo clippy --all-targets -- -D warnings
cargo build --target riscv32imac-unknown-none-elf
cargo llvm-cov --fail-under-lines 80
```

## Repository layout

| Path | Contents |
|---|---|
| [`src/CapabilitiesAPI.h`](src/CapabilitiesAPI.h) | Umbrella header for the Arduino IDE |
| [`src/capabilities/`](src/capabilities) | The library's portable core |
| [`rust/`](rust) | The Rust crate, `capabilities` |
| [`test/`](test) | Native unit tests |
| [`examples/`](examples) | Sketches; CI compiles them for every supported board (the `can_*` ones for the ESP32s) |
| [`docs/`](docs) | The spec, design notes and decisions |
| [`vectors/`](vectors) | Test vectors for the encodings |
| [`scripts/`](scripts) | Test, coverage and test-vector scripts |

## License

MIT. See [LICENSE](LICENSE).
