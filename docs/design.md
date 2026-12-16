# CapabilitiesAPI design

This records the constraints and decisions for the Droid Capabilities schema. Add a decision here
when it is made, with the reason, so it isn't re-decided later.

## Scope

- The schema that describes what a droid controller or board can do, and the C++ interfaces
  firmware uses to build, read and check that description.
- Software only. No PCB, and no firmware for a particular board.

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

`capabilities::kSchemaVersion` is the version a build reads and writes. A reader can read a
document with the same major version. Before 1.0 every minor version may break compatibility, so
major 0 also requires the same minor version (`canRead()` in
[`src/capabilities/version.h`](../src/capabilities/version.h)).

## Open questions

- What a capability is: the categories (motion, sound, lights, sensors, ...) and what each entry
  carries.
- The wire or storage encoding: a compact binary layout, JSON, or both.
- How a description travels between devices: over CAN through PunderCAN, over serial, or both.
- Which boards publish a description, and which read one.
