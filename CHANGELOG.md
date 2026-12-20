# Changelog

All notable changes to CapabilitiesAPI are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres
to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

## [0.5.1] - 2026-12-19

### Added
- `CapiClient::restorePort(index, port)` so clients persisting discovered boards across reboots can restore a board's last-known port for immediate targeted `send()` and `ping()` without `WHO?` traffic, synthetic `HERE` replies, or spurious `boardSeen()` callbacks.

### Fixed
- `CapiClient::receive()` now transitions a board's status from `kNotReporting` or `kUnknown` back to `kReporting` when a non-`HERE` request completes (`END`, `OK`, or `ERR`).

## [0.5.0] - 2026-12-19

### Added
- Portable `BoardLink` responder and header-only WCB ESP-NOW mesh adapter (`capabilities/wcb/board_link.h`) with active-path tracking, roll-call delay scheduling, and paced on-demand multi-line replies (#19).
- `SYS` v1 capability (`CAP,SYS,1`) with `STOP` (unicast and silent broadcast `CAPI,*,SYS,STOP`), `SAVE`, `RESET`, `REBOOT`, and `ErrorReason::kInterlock` (#20).
- `CMD` v1 compatible extensions: optional trailing `group` and `flags` (`A`/`D`/`T`) on `CMD,REC` and `CMD,ARG` parameter descriptors for `{name}` templates (#20).
- `CAPS,PREFIX` expanded to up to 16 entries of up to 16 printable characters, with optional trailing `I` (case-insensitive) and `W` (whole-word boundary) flags (#20).
- `LIGHT` v1 capability (`CAP,LIGHT,1,<count>`) with `LIST?`, `MODES?`, `POWER`, `BRIGHT`, `COLOR`, and `MODE` (index or random `R`) (#21).
- `AXIS` v1 capability (`CAP,AXIS,1,<count>`) for encoder-tracked motors, lifters, and rotary axes with signed `min`/`max`/`pos` bounds, units (`pct`/`deg`/`mm`/`steps`), flags (`H`/`R`/`V`/`W`/`M`), and `LIST?`, `MOVE`, `REL`, `VEL`, `HOME`, and `STOP` verbs (#22).
- `TELEM` v1 capability (`CAP,TELEM,1,<count>`) for read-only live status, sensor readings, and fault/warning flags with `LIST?` and compact `POLL?`/`VAL` polling (#23).
- `PARAM` v1 capability (`CAP,PARAM,1,<count>`) for generic typed configuration and calibration (`int`/`bool`/`enum`/`str`) with `LIST?`, `OPTS?`, `SET`, `SAVE`, and `RESET` (#23).
- `WIFIAP` v2 capability (`CAP,WIFIAP,2`) with `STATUS?` (`STAT` + `END`) and runtime-only `ON`/`OFF` control, plus shared Wi-Fi radio guidance in `docs/boards.md`; flag-only boards continue advertising `CAP,WIFIAP,1` (#24).
- Rust `no_std` crate parity for all new capabilities, `BoardLink`, and `WIFIAP` v2, plus shared test vectors in `vectors/serial.jsonl` (#19–#24).

### Changed
- Bumped package version to `0.5.0` in `library.json`, `library.properties`, `rust/Cargo.toml`, and `rust/Cargo.lock`, and updated `README.md` (#25).
- Protocol version remains `1`; all additions are wire-compatible except controllable `WIFIAP`, which explicitly reports version `2` (suppressing the v1 flag line).

### Breaking Changes (Rust)
- `Board` and `BoardLink::{handle, poll}` add defaulted generic handler type parameters (`Y = NoSystem, L = NoLights, A = NoAxes, T = NoTelem, P = NoParams, W = NoWifiAp`).
- `CapabilitySet`, `Capability`, `Verb`, `ReplyKind`, `RequestBody`, and `ReplyBody` add new fields and variants (exhaustive matches must be updated).

## [0.4.0] - 2026-12-18

### Added
- `SERVO` v1 `MOVES` verb for simultaneous masked moves across servo indices `0..31` with atomic validation before moving (#18).
- Optional trailing easing tokens (`L`, `I`, `O`, `IO`, `B`) on `MOVE` and `MOVES` (default `L`, omitted by canonical formatters) (#18).

### Fixed
- Aligned `docs/serial.md` `MOVES` validation order (`index` → `managed` → `range` → `stopped`) with the C++ and Rust implementations (#18).

## [0.3.0] - 2026-12-16

### Added
- `CAPS,PREFIX` discovery lines so boards declare the command prefixes they act on (#15).
- Rust `no_std` board side (`Board`, `ServoHandler`, `CommandHandler`, and CAN `answer_exchange`) (#16).

## [0.2.0] - 2026-12-16

### Added
- Rust `no_std`, heap-free, zero-dependency `capabilities` crate line codec checked against `vectors/serial.jsonl` (#12).
- `stopped` error reason for boards whose stop or emergency stop holds motion (#13).
- CI builds for CAN examples against PunderCAN v0.4.0 (#11).

## [0.1.0] - 2026-12-16

### Added
- Language-neutral Capabilities API protocol 1 data model, serial/CAN line encoding, and shared test vectors in `vectors/serial.jsonl` (#1–#5).
- Ping/reflash detection via `firmware`, `firmware_date`, and `config_rev` (#4).
- Heap-free C++11 core library: line codec (`parseRequest`, `formatReply`, `formatRequest`, `parseReply`, `LineWriter`, CRC-8 checksum), `Board` responder, `CapiClient`, and Arduino serial adapters (#6–#8).
- PunderCAN `punderworks.capi.Exchange` (service 243) server and client adapters (`capabilities/pundercan/exchange.h`) and examples (#9–#10).

[Unreleased]: https://github.com/PunderWorks/CapabilitiesAPI/compare/v0.5.1...HEAD
[0.5.1]: https://github.com/PunderWorks/CapabilitiesAPI/compare/v0.5.0...v0.5.1
[0.5.0]: https://github.com/PunderWorks/CapabilitiesAPI/compare/v0.4.0...v0.5.0
[0.4.0]: https://github.com/PunderWorks/CapabilitiesAPI/compare/v0.3.0...v0.4.0
[0.3.0]: https://github.com/PunderWorks/CapabilitiesAPI/compare/v0.2.0...v0.3.0
[0.2.0]: https://github.com/PunderWorks/CapabilitiesAPI/compare/v0.1.0...v0.2.0
[0.1.0]: https://github.com/PunderWorks/CapabilitiesAPI/releases/tag/v0.1.0
