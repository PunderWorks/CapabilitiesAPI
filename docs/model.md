# Capabilities data model

This is the language-neutral definition of what a board reports and what can be asked of it. It
says nothing about bytes. An encoding maps it onto a link:

| Encoding | Status | Where |
|---|---|---|
| Serial text lines (`CAPI,...`) | v1 | [serial.md](serial.md) |
| CAN (DroneCAN) | v1 | The same lines, carried by the PunderCAN service `punderworks.capi.Exchange`. See [serial.md](serial.md#can) |

A board behind a CAN-to-serial bridge speaks the serial lines. The bridge carries them in its own
wrapper, which is still to be defined.

This is a generic API. Nothing here assumes a particular droid, board, client or wiring: any
board can report its capabilities, and any controller can be the client.
[boards.md](boards.md) has the requirements every board, bridge and client meets.

Field names here (`snake_case`) are the names every implementation and the test vectors use.

## Versions

- **Protocol version:** one integer for the envelope and the discovery records. It is 1 for this
  spec.
- **Capability version:** one integer per capability, reported in discovery.
- A version goes up only for a breaking change, one an existing reader would misread.
- A compatible change appends fields to the end of a record, or adds a record kind, a verb, an
  error reason, a state or a flag letter. Readers ignore what they don't know, so an older reader
  still uses the parts it understands.
- A reader skips a capability whose version it doesn't support. It treats a board whose protocol
  version it doesn't support as "not reporting".

## Board

Discovery returns one board description. The roll call and a ping return part of it: `board`,
`protocol`, `name`, `firmware`, `firmware_date` and `config_rev`.

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `board` | id | 1–6 chars, `A-Z0-9` | Which board this is. See [Board id](#board-id) |
| `protocol` | integer | 1–255 | Protocol version |
| `board_type` | text | 1–16 chars | The MCU or module, e.g. `ESP32-C3`, `ATmega328P` |
| `firmware` | text | 1–32 chars, not `,` | Which build of the firmware this is. Opaque: see [Firmware and config changes](#firmware-and-config-changes) |
| `firmware_date` | date, optional | `YYYY-MM-DD` | When that firmware was built, e.g. `2026-12-01`, set at build time. Empty if the board doesn't know. A reader treats any other form as empty |
| `config_rev` | integer, optional | 0–65535 | Changes whenever a setting that discovery or a `LIST?` shows changes. Empty if the board doesn't track it. See below |
| `dirty` | bool | | True while settings have been changed with SET but not saved |
| `name` | text | 1–24 chars | A name for people, e.g. `Board A` |
| `description` | free text | 0–128 chars | What the board does. Optional |
| `capabilities` | list of capability | no protocol limit | What the board supports. A client keeps as many as it has room for |
| `command_prefixes` | list of text + optional flags | 0–16 entries, each 1–16 printable chars, not `,` or space | The starts of the command lines the board acts on, e.g. `DM:` or `#AP`, with optional flags (`I` case-insensitive, `W` whole-word/token boundary; unknown flags ignored). See [Command prefixes](#command-prefixes) |

### Firmware and config changes

A client that stores what a board reported uses these fields to tell when to read it again.

- **`firmware` is opaque.** A client compares it as an exact string, and never parses it, as
  semver or otherwise.
- **It should change on every build.** For a board built from git, the recommended form is the
  version, `+g` and the commit's short hash, e.g. `2.0.0+g3d811a2`. A build from a tree with
  uncommitted changes adds a suffix that differs on every build, such as `.dirty.` and the build
  time: `2.0.0+g3d811a2.dirty.1715`. `-dirty` alone would repeat across rebuilds.
- **`config_rev`** counts changes to settings, which happen without a reflash: a SET or RESET from
  any client, or the board's own web page or menu.
  - It changes whenever anything discovery or a `LIST?` reports changes, except servo `state` and
    the `dirty` flag.
  - It wraps from 65535 to 0.
  - It must not repeat a recent value across a reboot. A board that can't keep it in storage
    starts it at a random value at boot.
- **Fallback:** a client should still offer a manual re-read, for boards that leave `config_rev`
  empty or build `firmware` without a per-build id.

### Command prefixes

A board lists the command prefixes it acts on, so a controller can route a command line to the
right board without a table kept by hand. They cover commands typed by hand and commands with a
value (`DM:PIEPCT50`), which the CMD list can't, since it lists each command exactly.

- **Optional:** a board that takes no command lines lists none.
- **Matching:** a prefix matches a command line that starts with it, case-sensitively.
- **Routing (recommended for clients):** send a command line to the board whose prefix is the
  longest match, among the boards the client knows, on that board's link.
- **Clashes:** when two boards list the same prefix, the user has to sort it out. A client warns,
  and doesn't route by that prefix until then.
- **Changes:** prefixes are part of what discovery reports, so a change to them changes
  `config_rev`, or comes with a reflash.

### Board id

- **Who sets it:** the firmware that implements this API defines the board's id. A board may let
  its owner change it.
- **Uniqueness:**
  - An id must be unique among the boards one client can reach. Keeping it that way is the job of
    the firmware authors and the owner.
  - A client that sees the same id twice logs an error and leaves that id alone until it's fixed.
- **How a client finds it:** the roll call returns it, so the client doesn't need to know it in
  advance.

Each **capability** entry:

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `name` | name | 1–8 chars, `A-Z0-9` | From the capability list below |
| `version` | integer | 1–255 | Capability version |
| `count` | integer, optional | 0–254 | How many items it has, for capabilities that have items |

### Capabilities

| Name | Version | Items | Meaning |
|---|---|---|---|
| `SERVO` | 1 | servos | Lists servos and lets a client move and configure them. [Below](#servo). |
| `CMD` | 1 | commands | Lists the serial commands the board accepts. [Below](#cmd). |
| `SYS` | 1 | none | Board-level control: emergency stop (`STOP`), `SAVE`, `RESET`, `REBOOT`. [Below](#sys). |
| `LIGHT` | 1 | light zones | Lists lighting zones and controls power/blackout, brightness, RGB color, and modes. [Below](#light). |
| `AXIS` | 1 | axes | Lists motor/lifter/rotary axes with position, limits, velocity, homing, and stop controls. [Below](#axis). |
| `TELEM` | 1 | channels | Read-only live status, inputs, sensors, and fault indicators. [Below](#telem). |
| `PARAM` | 1 | parameters | Generic typed remote configuration and calibration parameters. [Below](#param). |
| `OTA` | 1 | none | Flag: the board can be updated over Wi-Fi, in its own way. How is not specified |
| `CANFW` | 1 | none | Flag: the board takes firmware over CAN, so a client can flash it over the bus |
| `WIFIAP` | 1 / 2 | none | v1 flag-only: the board can run a Wi-Fi access point. v2 adds live status (`STATUS?`) and runtime `ON`/`OFF` control. [Below](#wifiap). |

A new capability gets a row here in the PR that adds it.

## SERVO

### Servo

Index `n` is 0-based and stable: the board's list order, which doesn't change at run time.

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `n` | integer | 0–254 | Index |
| `channel` | text | 1–6 chars, `A-Za-z0-9` | The hardware channel, for people only: `M0` Maestro channel 0, `P13` PCA9685 channel 13, `D9` Arduino pin 9 |
| `group` | path | 0–28 chars, `A-Za-z0-9 _-` and `/` between parts | Where it is, e.g. `Head/Panels`, `Body/Doors` |
| `legacy_mask` | integer | 0–FFFFFFFF, written in hex | Board-specific bits that map the servo onto the board's older commands (for example, the group bits behind a Marcduino `:OPnn`). 0 if none |
| `flags` | set of letters | `A-Z`, each at most once | See below |
| `closed_us` | integer | 0–65535 | The calibrated closed end, µs. It is 0 %, and a travel limit |
| `open_us` | integer | 0–65535 | The calibrated open end, µs. It is 100 %, and a travel limit. It may be lower than `closed_us` |
| `speed_ms` | integer | 0–65535 | The default speed: the time a full closed-to-open move takes. 0 means as fast as possible |
| `accel` | integer, optional | 0–255 | Acceleration, on the Pololu Maestro's scale: 0 means unlimited, and 1–255 run from gentlest to steepest. A board with another driver converts it. Absent means the board's default, or the board has no acceleration control |
| `state` | enum | `idle`, `moving`, `held`, `fault` | See below |
| `label` | text | 0–24 chars, not `,` `;` `=` `@` `*` | A name for people |

**Flags:**
- `M` (managed): the board drives this servo itself (for example a holoprojector the board
  animates). It is listed, but MOVE, SET and HOME don't touch it, and a request that would gets
  `managed`.
- `P` (panel): the servo opens and closes a panel.
- Readers ignore flag letters they don't know.

**States:**
- `idle`: no pulse.
- `moving`: on its way to a target.
- `held`: pulse on, at its target.
- `fault`: the board knows the servo isn't following, for example after a driver error or a
  brownout.
- A reader treats a state it doesn't know as unknown.

**Calibration:**
- Each servo has two calibrated ends, `closed_us` and `open_us`, and nothing moves past them.
- 0 % is closed and 100 % is open. Closed can be the larger number, for a servo mounted the
  other way round.
- There are no named positions. A sequence stores percentages, so it survives recalibration and
  works on another droid.

**Speed:** a move runs at a constant rate, so moving by Δus takes
`|Δus| / |open_us − closed_us| × speed_ms`. Each board converts this to its own units. For
example, a Maestro speed is `|open_us − closed_us| × 1000 / speed_ms / 25`.

### Operations

| Operation | Effect |
|---|---|
| List | Every servo, or servo `n` |
| Set `closed_us`, `open_us`, `speed_ms`, `accel` | Changes the live value |
| Set `label`, `group` | Changes the live value. Optional: a board may refuse (`readonly`) |
| Save | Writes every live setting to the board's storage, and clears `dirty` |
| Reset `n` or all | Restores the firmware defaults, live. Sets `dirty` |
| Move `n` to a target | The target is a pulse width in µs between the two ends, or a percentage from closed (0 %) to open (100 %). An optional `ms` overrides `speed_ms` for this move, and an optional `easing` selects the easing curve (default `L`, linear) |
| Moves `mask` to a target | Moves every servo whose bit is set in `mask` (non-zero 32-bit bitmask, bit `i` = servo index `i`, indices `0..31`) to the same pulse width in µs or percentage target, with optional `ms` and optional `easing` |
| Home | Moves every servo that isn't managed to closed (0 %) |
| Relax `n` or all | Stops the pulse. The state becomes `idle` |

**Easing:** an optional trailing token on `MOVE` and `MOVES` (default `L` when omitted or empty):

| Token | Meaning |
|---|---|
| `L` | Linear (default) |
| `I` | Quadratic ease-in |
| `O` | Quadratic ease-out |
| `IO` | Quadratic ease-in-out |
| `B` | Bounce ease-out |

Boards without hardware easing support (for example constant-speed controllers such as a Pololu Maestro) accept non-linear easing tokens and execute the move linearly rather than returning an error.

**Rules:**
- SET changes only the live value, and Save writes it to storage. A client previews with Move and
  sends one Set when the user is done, never a Set on every slider step.
- Any Set may be refused with `readonly`, for example on a board with no room to store it.
- No move goes past `closed_us` or `open_us`. A µs target outside them gets `range`.
- For `MOVES`, the board validates every targeted servo before moving any of them: a set bit
  `>= servoCount` gets `index`, any targeted managed (`M`) servo gets `managed`, a µs target
  outside `[closed_us, open_us]` for any targeted servo gets `range`, and a board whose stop holds
  motion refuses with `stopped`. For a percentage `MOVES`, each servo converts the percentage
  against its own `closed_us` and `open_us`.
- The newest command wins. A Move or Moves interrupts a sequence the board is running, and a board
  never answers "busy".
- While the board's own stop or emergency stop holds motion, it refuses Move, Moves and Home with
  `stopped`. The refusal lasts until the stop is released on the board, so a client reports it
  rather than retrying. Relax and every Set still work. `stopped` is not `managed`: a managed
  servo is never moved by a client, while a stopped one moves again once the stop is released.
- For a panel (flag `P`), a Move to 0 % or 100 % runs the board's own close or open action, with
  its lights and state. Any other Move only moves the servo.
- A reported position is the last one commanded, never a reading from the servo.

**Errors** (any operation, any capability):

| Reason | Meaning |
|---|---|
| `unknown` | The capability, verb or SET field isn't supported |
| `syntax` | The request is malformed: a missing field, or a number that isn't one |
| `index` | No such `n` |
| `range` | A value is out of its limits, or a text field has a character it can't contain |
| `managed` | The servo is managed by the board |
| `readonly` | The board doesn't allow this to be changed |
| `storage` | Saving to storage failed |
| `stopped` | The board's own stop or emergency stop is holding motion |
| `interlock` | A safety interlock prevented the action, e.g. lowering while rotary is not homed |

## CMD

The serial commands the board accepts, for a client's command picker.

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `n` | integer | 0–254 | Index, stable |
| `command` | text | 1–63 chars, printable ASCII, not `,` | The command exactly as it is sent (or a template with `{name}` placeholders), e.g. `:OP01` or `:PP{height}` |
| `duration_ms` | integer, optional | 0–65535 | How long the command runs, if known |
| `description` | free text | 0–128 chars | What it does |
| `group` | path, optional | 0–28 chars, `A-Za-z0-9 _-` and `/` between parts | Category in the command picker, same rules as servo `group` |
| `flags` | set of letters, optional | `A-Z`, each at most once | `A` admin/config, `D` destructive/confirm, `T` template. Unknown flags ignored |
| `args` | list of arg, optional | 0–254 per command | Parameter descriptors for template commands |

Each **arg** entry (for parameterized templates):

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `a` | integer | 0–254 | Argument index within command `n` |
| `name` | key | 1–16 chars, `A-Za-z0-9_-` | Matches `{name}` in `command` |
| `type` | enum | `int`, `bool`, `enum`, `rgb`, `str` | Parameter type. An unknown type reads as `unknown` |
| `flags` | set of letters | `A-Z`, each at most once | `O` optional. Unknown flags ignored |
| `min` | signed int32, optional | −2147483648..2147483647 | Minimum value (for `int`) |
| `max` | signed int32, optional | −2147483648..2147483647 | Maximum value (for `int`) |
| `default` | text | 0–24 printable chars, not `,` | Default value text |
| `detail` | text | 0–48 printable chars, not `,` | `\|`-separated choices for `enum`, or unit for `int` |

Operations: List every command, or command `n`.

## SYS

Board-level control outside any specific hardware capability.

| Operation | Effect |
|---|---|
| `STOP` | Triggers a board-level emergency stop. May be sent unicast (`CAPI,<b>,SYS,STOP`) or as a silent broadcast (`CAPI,*,SYS,STOP`, which never replies) |
| `SAVE` | Saves live board settings to persistent storage and clears `dirty` |
| `RESET` | Restores board defaults live, bumps `config_rev`, and sets `dirty` |
| `REBOOT` | Replies `OK` then reboots the board |

Unsupported verbs return `unknown`.

## LIGHT

Lighting zones: multi-zone RGB/brightness/blackout panels and discrete mode light kits.

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `n` | integer | 0–254 | Zone index, stable |
| `group` | path | 0–28 chars, `A-Za-z0-9 _-` and `/` between parts | Where it is, e.g. `Head/Periscope`, `Body/DataPanel` |
| `flags` | set of letters | `A-Z`, each at most once | `P` power/blackout, `B` brightness 0–100, `C` RGB color, `M` modes, `R` random mode. Unknown flags ignored |
| `state` | enum | `off`, `on`, `fault` | Unknown state reads as `unknown` |
| `brightness` | integer, optional | 0–100 | Current brightness percentage |
| `color` | rgb, optional | 6 uppercase hex digits `RRGGBB` | Current RGB color |
| `mode` | integer, optional | 0–254 | Active mode index |
| `mode_count` | integer | 0–254 | How many named modes the zone has |
| `label` | text | 0–24 chars, not `,` `;` `=` `@` `*` | A name for people |

Each **mode** entry (`MODES?`):

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `n` | integer | 0–254 | Zone index |
| `m` | integer | 0–254 | Mode index |
| `label` | text | 1–24 chars, not `,` `;` `=` `@` `*` | Mode name for people |

| Operation | Effect |
|---|---|
| `LIST?` | Every light zone, or zone `n` |
| `MODES?` | Named modes for zone `n` |
| `POWER` | Set power/blackout (`0` off, `1` on) for zone `n` or `*` |
| `BRIGHT` | Set brightness (`0–100`) for zone `n` or `*` |
| `COLOR` | Set RGB color (`RRGGBB`) for zone `n` or `*` |
| `MODE` | Set active mode `m` (validated `< mode_count`, else `range`) or `R` (random; requires flag `R`, else `unknown`) for zone `n` |

Light controls are live runtime changes and do not bump `config_rev` or set `dirty`.

## AXIS

Encoder-tracked motors, lifters, rotary turrets, and other non-RC-pulse actuators.

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `n` | integer | 0–254 | Axis index, stable |
| `group` | path | 0–28 chars, `A-Za-z0-9 _-` and `/` between parts | Where it is, e.g. `Head/Periscope` |
| `flags` | set of letters | `A-Z`, each at most once | `H` homeable, `R` relative moves (`REL`), `V` velocity/continuous spin (`VEL`), `W` wraps modulo `max`, `M` managed by board. Unknown flags ignored |
| `unit` | enum | `pct`, `deg`, `mm`, `steps` | Position/move unit. Unknown unit reads as `unknown` |
| `min` | signed int32 | −2147483648..2147483647 | Minimum absolute target (`min <= max`) |
| `max` | signed int32 | −2147483648..2147483647 | Maximum absolute target (`min <= max`) |
| `pos` | signed int32, optional | −2147483648..2147483647 | Last known/commanded position, or empty if unknown/unhomed |
| `state` | enum | `idle`, `moving`, `homing`, `spinning`, `held`, `fault`, `unhomed` | Unknown state reads as `unknown` |
| `label` | text | 0–24 chars, not `,` `;` `=` `@` `*` | A name for people |

| Operation | Effect |
|---|---|
| `LIST?` | Every axis, or axis `n` |
| `MOVE` | Move axis `n` to signed absolute `target` (validated within `[min, max]`, else `range`) with optional `speed` (`0–100`). Refused with `managed` if flag `M` is set |
| `REL` | Move axis `n` by signed `delta` (requires flag `R`, else `unknown`; refused with `managed` if flag `M` is set) with optional `speed` (`0–100`) |
| `VEL` | Set continuous velocity `speed` (`-100..100`, requires flag `V`, else `unknown`; refused with `managed` if flag `M` is set) |
| `HOME` | Home axis `n` (requires flag `H`, else `unknown`; refused with `managed` if flag `M` is set) or `*` (every homeable non-managed axis) |
| `STOP` | Stop axis `n` or `*` (always allowed, even on managed axes) |

Axis controls are live runtime changes and do not bump `config_rev` or set `dirty`. Boards may refuse unsafe moves with `interlock` (for example lowering while a rotary axis is not homed) or `stopped` while an emergency stop is active.

## TELEM

Read-only live telemetry channels, sensor readings, switch inputs, and fault/warning flags.

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `n` | integer | 0–254 | Channel index, stable |
| `group` | path | 0–28 chars, `A-Za-z0-9 _-` and `/` between parts | Category, e.g. `Power`, `Head/Switches` |
| `key` | key | 1–16 chars, `A-Za-z0-9_-` | Stable machine key, e.g. `batt_v`, `limit_top` |
| `type` | enum | `int`, `dec`, `bool`, `str` | Value type hint. Unknown type reads as `unknown` |
| `unit` | text | 0–8 printable chars, not `,` | Display unit, e.g. `V`, `%`, `deg`, `C` |
| `flags` | set of letters | `A-Z`, each at most once | `F` fault active, `W` warning active. Unknown flags ignored |
| `value` | text | 0–24 printable chars, not `,` | Current formatted value |
| `label` | text | 0–24 chars, not `,` `;` `=` `@` `*` | A name for people |

| Operation | Effect |
|---|---|
| `LIST?` | Every channel with full metadata and current value, or channel `n` |
| `POLL?` | Compact `VAL` line (`n`, `flags`, `value`) for every channel, or channel `n` |

Telemetry is read-only and never changes `config_rev` or `dirty`.

## PARAM

Generic typed remote configuration and calibration parameters.

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `n` | integer | 0–254 | Parameter index, stable |
| `group` | path | 0–28 chars, `A-Za-z0-9 _-` and `/` between parts | Category, e.g. `Motor`, `Safety` |
| `key` | key | 1–16 chars, `A-Za-z0-9_-` | Stable machine key, e.g. `gear_ratio`, `expert` |
| `type` | enum | `int`, `bool`, `enum`, `str` | Parameter type. Unknown type reads as `unknown` |
| `flags` | set of letters | `A-Z`, each at most once | `R` read-only, `A` admin/expert, `B` reboot required. Unknown flags ignored |
| `min` | signed int32, optional | −2147483648..2147483647 | Minimum value (for `int`, `min <= max` when both set) |
| `max` | signed int32, optional | −2147483648..2147483647 | Maximum value (for `int`) |
| `opt_count` | integer | 0–254 | How many allowed values `OPTS?` reports (for `enum`) |
| `value` | text | 0–16 printable chars, not `,` | Current value text |
| `label` | text | 0–24 chars, not `,` `;` `=` `@` `*` | A name for people |

Each **option** entry (`OPTS?`):

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `n` | integer | 0–254 | Parameter index |
| `o` | integer | 0–254 | Option index |
| `value` | text | 1–16 printable chars, not `,` | Allowed option text |

| Operation | Effect |
|---|---|
| `LIST?` | Every parameter, or parameter `n` |
| `OPTS?` | Allowed `enum` option values for parameter `n` |
| `SET` | Changes live value of parameter `n` (validated against `R` flag, type, `int` bounds, `bool` `0`/`1`, and `enum` options). Bumps `config_rev` and sets `dirty` |
| `SAVE` | Saves live parameters to persistent storage and clears `dirty` |
| `RESET` | Restores firmware defaults for parameter `n` or `*`. Bumps `config_rev` and sets `dirty` |

## WIFIAP

Reports live Wi-Fi access point status and optionally enables or disables the AP at runtime.

- **Version 1 (`CAP,WIFIAP,1`):** flag-only. The board advertises that it can run a Wi-Fi AP, and
  requests to `WIFIAP` return `unknown`.
- **Version 2 (`CAP,WIFIAP,2`):** controllable. Supports `STATUS?`, `ON`, and `OFF`. A board with a
  `WIFIAP` v2 handler reports only `CAP,WIFIAP,2`, never a duplicate `CAP,WIFIAP,1` flag line.

Status fields:

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `state` | enum | `off`, `on` | Current runtime AP state. Unknown state reads as `unknown` |
| `ssid` | text | 0–32 printable chars, not `,` | The AP network name (may be empty if off or unknown) |
| `ip` | text | 0–39 printable chars, not `,` | The AP IP address, e.g. `192.168.4.1` (empty when off or unknown) |

| Operation | Effect |
|---|---|
| `STATUS?` | Returns the AP status (`STAT`) followed by `END` |
| `ON` | Enables the SoftAP at runtime. Replies `OK` or `ERR` (e.g. `readonly`) |
| `OFF` | Disables the SoftAP at runtime. Replies `OK` or `ERR` (e.g. `readonly`) |

`ON` and `OFF` are runtime-only with no auto-off timer: they do **not** persist to flash or change
the board's boot default, and they do **not** bump `config_rev` or set `dirty`. After a reboot (for
example after a Wi-Fi firmware update), the board returns to its boot default.

## Out of scope for v1

- Maestro subroutines.
- How an OTA update or a CAN firmware update is done.
- Security or authentication on the link.
