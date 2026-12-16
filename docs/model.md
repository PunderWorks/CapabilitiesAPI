# Capabilities data model

This is the language-neutral definition of what a board reports and what can be asked of it. It
says nothing about bytes. An encoding maps it onto a link:

| Encoding | Status | Where |
|---|---|---|
| Serial text lines (`CAPI,...`) | v1, this repo | [serial.md](serial.md) |
| CAN (DroneCAN) | Later | DSDL types in [PunderCAN](https://github.com/PunderWorks/PunderCAN), which owns every PunderWorks DSDL type and ID. This repo will map the model onto them. |

A board behind a CAN-to-serial bridge can also carry the serial lines unchanged, as text. The
model allows both, and which one to use is an open question ([design.md](design.md#open-questions)).

This is a generic API. Nothing here assumes a particular droid, board, client or wiring: any
board can report its capabilities, and any controller can be the client.
[boards.md](boards.md) has the requirements every board meets, and one droid's setup as an
example.

Field names here (`snake_case`) are the names every implementation and the test vectors use.

## Versions

- **Protocol version:** one integer for the envelope and the discovery records. It is 1 for this
  spec.
- **Capability version:** one integer per capability, reported in discovery.
- A version goes up only for a breaking change, one an existing reader would misread.
- A compatible change appends fields to the end of a record, or adds a record kind, a verb, an
  error reason or a flag letter. Readers ignore what they don't know, so an older reader still
  uses the parts it understands.
- A reader skips a capability whose version it doesn't support. It treats a board whose protocol
  version it doesn't support as "not reporting".

## Board

Discovery returns one board description.

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `board` | id | 1–6 chars, `A-Z0-9` | Which board this is. See [Board id](#board-id) |
| `protocol` | integer | 1–255 | Protocol version |
| `board_type` | text | 1–16 chars | The MCU or module, e.g. `ESP32-C3`, `ATmega328P` |
| `firmware` | text | 1–12 chars | The board firmware's version, e.g. `2.0.0` |
| `dirty` | bool | | True while settings have been changed with SET but not saved |
| `name` | text | 1–24 chars | A name for people, e.g. `Body Controller` |
| `description` | free text | 0–128 chars | What the board does. Optional |
| `capabilities` | list of capability | at most 16 | What the board supports |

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
| `OTA` | 1 | none | The board can take a firmware update. How is not specified in v1. |
| `WIFIAP` | 1 | none | The board can run a Wi-Fi access point. |

A new capability gets a row here in the PR that adds it.

## SERVO

### Servo

Index `n` is 0-based and stable: the board's list order, which doesn't change at run time.

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `n` | integer | 0–254 | Index |
| `channel` | text | 1–6 chars, `A-Za-z0-9` | The hardware channel, for people only: `M0` Maestro channel 0, `P13` PCA9685 channel 13, `D9` Arduino pin 9 |
| `group` | path | 0–30 chars, `A-Za-z0-9 _-` and `/` between parts | Where it is, e.g. `Head/Panels`, `Body/Doors` |
| `legacy_mask` | integer | 0–FFFFFFFF, written in hex | Board-specific bits that map the servo onto the board's older commands (for example, the group bits behind a Marcduino `:OPnn`). 0 if none |
| `flags` | set of letters | `A-Z`, each at most once | See below |
| `min_us` | integer | 0–65535 | Lowest pulse width, µs |
| `max_us` | integer | 0–65535, ≥ `min_us` | Highest pulse width, µs |
| `accel` | integer, optional | 0–255 | Acceleration, on the Pololu Maestro's scale: 0 means unlimited, and 1–255 run from gentlest to steepest. A board with another driver converts it. Absent means the board's default, or the board has no acceleration control |
| `state` | enum | `idle`, `moving`, `held` | `idle`: no pulse. `moving`: on its way to a target. `held`: pulse on, at its target |
| `label` | text | 0–24 chars, not `,` `;` `=` `@` | A name for people |
| `positions` | list of position | at most 6 | Named positions |

**Flags:**
- `M` (managed): the board drives this servo itself (for example a holoprojector the board animates). It is listed, but MOVE,
  SET and HOME don't touch it, and a request that would gets `managed`.
- `P` (panel): the servo opens and closes a panel. A panel must have `Closed` and `Open`
  positions.
- Readers ignore flag letters they don't know.

**Position:**

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `name` | name | 1–8 chars, `A-Za-z0-9`, unique per servo | e.g. `Closed`, `Open`, `TinyOpen` |
| `us` | integer | `min_us`–`max_us` | Pulse width, µs |
| `ms` | integer | 0–65535 | Speed: the time a move across the whole `min_us`–`max_us` range would take. 0 means as fast as possible |

**Speed:** a move runs at a constant rate, so it takes `|Δus| / (max_us − min_us) × ms`. Each
board converts this to its own units. For example, a Maestro speed is
`(max_us − min_us) × 1000 / ms / 25`.

### Operations

| Operation | Effect |
|---|---|
| List | Every servo, or servo `n`, with its positions |
| Set `min_us`, `max_us`, `accel` | Changes the live value |
| Set position | Adds a named position or changes one, with its `us` and optional `ms` |
| Delete position | Removes a named position. A panel can't lose `Closed` or `Open` (`name`) |
| Set `label`, `group` | Changes the live value. Optional: a board may refuse (`readonly`) |
| Save | Writes every live setting to the board's storage, and clears `dirty` |
| Reset `n` or all | Restores the firmware defaults, live. Sets `dirty` |
| Move `n` to a target | The target is a position name, a pulse width in µs, or a percentage. A percentage runs from `Closed` (0 %) to `Open` (100 %), and needs both. An optional `ms` overrides the speed |
| Home | Moves every servo that isn't managed to `Closed`. Servos without `Closed` stay where they are |
| Relax `n` or all | Stops the pulse. The state becomes `idle` |

**Rules:**
- SET changes only the live value, and Save writes it to storage. A client previews with Move and
  sends one Set when the user is done, never a Set on every slider step.
- Any Set may be refused with `readonly`, for example a board with no room to store it.
- A board may support only a fixed set of position names. Setting any other name gets `name`.
- The newest command wins. A Move interrupts a sequence the board is running, and a board never
  answers "busy".
- A Move to a named position goes through the board's normal panel path, with its open and closed
  state and any lights. A Move to µs or a percentage only moves the servo.
- A reported position is the last one commanded, never a reading from the servo.
- The board's own sequences should use the named positions, so settings tuned from a client
  apply everywhere.

**Errors** (any operation, any capability):

| Reason | Meaning |
|---|---|
| `unknown` | The capability or verb isn't supported |
| `syntax` | The request is malformed: a missing field, or a number that isn't one |
| `index` | No such `n` |
| `range` | A value is out of its limits, or a text field has a character it can't contain |
| `name` | No such position, an invalid name, a name outside the board's fixed set, or deleting a panel's `Closed` or `Open` |
| `managed` | The servo is managed by the board |
| `readonly` | The board doesn't allow this to be changed |
| `full` | No room for another position |
| `storage` | Saving to storage failed |

## CMD

The serial commands the board accepts, for a client's command picker.

| Field | Type | Limits | Meaning |
|---|---|---|---|
| `n` | integer | 0–254 | Index, stable |
| `command` | text | 1–63 chars, printable ASCII, not `,` | The command exactly as it is sent, e.g. `:OP01` |
| `duration_ms` | integer, optional | 0–65535 | How long the command runs, if known |
| `description` | free text | 0–128 chars | What it does |

Operations: List every command, or command `n`.

## Out of scope for v1

- Maestro subroutines.
- Easing curves. A small enum may come later.
- How an OTA update is done.
