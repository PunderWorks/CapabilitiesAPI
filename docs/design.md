# CapabilitiesAPI design

This records the constraints and decisions for the Droid Capabilities schema. Add a decision here
when it is made, with the reason, so it isn't re-decided later.

The plan these decisions come from, with its alternatives and implementation steps, is the
[Droid Capabilities API plan](https://claude.ai/artifact/M9R6av7mMCVHNtXkUmGW7K).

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

[model.md](model.md) defines what is reported and what can be asked, without bytes.
[serial.md](serial.md) encodes it as text lines, and the same lines travel on CAN (below).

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
- **Cost:** two characters per line. With the checksum's three, the group limit dropped from 32
  to 28 characters, to keep requests within 63.
- **Rejected:**
  - `QC` ("query capabilities"): misnames the commands and is only two letters.
  - A separate prefix for commands.

### CAN: one service that carries the lines

- **Decision:** on CAN, the same `CAPI` lines travel inside one new PunderCAN service,
  `punderworks.capi.Exchange`, which pages a multi-line reply by index. It is in v1, because CAN
  boards are already in production. It is service ID 243, in a new `punderworks.capi` block in
  PunderCAN.
- **Why:**
  - A board runs one handler for serial and CAN.
  - Paging by index keeps a board stateless between calls.
  - Discovery starts from PunderCAN's node table, so CAN needs no random delay or rounds.
- **Rejected:** a DSDL type per record. DroneCAN v0 changes a type's signature whenever a field
  changes, so every board would have to update in lockstep. Tunneled lines keep `CAPI`'s
  append-and-ignore versioning on every link.
- **Boards behind a CAN-to-serial bridge** stay serial, and the bridge wraps their lines. The
  wrapper is still to be defined.
- **Boards already in production** are unaffected: a new service changes no existing type. A board
  without the service shows as "not reporting" until its firmware adds it.

### Checksum on every reply

- **Decision:** a line can end `*HH`, a CRC-8/SMBUS. Replies always carry it, and a client drops a
  reply without a valid one. Requests may carry it, and a board ignores one that fails. Controllers
  always send it.
- **Why:** links include 9600-baud shared UARTs and bridges, where a damaged line could otherwise be
  read as a valid one. Requests may leave it off so a person can still type them into a serial
  monitor.
- **Cost:** three characters, counted in the limits.

### Servo calibration: two ends, no named positions

- **Decision:** each servo has a calibrated `closed_us` and `open_us`, which are also its travel
  limits, and a default `speed_ms`. A move targets µs or a percentage from closed to open.
- **Why:** named positions mirrored one droid's firmware, not what a client needs. A sequence
  stores percentages, so it survives recalibration and works on another droid. Two ends are what a
  client's servo page tunes.
- **Rejected:** named positions per servo, and separate travel limits besides the two ends.

### Firmware updates are flags

- `OTA` says the board can be updated over Wi-Fi, in its own way. `CANFW` says it takes firmware
  over CAN, so a client can flash it over the bus. How either update is done is not part of v1.

### Limits

- The field limits in [model.md](model.md) are set so the longest line of each kind fits, with its
  checksum ([serial.md](serial.md#worst-case-lengths)).
- There is no protocol limit on capabilities per board. A client keeps as many as it has room for.

### Rust lives in this repo

- A Rust implementation will live here, beside the C++ one, so both follow one spec and one set of
  vectors. It comes after the C++ library. DroidPowerSense adopts it later.
- **The crate:** `capabilities`, in `rust/`. It is `no_std`, uses no heap and has no dependencies,
  so it runs on DroidPowerSense's ESP32-C5 (`riscv32imac-unknown-none-elf`) and on a host alike.
  Its toolchain is pinned to the one DroidPowerSense uses.
- **Same rules, Rust shapes:** it follows the spec and passes the same vectors as the C++ library,
  but it isn't a line-for-line port. A request or reply body is an enum with one variant per kind
  of line, where C++ uses a flat struct with `has…` flags, so a value that can't go on the wire
  can't be built. Text fields borrow from the line, like C++'s spans.
- **Order:** the line codec first, then the board side (DroidPowerSense is a board). A Rust client
  waits until a Rust controller needs one.
- **The language-neutral definition is still the docs and the vectors.** Both implementations keep
  their own copies of the limits and names. The vectors catch a copy that drifts.

### Boards declare their command prefixes

- **Decision:** discovery has a `PREFIX` line for each command prefix the board acts on, after the
  `CAP` lines: `CAPI,<board>,CAPS,PREFIX,<prefix>`. Up to 8, each 1–8 printable characters with
  no comma or space. A client routes a command line to the board with the longest matching
  prefix.
- **Why:** a controller such as Amidala kept a hand-made table from prefix to board. The CMD list
  can't replace it: many commands carry a value, and users type commands by hand, so exact
  matching against CMD records misses both.
- **Why a line kind, not fields on `CAP,CMD`:** a board may take command lines without a CMD list,
  a prefix is about the board, not one capability, and appending a variable list to `CAP` would
  stop `CAP` from ever gaining another field. A reader that predates `PREFIX` skips the lines and
  still finds `END`.
- **Why no spaces:** a prefix with a space at either end would be invisible on a screen, and the
  C++ library takes a board's prefixes as one space-separated string.

### A `stopped` error reason

- **Decision:** a board refuses Move and Home with `stopped` while its own stop or emergency stop
  holds motion. Added after protocol 1's first release, as a compatible change.
- **Why:** no reason fit. `readonly` says a setting can't change, and `managed` says the board
  owns the servo for good, so a client would show the wrong cause. A stop is temporary, and
  released on the board, so a client should report it rather than retry. Readers that predate it
  keep an unknown reason's name, so a board can send it to any client.

### Pinging a known board, and spotting a reflash

- **Decision:** a client that remembers its boards pings each with `CAPI,<board>,WHO?,<nonce>`
  instead of running the roll call again. `HERE` carries `firmware`, `firmware_date` and
  `config_rev`, and the discovery header carries all three.
- **Why:** a client such as Amidala registers boards once, from a network page, and then only
  checks that they're still there. The firmware fields let one ping show that a board was
  reflashed, so the client re-reads its commands and servos only then.
- **`firmware` is opaque and should change on every build** (version plus commit hash, plus a
  per-build suffix for a dirty tree). A version and a date alone repeat when a developer rebuilds
  twice in a day. Clients compare it exactly, never as semver. Its limit grew from 12 to 32
  characters to hold that.
- **`config_rev`** catches settings that change without a reflash, from another client, a RESET or
  the board's own web page. It is optional, and must not repeat across a reboot, so a board that
  can't store it starts at a random value.
- **Rejected:** re-reading whenever `dirty` is set. It means "changed and not saved", not "changed
  since you last read".
- **Backstop:** clients should offer a manual re-read.
- **Cost:** `HERE` grows to at most 108 characters, still one line.

### Simultaneous masked moves (`MOVES`) and easing tokens

- **Decision:** `SERVO` v1 gains a `MOVES` verb (`CAPI,<b>,SERVO,MOVES,<hexmask>,<target>[,<ms>[,<ease>]]`)
  and an optional trailing `<ease>` token (`L`, `I`, `O`, `IO`, `B`) on both `MOVE` and `MOVES`.
  Both are compatible changes: protocol and `SERVO` stay at version 1.
- **Why:** multi-panel effects (such as dome openings or wiggles) need multiple servos to start in
  one pass with zero skew and a single acknowledgement instead of N serial `MOVE` round trips.
  Optional board-side easing lets boards that support curves run smooth transitions from one
  command; boards with constant-speed drivers accept non-linear tokens and execute them linearly.
- **Defaults:** `<ease>` defaults to `L` (linear) when omitted or empty, and formatters omit
  trailing `,L` so existing `MOVE` lines stay unchanged.
- **Cost:** worst-case `MOVE` grows from 41 to 44 chars and worst-case `MOVES` is 50 chars
  (`49` with `100%`), both within the 63-character request limit.

### Portable `BoardLink` and header-only WCB adapter

- **Decision:** the portable core provides `BoardLink` / `BoardLinkSink` in C++
  (`src/capabilities/board_link.h`) and Rust (`rust/src/link.rs`), and ESP32/Arduino sketches that
  use `WCB_Client` can include the header-only `src/capabilities/wcb/board_link.h` adapter (like
  `src/capabilities/pundercan/exchange.h`, not pulled in by `CapabilitiesAPI.h`).
- **Why:** multiple ESP32 boards (`Body Controller`, `RGB-DPL-Firmware`, `R2UppitySpinner_ALT`)
  each carried near-identical copies of active-path tracking, roll-call delay scheduling, and
  on-demand paced multi-line reply state. Keeping that logic in the portable core lets every board
  reuse one tested implementation and keeps the WCB adapter thin.

### Board-level control (`SYS` v1), `CMD` extensions, and `PREFIX` expansion

- **Decision:**
  - Add `SYS` v1 (`CAP,SYS,1`) with `STOP` (unicast or silent broadcast `CAPI,*,SYS,STOP`), `SAVE`,
    `RESET`, and `REBOOT`, plus `interlock` in `ErrorReason`.
  - Extend `CMD` v1 compatibly with optional trailing `group` and `flags` (`A`/`D`/`T`) on `CMD,REC`
    and optional `CMD,ARG` parameter descriptor lines for `{name}` templates.
  - Expand `CAPS,PREFIX` to up to 16 entries of up to 16 characters with optional trailing flags
    (`I` case-insensitive, `W` whole-word boundary).
- **Why:** boards without `SERVO` (such as periscopes and LED panel controllers) still need
  standard emergency stop, save, reset, and reboot verbs; pickers with 40–60 commands need
  categories, admin/destructive flags, and typed template arguments; and bare-word commands need
  whole-word/case-insensitive prefix matching without synthetic prefixes.
- **Compatibility:** all additions are compatible with protocol 1 and `CMD` 1. Formatters omit
  empty trailing fields so existing lines stay unchanged.

### Lighting zones (`LIGHT` v1)

- **Decision:** add `LIGHT` v1 (`CAP,LIGHT,1,<count>`) with indexed zones supporting power/blackout
  (`POWER`), brightness (`BRIGHT`), RGB color (`COLOR`), and discrete/random modes (`MODE`, `MODES?`).
- **Why:** both multi-zone RGB LED panel controllers (e.g. Data Panel / CBI) and discrete mode light
  kits (e.g. periscope ABC parallel modes) fit one compact capability, giving controllers native
  sliders, color pickers, blackout toggles, and mode pickers without overloading `CMD`. Keeping mode
  labels behind `MODES?,<n>` keeps `LIGHT,LIST?` fast on low-bandwidth links.

### Non-servo actuators (`AXIS` v1)

- **Decision:** add `AXIS` v1 (`CAP,AXIS,1,<count>`) for encoder-tracked motors, lifters, and
  continuous rotary axes with signed `min`/`max`/`pos` bounds, units (`pct`/`deg`/`mm`/`steps`),
  capability flags (`H`/`R`/`V`/`W`/`M`), and `MOVE`, `REL`, `VEL`, `HOME`, and `STOP` verbs.
- **Why:** `SERVO` assumes microsecond pulse endpoints (`closed_us`/`open_us`), which cannot
  represent encoder-tracked DC motors, continuous 360° spin, relative degree moves, or unhomed
  states. Keeping `AXIS` separate preserves `SERVO` simplicity and lets boards with interlocks
  return `interlock` on unsafe moves.

### Telemetry (`TELEM` v1) and remote config (`PARAM` v1)

- **Decision:** add `TELEM` v1 (`CAP,TELEM,1,<count>`) for read-only live sensors, switches, and
  fault/warning flags with a compact `POLL?`/`VAL` path, and `PARAM` v1 (`CAP,PARAM,1,<count>`)
  for generic typed config/calibration (`int`, `bool`, `enum`, `str`) with `OPTS?`, `SET`, `SAVE`,
  and `RESET`.
- **Why:** boards need a standard way to expose live status (battery voltage, limit switches,
  faults, active modes) and generic settings (gear ratios, thresholds, polarities, expert mode)
  without baking board-specific fields or interactive wizard state machines into the protocol.
  Keeping `PARAM` option strings behind `OPTS?,<n>` and `TELEM` polling behind `POLL?` keeps
  lines compact on low-bandwidth serial/mesh links.

### Wi-Fi AP status and runtime control (`WIFIAP` v2)

- **Decision:** keep `WIFIAP` v1 (`CAP,WIFIAP,1`) as a flag-only declaration for existing boards,
  and report `CAP,WIFIAP,2` when a board attaches a `WifiApHandler` providing `STATUS?`, `ON`, and
  `OFF` (suppressing the v1 flag line so `WIFIAP` is never listed twice).
- **Why:** controllers such as Amidala's Network page need to tell at discovery time whether a
  board merely advertises Wi-Fi AP capability or supports querying `state`/`ssid`/`ip` and toggling
  the SoftAP to reduce 2.4 GHz RF noise. Terminating `STATUS?` with `END` fits `CapiClient`'s
  existing completion rules without adding another single-line special case besides `WHO?`/`HERE`.
- **Runtime-only:** `ON` and `OFF` change only the live SoftAP state with no auto-off timer, do not
  persist to flash or alter the board's boot default, and do not bump `config_rev` or set `dirty`.
  Boards that only expose read-only status refuse `ON`/`OFF` with `readonly`.

### How the definition is written

- **The definition:** a prose spec ([model.md](model.md), [serial.md](serial.md)) and shared test
  vectors ([`vectors/serial.jsonl`](../vectors/serial.jsonl)).
- **No generated code:** for line-oriented text, a hand-written parser per language, checked
  against the same vectors, is simpler than generating one.
- **CAN:** the Exchange service's DSDL lives in PunderCAN, which generates its code.
- **Vector checks:** `scripts/check_vectors.py` checks every vector's form, length and checksum in
  CI.

### Versioning

- **What's versioned:** the protocol and each capability, each with one integer.
- **When it changes:** a version goes up only for a breaking change.
- **Compatible changes:** append fields or add record kinds, and readers ignore what they don't
  know. That lets mismatched boards and clients degrade gracefully instead of refusing each other.
- **In C++:** `kProtocolVersion` is the protocol version the library speaks. The scaffold's
  major/minor `SchemaVersion` is gone.

## Open questions

None. The wrapper a CAN-to-serial bridge uses is to be defined when such a bridge is built.
