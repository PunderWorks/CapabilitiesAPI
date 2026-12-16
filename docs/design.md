# CapabilitiesAPI design

This records the constraints and decisions for the Droid Capabilities schema. Add a decision here
when it is made, with the reason, so it isn't re-decided later.

## Scope

- The schema that describes what a droid controller or board can do, and the C++ interfaces
  firmware uses to build, read and check that description.
- Software only. No PCB, and no firmware for a particular board.

## Languages

Boards that implement the schema are not all C++: some firmware is Rust (DroidPowerSense already
is). So the schema is defined in a language-neutral form, and that definition is the source of
truth. The C++ library in `src/` is one implementation of it, for ESP32 and Arduino boards; a Rust
implementation is another, with the same standing.

- Every rule an implementation must follow (encoding, versioning, compatibility) is written down
  here or in the schema definition, never only in code.
- Bindings should be generated from the definition where practical, as PunderCAN generates its C
  types from DSDL, so the languages can't drift apart. Hand-written code is limited to what
  generation can't cover.
- Shared test vectors (encoded examples with their expected meaning) should live with the
  definition, so every implementation is tested against the same bytes.

## Constraints

| | |
|---|---|
| Targets | ESP32-S3, ESP32-C3 (Arduino on ESP-IDF) and AVR Arduino boards (Uno, Mega) |
| Language | C++11, no STL, no exceptions, no RTTI (avr-gcc has no C++ standard library) |
| Memory | No heap after init. Storage from template sizes or caller buffers. An Uno has 2 KB of RAM |
| Platform code | Only in `src/capabilities/arduino/`, thin, with no logic worth testing |
| Tests | Native, with no hardware, under ASan and UBSan, with an 80 % line-coverage floor |

## Decisions

### License: MIT

Matches PunderCAN, the other shared PunderWorks library, so any board firmware can use it.

### A generic API

Any board can report its capabilities, and any controller can be the client. Nothing in the spec
assumes a particular droid, board set or wiring. Board ids are defined by each board's firmware. A
client finds the boards on a link with a roll call (`CAPI,*,WHO?,<nonce>`), which gets one line back from
each board after a random delay. The nonce stops a board with two inbound paths from answering
twice and looking like a duplicate. The client then asks each board for its capabilities in turn. No
board has to be set up in the client first. A real setup is documented in
its own repos, and examples here use placeholder ids.

### One data model, separate encodings

[model.md](model.md) defines what is reported and what can be asked, without bytes. Each link has
its own encoding:
- serial text lines now, in [serial.md](serial.md);
- CAN later, as DSDL types in PunderCAN, which owns every PunderWorks DSDL type and ID.

### Serial encoding: comma-separated text lines

Fields are separated by commas and come in a fixed order. Every line starts `CAPI,`.

- **Why text, not binary:**
  - The lines must pass through what droids already use: Marcduino-style text command readers, WCB
    serial bridges and the WCB mesh. Some of those share a port with other text commands.
  - Positional comma fields are nearly as compact as a binary format here, because names and
    labels make up most of the bytes.
  - They can be parsed on a 2 KB AVR.
- **Rejected:**
  - Protocol Buffers with COBS framing: binary can't safely share a text command link.
  - JSON: too large for a 179-character mesh payload, and too costly to parse on AVR.
- **Line limits:** 63 characters for a request (64-byte line buffers) and 179 for a reply (one
  WCB mesh payload).

### Prefix: CAPI

- **What it does:** every line starts `CAPI,` ("Capabilities API"), which separates this protocol
  from other commands and status text on the same link.
- **One prefix, not two:** the prefix names the protocol, not an action, so it fits queries and
  commands alike. The verb says what a line does. One prefix means one string for a board to
  check and one set of clashes to avoid.
- **Four letters:** a two-letter prefix risks clashing with other firmware (DC, for example, could
  read as power). Four letters plus the comma make a clash unlikely.
- **Generic:** the name isn't tied to droids.
- **Cost:** two characters per line. To keep requests within 63, the group limit dropped from 32
  to 30 characters.
- **Rejected:**
  - `QC` ("query capabilities"): misnames the commands and is only two letters.
  - A separate prefix for commands.

### How the definition is written

- **The definition:** a prose spec ([model.md](model.md), [serial.md](serial.md)) and shared test
  vectors ([`vectors/serial.jsonl`](../vectors/serial.jsonl)).
- **No generated code:** for line-oriented text, a hand-written parser per language, checked
  against the same vectors, is simpler than generating one.
- **CAN:** gets generated code from DSDL through PunderCAN.

### Versioning

- **What's versioned:** the protocol and each capability, each with one integer.
- **When it changes:** a version goes up only for a breaking change.
- **Compatible changes:** append fields or add record kinds, and readers ignore what they don't
  know. That lets mismatched boards and clients degrade gracefully instead of refusing each other.
- **The scaffold's C++ code is out of date:** it still has a major/minor `SchemaVersion` and
  `canRead()`. The implementation PR replaces them.

## Open questions

- **CAN:** for a board behind a CAN-to-serial bridge, should it use a CAN encoding, or pass the
  serial lines through as text?
- **Rust:** where does the implementation live, a crate in this repo or a separate repo that
  follows the definition here?
- **Checksum:** should a reply line carry one, for noisy links such as 9600 baud on a shared UART?
  Not in v1.
- **OTA:** how is an update done? v1 only reports that a board supports it.
