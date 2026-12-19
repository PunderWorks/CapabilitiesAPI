# Line encoding (protocol 1)

How the [data model](model.md) travels as text lines on a serial link, a WCB serial bridge, a WCB
mesh unicast or, inside one service, on CAN ([below](#can)). The test vectors in [`vectors/serial.jsonl`](../vectors/serial.jsonl) are part
of this spec: every implementation must pass them.

## Lines

- **Characters:** printable ASCII only (0x20–0x7E).
- **Request terminator:** a line a client sends ends with `\r` or `\n`. Boards accept either, and
  ignore an empty line, so `\r\n` works too.
- **Reply terminator:** a line a board sends ends with `\n`, or `\r\n`. Clients accept both.
- **Lengths:** not counting the terminator, and counting the [checksum](#checksum), a request is
  at most **63** characters and a reply at most **179**.
  - 63 fits the 64-byte line buffers common in droid firmware, such as Marcduino-style readers.
  - 179 fits one WCB (ESP-NOW) mesh payload, so a reply can cross a mesh unchanged.
  - Every field limit in the model is set so the longest possible line fits.
- **Fields:** separated by `,`. A field may be empty. No field contains a `,`, except the text
  field of a DESC line (below).
- **Integers:** decimal without a sign or leading zeros (`0` itself is fine), except
  `legacy_mask` and `MOVES`'s `<hexmask>`, which are uppercase hex without `0x`, and explicitly
  signed fields (such as `CMD,ARG` `min`/`max`), which allow an optional leading `-` (never `+` or
  `-0`).
- **Unknown lines:** any line that doesn't start with `CAPI,` is not part of this protocol, and both
  sides ignore it. Boards print status text on the same port, and other commands share the link.

## Checksum

```
<line>*HH
```

- `HH` is the CRC-8/SMBUS of everything before the `*`, as two uppercase hex digits: polynomial
  0x07, initial value 0, no reflection, no final XOR. The CRC of `123456789` is `F4`.
- **Where it is:** a line carries a checksum when its third-from-last character is `*`. The
  checksum is then the line's last 3 characters.
- **Replies always carry one.** A client drops a reply line whose checksum is missing or wrong,
  as if the line were lost.
- **Requests may carry one.** A board checks it when present, and ignores a request whose checksum
  is wrong, including one with lowercase hex. A controller always sends one. A person typing into
  a serial monitor can leave it off.
- **No `*` in request fields:** in a request, `*` appears only as a whole field (the board `*` or
  the index `*`) or as the start of the checksum. No request text field may contain it, so a
  request's checksum is never ambiguous.
- **Free text in replies may contain `*`:** a reply's checksum is always its last 3 characters,
  wherever else a `*` appears.
- **Counted in the limits:** the 63 and 179 characters include the checksum.
- **On CAN** the same lines carry the same checksum, so one handler serves both links.
- `scripts/capi_checksum.py` appends a checksum to each line piped into it.
- The examples below show every line with its checksum. Field descriptions leave it out.

## Envelope

```
CAPI,<board>,<CAP>,<VERB or KIND>[,<fields>...]
```

| Field | Meaning |
|---|---|
| `CAPI` | The prefix, for "Capabilities API". Four letters and a comma make a clash with another firmware's commands unlikely, and it doesn't collide with the common droid command prefixes `:` `*` `@` `$` `#` `~`. A board whose own commands already start with `CAPI,` can't use this protocol on that port |
| `board` | The board's id ([model.md](model.md#board-id)). In a request, `*` means every board, and is allowed only for the roll call (`WHO?`) and silent broadcast emergency stop (`CAPI,*,SYS,STOP`) |
| `CAP` | The capability, e.g. `SERVO`, or `CAPS` for the roll call and discovery |
| `VERB` / `KIND` | In a request, what to do. In a reply, what kind of record the line is |

There are two exceptions, both requests: the roll call `CAPI,<board or *>,WHO?,<nonce>` and
discovery `CAPI,<board>,CAPS?`, which have no capability field. Their replies, `ERR` included, use `CAPS` as the
capability.

**Boards:**
- A board ignores a request addressed to another board id.
- A board ignores a request longer than 63 characters. It can't be sure what the request said, so
  it doesn't answer.
- A board ignores a request whose checksum is wrong, for the same reason.
- A board ignores a request to `*` other than the roll call (`WHO?`) or silent broadcast `CAPI,*,SYS,STOP`.
- A board answers every request addressed to it, and the roll call, with the reply lines below.
- A board answers a capability or verb it doesn't support with `ERR` and the reason `unknown`.
- A board sends a reply back on the path its request arrived on.
- A board must ignore `CAPI` lines that arrive on a path it can't reply on, such as a receiver that
  hands the board a line's text with no way to answer the sender. Otherwise the client waits out a
  timeout on a path that can never answer.
- A board may also choose not to read `CAPI` lines on a path it could reply on, for example its
  serial port while its mesh link is up.

**Clients:**
- A client keeps at most one request outstanding per board. A request is finished when its last
  line arrives: `END`, `OK` or `ERR`.
- A request has no id, so a reply echoes the verb and the index it answers.
- A client finds boards and their ids with the roll call, rather than knowing them in advance.
- **One path per board:** a client must send every request except `WHO?` only on the port of that
  board's latest `HERE`. Only `WHO?` goes out on every port.
  - Copies of a request on two paths can arrive out of order: a slow serial bridge can deliver a
    copy hundreds of ms late.
  - A late copy of an older write then undoes a newer one. For example, a late `MOVE,0,100%`
    lands after `MOVE,0,0%`.
- A client gives up after 500 ms with no line from that board, and marks the board "not
  reporting".
- A board that never answers, such as one on a one-way wire, is "not reporting". The client keeps
  working without it.

**Replies:**
- After a board sends the first line of a reply, it keeps the rest coming. Each line follows the
  one before within 500 ms.
- A client drops a reply line without a valid checksum. If that leaves a request unfinished, the
  request times out like any other.

**A request that arrives twice:**
- A client sends each request on one path, but a bridge may still forward it onto several paths to
  the same board, for example onto both a mesh and a serial port.
- For `WHO?`, the nonce stops the board answering twice.
- For other requests, the copies can arrive out of order and undo newer writes, as above.
  Requests carry no sequence number, because there's no room in 63 characters.
- **Prevention:**
  - A board with two paths that can both carry the same request should listen for `CAPI` on only
    one of them. For example, it can use its mesh while the mesh is up, and its serial port
    otherwise.
  - A bridge should forward a request onto only one path to a given board
    ([boards.md](boards.md#bridges-between-a-board-and-the-client)).
- The client ignores lines from a board that has no request outstanding, such as a second `OK`
  after it has matched the first.

**Collisions:**
- Only the roll call goes to every board, and its reply is a single line.
- A bridge that forwards whole lines can interleave several boards' replies without damaging
  them.
- Every reply with more than one line answers a request to one board, and the client has only
  one request outstanding per board, so those lines never interleave with another board's.

**Extending a line:** a compatible change appends fields at the end (see
[model.md](model.md#versions)). A reader ignores fields after the ones it knows, unknown reply
kinds and unknown capabilities. DESC lines can't be extended: their text runs to the end of the
line.

## Reply kinds shared by every capability

```
CAPI,<board>,<CAP>,OK,<verb>,<n or ->
CAPI,<board>,<CAP>,ERR,<verb>,<n or ->,<reason>
CAPI,<board>,<CAP>,END
```

- `n` is the index the request named.
- `-` is for a request without one, or with `*`, or one whose index wasn't a valid number.
- An index above 254 gets `index`, and one that isn't a number gets `syntax`. Both are echoed as
  `-`.
- `reason` is one of the error reasons in [model.md](model.md#servo).
- `END` closes a reply of several lines.
- An `ERR` for a malformed request echoes the verb as received, or an empty field if there was
  none.

## DESC lines

```
CAPI,<board>,<CAP>,DESC,[<n>,]<text>
```

- A DESC line carries free text, which may contain commas.
- The text is everything after the field before it, up to the end of the line.
- A DESC line can't take new fields.
- There's no escaping. The text can't contain a line break, and is at most 128 characters. It may
  contain `*`, since the checksum is always the line's last 3 characters.

## Roll call

Finds every board on a link without the client knowing any of them in advance.

**Request:**
```
CAPI,*,WHO?,<nonce>
```
- `nonce` is 1–4 characters, `A-Z0-9`. A new one is used for every round, different from the round
  before; a counter will do.
- The client sends the same nonce on every port, at the same time.
- `CAPI,<board>,WHO?,<nonce>` asks one board, to check that it's still there. It gets the same
  reply.

**Reply**, one line from every board that hears it:
```
CAPI,<board>,CAPS,HERE,<nonce>,<protocol>,<name>,<firmware>,<firmware_date>,<config_rev>
```

`firmware`, `firmware_date` and `config_rev` are the same as in the discovery header, so a ping
alone shows whether a board was reflashed or its settings changed
([model.md](model.md#firmware-and-config-changes)).

**Boards:**
- A board answers each nonce once, on the path it arrived on first. A board can receive the same
  request on two paths, for example a mesh broadcast and a bridge that also copies it to the
  board's serial port. It ignores the second copy.
  - Remembering the last nonce it answered is enough, since rounds don't overlap.
- A board waits a random 0–250 ms before it replies, chosen afresh for each nonce. Boards that
  share a medium, or a bridge with a small buffer, then rarely reply at the same moment. The wait
  can be a scheduled reply; it needn't block.
- A `WHO?` to `*` without a valid nonce is ignored. One to the board's own id without a valid
  nonce gets `CAPI,<board>,CAPS,ERR,WHO?,-,syntax`.

**Clients** (on CAN, discovery works differently: see [CAN](#can)):
- A client runs at least two rounds. In each round it sends `WHO?` on every port with one nonce,
  and listens for 750 ms: the 250 ms window plus the 500 ms reply timeout.
- It ignores a `HERE` line whose nonce isn't the current round's.
- It combines the rounds, so a reply lost in one round turns up in another. Two rounds take
  1.5 s.
- It records which port each board answered on in the latest round, and must send that board's
  later requests there only (see "One path per board" above). A board with two paths may answer
  on a different one in each round. That's not an error.

**Duplicate ids:**
- What counts as a duplicate: two `HERE` lines with the same id and the same nonce, on the same
  port or on different ones. One board answers a nonce only once, so two answers mean two boards.
- The client logs an error and doesn't send that id any request until the user fixes it.
- It does nothing else about it.

**Example:**
```
> CAPI,*,WHO?,7*62
< CAPI,BOARDB,CAPS,HERE,7,1,Board B,1.4.2,2026-11-20,*D4
< CAPI,BOARDA,CAPS,HERE,7,1,Board A,2.0.0+g3d811a2,2026-12-01,12*FD
```

### Checking a known board

A client may remember the boards it has found, for example after the user registers them, and
skip the roll call afterwards. It then pings each one.

- **Ping:** `CAPI,<board>,WHO?,<nonce>`, which gets one `HERE` line, or nothing within 500 ms.
  No answer means "not reporting".
- **Where to send it:** at startup, and whenever the board's port isn't known, a client sends the
  ping on every port, like the roll call, and records the port the `HERE` came back on. After
  that it may ping on that port only. `WHO?` is the only request allowed on every port.
- **On CAN**, the ping goes to the board's node.
- **Change check:** the client compares `firmware`, `firmware_date` and `config_rev` in the
  `HERE` with what it stored, as exact strings.
  - If `firmware` or `firmware_date` differs, the board was reflashed. The client runs discovery
    again and re-reads the capabilities it uses, since commands or servos may have changed.
  - If only `config_rev` differs, a setting changed. The client re-reads the lists it uses.
  - Otherwise it can keep what it stored.
  - The client stores the `config_rev` from the discovery header, read before the lists. A change
    made while it reads them then shows on the next ping.
- **Manual re-read:** a client should also offer the user a way to read a board again, for boards
  that leave `config_rev` empty or don't change `firmware` on every build.
- **Example**, a board whose settings changed since the client stored `config_rev` 12:
  ```
  > CAPI,BOARDA,WHO?,8*88
  < CAPI,BOARDA,CAPS,HERE,8,1,Board A,2.0.0+g3d811a2,2026-12-01,13*77
  ```

## Discovery

Asks one board, found by the roll call, for its full description: its header and which
capabilities it has, with their counts. It doesn't return any capability's records. A client reads
those separately, with that capability's own `LIST?`, when it needs them: for example
`SERVO,LIST?` for a servo page and `CMD,LIST?` for a command picker.

**Request:**
```
CAPI,<board>,CAPS?
```

**Reply, in this order:**
```
CAPI,<board>,CAPS,HDR,<protocol>,<board_type>,<firmware>,<firmware_date>,<config_rev>,<dirty 0|1>,<name>
CAPI,<board>,CAPS,DESC,<description>                      (optional)
CAPI,<board>,CAPS,CAP,<name>,<version>[,<count>]          (one per capability)
CAPI,<board>,CAPS,PREFIX,<prefix>[,<flags>]                (one per command prefix, optional)
CAPI,<board>,CAPS,END
```

`PREFIX` came after the first release of protocol 1. A reader that predates it ignores those lines,
as it does any kind it doesn't know. Up to 16 `PREFIX` lines are allowed, each 1–16 printable
characters without `,` or space, with optional uppercase flags (`I` case-insensitive, `W`
whole-word/token boundary; formatters omit empty flags).

**Example:**
```
> CAPI,BOARDA,CAPS?*EF
< CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,12,0,Board A*06
< CAPI,BOARDA,CAPS,DESC,Panels and arms, on a Maestro.*39
< CAPI,BOARDA,CAPS,CAP,SERVO,1,19*F2
< CAPI,BOARDA,CAPS,CAP,CMD,1,24*2E
< CAPI,BOARDA,CAPS,CAP,OTA,1*CC
< CAPI,BOARDA,CAPS,PREFIX,BD:*F6
< CAPI,BOARDA,CAPS,END*C4
```

## SERVO (version 1)

### Requests

| Request | Reply |
|---|---|
| `CAPI,<b>,SERVO,LIST?` | A REC line for every servo, then `END` |
| `CAPI,<b>,SERVO,LIST?,<n>` | Servo `n`'s REC line, then `END`. Use this to re-read one servo, since a full list of 19 servos takes about 1.5 s at 9600 baud |
| `CAPI,<b>,SERVO,SET,<n>,CLOSED,<us>` | `OK` or `ERR` |
| `CAPI,<b>,SERVO,SET,<n>,OPEN,<us>` | |
| `CAPI,<b>,SERVO,SET,<n>,SPEED,<ms>` | |
| `CAPI,<b>,SERVO,SET,<n>,ACCEL,<accel or empty>` | Empty means the board's default |
| `CAPI,<b>,SERVO,SET,<n>,LABEL,<label>` | Optional (`readonly`) |
| `CAPI,<b>,SERVO,SET,<n>,GROUP,<group>` | Optional (`readonly`) |
| `CAPI,<b>,SERVO,SAVE` | `OK,SAVE,-`, or `ERR,SAVE,-,storage` |
| `CAPI,<b>,SERVO,RESET,<n or *>` | |
| `CAPI,<b>,SERVO,MOVE,<n>,<target>[,<ms>[,<ease>]]` | The target is a whole number of µs, or `NN%` (0–100). `ms` overrides `speed_ms` for this move; `ease` selects the easing curve (default `L`) |
| `CAPI,<b>,SERVO,MOVES,<hexmask>,<target>[,<ms>[,<ease>]]` | Simultaneous masked move for servo bits `0..31`. Replies `OK,MOVES,-`, or `ERR,MOVES,-,<reason>` |
| `CAPI,<b>,SERVO,HOME` | `OK,HOME,-`, or `ERR,HOME,-,stopped` while the board's stop holds motion |
| `CAPI,<b>,SERVO,RELAX,<n or *>` | |

For `SET`, the reply's verb is `SET` and its index is `n`.

**A MOVE / MOVES target:**
- It ends in `%`: a percentage, 0–100. Anything above 100 gets `range`.
- It is all digits: µs. A value outside `closed_us` and `open_us` gets `range`.
- Anything else gets `syntax`.

**A MOVES `<hexmask>`:**
- 1–8 uppercase hex digits, no `0x` prefix (matching `legacy_mask`). Bit `i` selects servo index `i`
  (`0..31`).
- `0` gets `range`. Non-hex, lowercase hex, empty, or more than 8 digits gets `syntax`.

**Optional `<ms>` and `<ease>`:**
- `<ms>` is `0–65535`, and may be left empty when `<ease>` is supplied (for example
  `MOVES,F00,100%,,O`).
- `<ease>` is one of `L` (linear, default), `I` (ease-in), `O` (ease-out), `IO` (ease-in-out), or
  `B` (bounce-out). Omitted or empty defaults to `L`. Any other token gets `syntax`.
- Formatters omit trailing `,L` when easing is linear so default moves stay compact.

**MOVES validation order:**
1. If any set bit `i` in `mask` is `>= servoCount` → `ERR,MOVES,-,index`.
2. If any set bit `i` refers to a managed (`M`) servo → `ERR,MOVES,-,managed`.
3. For µs targets: if target is outside `[closed_us, open_us]` for any targeted servo → `ERR,MOVES,-,range`.
4. If the board's stop/e-stop holds motion → `ERR,MOVES,-,stopped`.

### Records

```
CAPI,<b>,SERVO,REC,<n>,<channel>,<group>,<legacy_mask>,<flags>,<closed_us>,<open_us>,<speed_ms>,<accel>,<state>,<label>
```

- `flags` is its letters run together (`MP`), or empty.
- `accel` is empty when absent.

**Example:**
```
> CAPI,BOARDB,SERVO,LIST?,0*B7
< CAPI,BOARDB,SERVO,REC,0,D2,Head/Panels,0,P,1100,2000,500,,held,Panel 1*D8
< CAPI,BOARDB,SERVO,END*C2
> CAPI,BOARDB,SERVO,MOVE,0,50%*3B
< CAPI,BOARDB,SERVO,OK,MOVE,0*EA
> CAPI,BOARDB,SERVO,SET,0,OPEN,1950*78
< CAPI,BOARDB,SERVO,OK,SET,0*49
> CAPI,BOARDB,SERVO,SET,0,LABEL,Panel One*45
< CAPI,BOARDB,SERVO,ERR,SET,0,readonly*87
```

## CMD (version 1)

| Request | Reply |
|---|---|
| `CAPI,<b>,CMD,LIST?` | For each command, a `REC` line, zero or more `ARG` lines, and if it has a description, a `DESC` line. Then `END` |
| `CAPI,<b>,CMD,LIST?,<n>` | The same for command `n` |

```
CAPI,<b>,CMD,REC,<n>,<duration_ms or empty>,<command>[,<group>[,<flags>]]
CAPI,<b>,CMD,ARG,<n>,<a>,<name>,<type>,<flags>,<min>,<max>,<default>,<detail>
CAPI,<b>,CMD,DESC,<n>,<description>
```

Formatters omit trailing empty `group` and `flags` on `CMD,REC` so existing lines stay unchanged.
`ARG` lines describe parameterized template placeholders (`{name}`) and are ignored by older
readers. `min` and `max` are optional signed 32-bit decimal integers.

## SYS (version 1)

| Request | Reply |
|---|---|
| `CAPI,<b>,SYS,STOP` | `OK,STOP,-` or `ERR,STOP,-,<reason>` |
| `CAPI,*,SYS,STOP` | None (silent broadcast; runs on every board supporting `SYS`) |
| `CAPI,<b>,SYS,SAVE` | `OK,SAVE,-` or `ERR,SAVE,-,<reason>` (clears `dirty` on success) |
| `CAPI,<b>,SYS,RESET` | `OK,RESET,-` or `ERR,RESET,-,<reason>` (bumps `config_rev` and sets `dirty` on success) |
| `CAPI,<b>,SYS,REBOOT` | `OK,REBOOT,-` or `ERR,REBOOT,-,<reason>` (reboots after replying) |

All `SYS` verbs are writes and run only at CAN `index` 0. Unsupported verbs return `unknown`.

## LIGHT (version 1)

| Request | Reply |
|---|---|
| `CAPI,<b>,LIGHT,LIST?` | A `REC` line per zone, then `END` |
| `CAPI,<b>,LIGHT,LIST?,<n>` | Zone `n`'s `REC` line, then `END` |
| `CAPI,<b>,LIGHT,MODES?,<n>` | `MODE` lines for zone `n`, then `END` |
| `CAPI,<b>,LIGHT,POWER,<n or *>,<0\|1>` | `OK` or `ERR` |
| `CAPI,<b>,LIGHT,BRIGHT,<n or *>,<0-100>` | `OK` or `ERR` |
| `CAPI,<b>,LIGHT,COLOR,<n or *>,<RRGGBB>` | `OK` or `ERR` |
| `CAPI,<b>,LIGHT,MODE,<n>,<m or R>` | `OK` or `ERR` |

```
CAPI,<b>,LIGHT,REC,<n>,<group>,<flags>,<state>,<brightness>,<color>,<mode>,<mode_count>,<label>
CAPI,<b>,LIGHT,MODE,<n>,<m>,<label>
```

`color` is always 6 uppercase hex digits (`000000`–`FFFFFF`) when present, or empty.

## AXIS (version 1)

| Request | Reply |
|---|---|
| `CAPI,<b>,AXIS,LIST?` | A `REC` line per axis, then `END` |
| `CAPI,<b>,AXIS,LIST?,<n>` | Axis `n`'s `REC` line, then `END` |
| `CAPI,<b>,AXIS,MOVE,<n>,<target>[,<speed>]` | `OK` or `ERR` (`target` signed int32 in `[min, max]`, optional `speed` `0–100`) |
| `CAPI,<b>,AXIS,REL,<n>,<delta>[,<speed>]` | `OK` or `ERR` (`delta` signed int32, optional `speed` `0–100`; requires `R`) |
| `CAPI,<b>,AXIS,VEL,<n>,<speed>` | `OK` or `ERR` (`speed` signed `-100..100`; requires `V`) |
| `CAPI,<b>,AXIS,HOME,<n or *>` | `OK` or `ERR` (single axis requires `H`) |
| `CAPI,<b>,AXIS,STOP,<n or *>` | `OK` or `ERR` |

```
CAPI,<b>,AXIS,REC,<n>,<group>,<flags>,<unit>,<min>,<max>,<pos>,<state>,<label>
```

`min`, `max`, and optional `pos` are signed 32-bit decimal integers with `min <= max`.

## TELEM (version 1)

| Request | Reply |
|---|---|
| `CAPI,<b>,TELEM,LIST?` | A `REC` line per channel, then `END` |
| `CAPI,<b>,TELEM,LIST?,<n>` | Channel `n`'s `REC` line, then `END` |
| `CAPI,<b>,TELEM,POLL?` | A compact `VAL` line per channel, then `END` |
| `CAPI,<b>,TELEM,POLL?,<n>` | Channel `n`'s `VAL` line, then `END` |

```
CAPI,<b>,TELEM,REC,<n>,<group>,<key>,<type>,<unit>,<flags>,<value>,<label>
CAPI,<b>,TELEM,VAL,<n>,<flags>,<value>
```

## PARAM (version 1)

| Request | Reply |
|---|---|
| `CAPI,<b>,PARAM,LIST?` | A `REC` line per parameter, then `END` |
| `CAPI,<b>,PARAM,LIST?,<n>` | Parameter `n`'s `REC` line, then `END` |
| `CAPI,<b>,PARAM,OPTS?,<n>` | `OPT` lines for parameter `n`, then `END` |
| `CAPI,<b>,PARAM,SET,<n>,<value>` | `OK` or `ERR` |
| `CAPI,<b>,PARAM,SAVE` | `OK,SAVE,-` or `ERR,SAVE,-,<reason>` |
| `CAPI,<b>,PARAM,RESET,<n or *>` | `OK` or `ERR` |

```
CAPI,<b>,PARAM,REC,<n>,<group>,<key>,<type>,<flags>,<min>,<max>,<opt_count>,<value>,<label>
CAPI,<b>,PARAM,OPT,<n>,<o>,<value>
```

## WIFIAP (version 2)

A flag-only board reports `CAP,WIFIAP,1` and answers every `WIFIAP` request with `ERR,...,unknown`.
A board implementing status/control reports `CAP,WIFIAP,2` (and omits `CAP,WIFIAP,1`).

| Request | Reply |
|---|---|
| `CAPI,<b>,WIFIAP,STATUS?` | `STAT` line, then `END` |
| `CAPI,<b>,WIFIAP,ON` | `OK,ON,-` or `ERR,ON,-,<reason>` |
| `CAPI,<b>,WIFIAP,OFF` | `OK,OFF,-` or `ERR,OFF,-,<reason>` |

```
CAPI,<b>,WIFIAP,STAT,<state>,<ssid>,<ip>
```

`state` is `off` or `on` (unknown reads as `unknown`). `ssid` is 0–32 printable ASCII characters
without `,`. `ip` is 0–39 printable ASCII characters without `,` (empty when off or unknown).

## Worst-case lengths

With every field at its limit, the longest board id (6 characters) and the checksum:

| Line | Length | Limit |
|---|---|---|
| `SERVO,SET,<n>,GROUP` request | 63 | 63 |
| `SERVO,SET,<n>,LABEL` request | 59 | 63 |
| `SERVO,MOVE` request, with `ms` and `ease` | 44 | 63 |
| `SERVO,MOVES` request, with `ms` and `ease` | 50 | 63 |
| `CAPS,HERE` reply, 4-character nonce | 108 | 179 |
| `CAPS,HDR` reply | 121 | 179 |
| `SERVO,REC` reply, with all 26 flag letters | 154 | 179 |
| `CMD,REC` reply, with `group` and 26 flag letters | 152 | 179 |
| `CMD,ARG` reply, with 26 flag letters, full signed bounds, default and detail | 176 | 179 |
| `LIGHT,COLOR` request | 37 | 63 |
| `LIGHT,REC` reply, with 26 flag letters | 134 | 179 |
| `LIGHT,MODE` reply | 58 | 179 |
| `AXIS,MOVE` request, with signed target and `speed` | 44 | 63 |
| `AXIS,REC` reply, with 26 flag letters and signed bounds/pos | 159 | 179 |
| `TELEM,REC` reply, with 26 flag letters | 165 | 179 |
| `TELEM,VAL` reply, with 26 flag letters | 80 | 179 |
| `PARAM,SET` request, 16-char value | 45 | 63 |
| `PARAM,REC` reply, with 26 flag letters and signed bounds | 176 | 179 |
| `PARAM,OPT` reply, 16-char value | 49 | 179 |
| `WIFIAP,STATUS?` request | 29 | 63 |
| `WIFIAP,STAT` reply, 32-char SSID and 39-char IP | 103 | 179 |
| `DESC` reply with `n` | 156 | 179 |
| `CAPS,PREFIX` reply, 16-char prefix and 26 flag letters | 70 | 179 |

The C++ implementation's tests check each of these against the limit.

## CAN

On CAN, the same lines travel inside one PunderCAN service, so a board runs one handler for serial
and CAN. PunderCAN owns every PunderWorks DSDL type and ID: the service is
`punderworks.capi.Exchange`, **service ID 243**, signature `0x09E325B64DB7F950`, in PunderCAN's
`punderworks.capi` block (messages 20740–20759, services 243–244). It is defined in PunderCAN's
`dsdl/punderworks/capi/243.Exchange.uavcan`, first released in PunderCAN v0.4.0.

```
# punderworks.capi.Exchange (service 243)
uint8 index          # which line of the reply to return; 0 runs the request
uint8[<=63] line     # a request line, checksum included
---
bool more            # true if the reply has a line after this one
void7
uint8[<=179] line    # one reply line, checksum included, or empty
```

Each array comes last, so DroneCAN v0's tail-array optimisation drops its length prefix. A full
request is then 64 bytes, and a full reply 180 bytes (26 frames).

- **Addressing:** a request goes to one node by node ID. The line still carries the board's CAPI
  id, and a board applies the same rules to it as on serial.
- **Discovery:**
  - The client starts from PunderCAN's node table (NodeStatus and GetNodeInfo), then sends
    `CAPI,*,WHO?,<nonce>` to each node directly.
  - A board answers at once. There is no random delay, and one round is enough.
  - A node without the service never answers, and the client shows it as "not reporting".
- **Paging:**
  - A reply of several lines is read one line per call: index 0, then 1, 2 and on, until `more`
    is false.
  - Index 0 carries out the request. For a later index, the board rebuilds that line of the reply
    on demand, so it keeps no state between calls.
  - Lines are built when asked for, so a `state` read on page 3 is the state at that moment.
- **Writes run once:**
  - A write (SET, SAVE, RESET, MOVE, MOVES, HOME, RELAX, STOP, REBOOT, POWER, BRIGHT, COLOR, MODE, REL, VEL, ON, OFF) always has a one-line reply (or none for broadcast `CAPI,*,SYS,STOP`), so a client never
    asks for it at a later index.
  - A board carries out a write only at index 0, and answers a write at any other index with an
    empty line, without carrying it out.
  - A client never re-sends a write, on CAN or serial.
- **No reply:** where serial would send nothing (a request the board ignores, or an index past the
  end), the board answers with an empty `line` and `more` false. The client treats an empty
  `line` as silence.
- **Timeouts:** a service call that gets no response counts as 500 ms of silence on serial. A
  client calls once (no retries), so a late answer to a write never runs it twice.
- **Frame budget:** a board must have room in its CAN transmit queue for its longest reply line.
  A 179-character line is 26 frames. A board with a small queue keeps its own lines shorter, for
  example with short labels and groups. The limit on the wire stays 179, so any line that fits on
  serial fits on CAN.
  PunderCAN's `docs/design.md` ("CAPI exchange", "TX budget") gives the queue blocks a line
  needs.
- **Helpers:** PunderCAN's `punder_can/capi_exchange.h` has a thin server and client for the
  service. This library's CAN adapter builds on them.
- **Bridged boards:** a board behind a CAN-to-serial bridge stays serial. It speaks the serial
  lines, and the bridge carries them in its own wrapper, still to be defined.

## Test vectors

[`vectors/serial.jsonl`](../vectors/serial.jsonl) has one test case per line, as JSON:

| Key | Meaning |
|---|---|
| `dir` | `request` (client to board) or `reply` (board to client) |
| `line` | The line, without its terminator. A line that should be accepted carries a valid checksum, except the requests that show a board accepting one without |
| `expect` | What it parses to, in the model's field names. `null` marks an optional field left empty. A MOVE `target` is `{"us": ...}` or `{"percent": ...}`. An `n` of `*` is the string `"*"` |
| `error` | The request is addressed to the board but can't be carried out. The board answers with `ERR`, and the expected `verb`, `n` (`null` for `-`) and `reason` are given |
| `ignore` | The receiver must ignore the line and send nothing |

- **Requests** are read by a board whose id is `BOARDA`, and which supports `SERVO` and `CMD`.
- **Replies** are read by a client.
- **Implementations:** any of them, in any language, runs every case.
- `scripts/check_vectors.py` checks the file itself: that every case is well formed, that every
  accepted line fits its limit, and that its checksum is right. CI runs it.
