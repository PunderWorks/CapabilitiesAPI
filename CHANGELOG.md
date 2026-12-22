# Changelog

What's changed in each CapabilitiesAPI release, newest first. Each entry is
also that release's notes: the GitHub release page shows it. Boards pin a tag,
so lead with what a board or client must change to update.

A version bump has to bring its entry: CI fails a PR when `library.json`,
`library.properties` and `rust/Cargo.toml` name a version with no dated entry
here (or don't agree). Every entry is a release: there's no "Unreleased"
section, and the PR that bumps the version writes its entry. See "Releases" in
`AGENTS.md`.

## [0.5.1](https://github.com/PunderWorks/CapabilitiesAPI/releases/tag/v0.5.1) - 2026-12-19

### Added
- **Restore a board's port after a reboot.** `CapiClient::restorePort(index, port)` puts back a board's last-known port, so a client that saves the boards it found can `send()` and `ping()` them straight away. No `WHO?` traffic, no made-up `HERE` replies, and no extra `boardSeen()` callbacks. (#27)

### Fixed
- **A board that answers comes back to `kReporting`.** `CapiClient::receive()` now moves a board from `kNotReporting` or `kUnknown` back to `kReporting` when any request completes (`END`, `OK` or `ERR`), not only on `HERE`. (#27)

## [0.5.0](https://github.com/PunderWorks/CapabilitiesAPI/releases/tag/v0.5.0) - 2026-12-19

Six new capabilities, a mesh responder, and the Rust crate keeps up with all of it. The protocol is still version `1`: every addition is wire-compatible, except that a controllable `WIFIAP` reports version `2`.

### Before you update (Rust)
- **`Board` and `BoardLink::{handle, poll}` take more handler type parameters.** They all have defaults (`Y = NoSystem, L = NoLights, A = NoAxes, T = NoTelem, P = NoParams, W = NoWifiAp`), so most code builds unchanged.
- **New fields and variants** in `CapabilitySet`, `Capability`, `Verb`, `ReplyKind`, `RequestBody` and `ReplyBody`. Exhaustive `match`es need the new arms.

### Added
- **`BoardLink`**, a portable responder, and a header-only WCB ESP-NOW mesh adapter (`capabilities/wcb/board_link.h`). It tracks the active path, schedules roll-call delays, and paces multi-line replies on demand. (#19)
- **`SYS` v1** (`CAP,SYS,1`): `STOP` (unicast, or a silent broadcast `CAPI,*,SYS,STOP`), `SAVE`, `RESET` and `REBOOT`, plus the `interlock` error reason. (#20)
- **`CMD` parameter groups and flags.** `CMD,REC` and `CMD,ARG` descriptors for `{name}` templates take an optional trailing `group` and `flags` (`A`/`D`/`T`). Compatible with `CMD` v1. (#20)
- **More `CAPS,PREFIX` room**: up to 16 prefixes of up to 16 printable characters, with optional `I` (case-insensitive) and `W` (whole word) flags. (#20)
- **`LIGHT` v1** (`CAP,LIGHT,1,<count>`) for light zones: `LIST?`, `MODES?`, `POWER`, `BRIGHT`, `COLOR` and `MODE` (by index, or `R` for random). (#21)
- **`AXIS` v1** (`CAP,AXIS,1,<count>`) for encoder-tracked motors, lifters and rotary axes: signed `min`/`max`/`pos`, units (`pct`/`deg`/`mm`/`steps`), flags (`H`/`R`/`V`/`W`/`M`), and `LIST?`, `MOVE`, `REL`, `VEL`, `HOME` and `STOP`. (#22)
- **`TELEM` v1** (`CAP,TELEM,1,<count>`) for read-only status, sensor readings and fault or warning flags, with `LIST?` and compact `POLL?`/`VAL` polling. (#23)
- **`PARAM` v1** (`CAP,PARAM,1,<count>`) for typed settings and calibration (`int`/`bool`/`enum`/`str`), with `LIST?`, `OPTS?`, `SET`, `SAVE` and `RESET`. (#23)
- **`WIFIAP` v2** (`CAP,WIFIAP,2`): `STATUS?` (`STAT` then `END`) and runtime-only `ON`/`OFF`. A board with just the flag keeps advertising `CAP,WIFIAP,1`. `docs/boards.md` covers sharing the Wi-Fi radio. (#24)
- **The Rust crate does all of the above**: every new capability, `BoardLink` and `WIFIAP` v2, checked against the shared vectors in `vectors/serial.jsonl`. (#19–#24)

## [0.4.0](https://github.com/PunderWorks/CapabilitiesAPI/releases/tag/v0.4.0) - 2026-12-18

### Added
- **`SERVO` `MOVES`** moves several servos at once: a mask over indices `0..31`, validated as a whole before anything moves. (#18)
- **Easing on `MOVE` and `MOVES`**: an optional trailing `L`, `I`, `O`, `IO` or `B`. The default is `L`, which formatters leave out. (#18)

### Fixed
- **`docs/serial.md` checks `MOVES` in the order the code does**: `index`, then `managed`, `range`, `stopped`. (#18)

## [0.3.0](https://github.com/PunderWorks/CapabilitiesAPI/releases/tag/v0.3.0) - 2026-12-16

### Added
- **Boards declare the command prefixes they act on**, with `CAPS,PREFIX` lines in discovery. (#15)
- **The Rust crate answers requests too**: `Board`, `ServoHandler`, `CommandHandler`, and `answer_exchange` for CAN. (#16)

## [0.2.0](https://github.com/PunderWorks/CapabilitiesAPI/releases/tag/v0.2.0) - 2026-12-16

### Added
- **A Rust crate**, `capabilities`: a `no_std`, heap-free, dependency-free line codec, checked against `vectors/serial.jsonl`. (#12)
- **The `stopped` error reason**, for a board whose stop or emergency stop is holding motion. (#13)
- **CI builds the CAN examples** against PunderCAN v0.4.0. (#11)

## [0.1.0](https://github.com/PunderWorks/CapabilitiesAPI/releases/tag/v0.1.0) - 2026-12-16

The first release: protocol 1, and a C++ library that speaks it on serial and CAN.

### Added
- **The Capabilities API, protocol 1**: a language-neutral data model, the serial and CAN line encoding, and shared test vectors in `vectors/serial.jsonl`. (#1–#5)
- **Ping a known board, and spot a reflash or a settings change**, from `firmware`, `firmware_date` and `config_rev`. (#4)
- **A heap-free C++11 library**: the line codec (`parseRequest`, `formatReply`, `formatRequest`, `parseReply`, `LineWriter`, CRC-8 checksum), a `Board` responder, `CapiClient`, and Arduino serial adapters. (#6–#8)
- **PunderCAN**: server and client adapters for `punderworks.capi.Exchange` (service 243) in `capabilities/pundercan/exchange.h`, with examples. (#9–#10)
