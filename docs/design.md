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

### Schema versioning

A schema version is a major and a minor number, each 0–255. An implementation reads and writes
one version. A reader can read a document with the same major version. Before 1.0 every minor
version may break compatibility, so major 0 also requires the same minor version.

In C++: `capabilities::kSchemaVersion` and `canRead()` in
[`src/capabilities/version.h`](../src/capabilities/version.h).

## Open questions

- What a capability is: the categories (motion, sound, lights, sensors, ...) and what each entry
  carries.
- The wire or storage encoding: a compact binary layout, JSON, or both. It must be easy to
  implement in both C++ (no heap, 2 KB of RAM on an Uno) and `no_std` Rust.
- The format of the language-neutral definition (an IDL, DSDL as PunderCAN uses, or a
  hand-written spec) and whether bindings are generated from it.
- Where the Rust implementation lives: a crate in this repo, or a separate repo that follows the
  definition here.
- How a description travels between devices: over CAN through PunderCAN, over serial, or both.
- Which boards publish a description, and which read one.
