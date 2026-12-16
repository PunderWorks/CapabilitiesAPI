# Serial encoding (protocol 1)

How the [data model](model.md) travels as text lines on a serial link, a WCB serial bridge or a
WCB mesh unicast. The test vectors in [`vectors/serial.jsonl`](../vectors/serial.jsonl) are part
of this spec: every implementation must pass them.

## Lines

- **Characters:** printable ASCII only (0x20–0x7E).
- **Request terminator:** a line a client sends ends with `\r` or `\n`. Boards accept either, and
  ignore an empty line, so `\r\n` works too.
- **Reply terminator:** a line a board sends ends with `\n`, or `\r\n`. Clients accept both.
- **Lengths:** not counting the terminator, a request is at most **63** characters and a reply at
  most **179**.
  - 63 fits the 64-byte line buffers common in droid firmware, such as Marcduino-style readers.
  - 179 fits one WCB (ESP-NOW) mesh payload, so a reply can cross a mesh unchanged.
  - Every field limit in the model is set so the longest possible line fits.
- **Fields:** separated by `,`. A field may be empty. No field contains a `,`, except the text
  field of a DESC line (below).
- **Integers:** decimal without a sign or leading zeros (`0` itself is fine), except
  `legacy_mask`, which is uppercase hex without `0x`.
- **Unknown lines:** any line that doesn't start with `CAPI,` is not part of this protocol, and both
  sides ignore it. Boards print status text on the same port, and other commands share the link.

## Envelope

```
CAPI,<board>,<CAP>,<VERB or KIND>[,<fields>...]
```

| Field | Meaning |
|---|---|
| `CAPI` | The prefix, for "Capabilities API". Four letters and a comma make a clash with another firmware's commands unlikely, and it doesn't collide with the common droid command prefixes `:` `*` `@` `$` `#` `~`. A board whose own commands already start with `CAPI,` can't use this protocol on that port |
| `board` | The board's id ([model.md](model.md#board-id)). In a request, `*` means every board, and is allowed only for the roll call (`WHO?`) |
| `CAP` | The capability, e.g. `SERVO`, or `CAPS` for the roll call and discovery |
| `VERB` / `KIND` | In a request, what to do. In a reply, what kind of record the line is |

There are two exceptions, both requests: the roll call `CAPI,<board or *>,WHO?,<nonce>` and
discovery `CAPI,<board>,CAPS?`, which have no capability field. Their replies, `ERR` included, use `CAPS` as the
capability.

**Boards:**
- A board ignores a request addressed to another board id.
- A board ignores a request longer than 63 characters. It can't be sure what the request said, so
  it doesn't answer.
- A board ignores a request to `*` other than the roll call.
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
  - A late copy of an older write then undoes a newer one. For example, a late `MOVE,0,Open`
    lands after `MOVE,0,Closed`.
- A client gives up after 500 ms with no line from that board, and marks the board "not
  reporting".
- A board that never answers, such as one on a one-way wire, is "not reporting". The client keeps
  working without it.

**Replies:**
- After a board sends the first line of a reply, it keeps the rest coming. Each line follows the
  one before within 500 ms.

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
- `-` is for a request without one, or with `*`.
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
- There's no escaping. The text can't contain a line break, and is at most 128 characters.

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
CAPI,<board>,CAPS,HERE,<nonce>,<protocol>,<name>
```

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

**Clients:**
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
> CAPI,*,WHO?,7
< CAPI,BOARDB,CAPS,HERE,7,1,Board B
< CAPI,BOARDA,CAPS,HERE,7,1,Board A
```

## Discovery

Asks one board, found by the roll call, for its full description.

**Request:**
```
CAPI,<board>,CAPS?
```

**Reply, in this order:**
```
CAPI,<board>,CAPS,HDR,<protocol>,<board_type>,<firmware>,<dirty 0|1>,<name>
CAPI,<board>,CAPS,DESC,<description>                      (optional)
CAPI,<board>,CAPS,CAP,<name>,<version>[,<count>]          (one per capability)
CAPI,<board>,CAPS,END
```

**Example:**
```
> CAPI,BOARDA,CAPS?
< CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0,0,Board A
< CAPI,BOARDA,CAPS,DESC,Panels and arms, on a Maestro.
< CAPI,BOARDA,CAPS,CAP,SERVO,1,19
< CAPI,BOARDA,CAPS,CAP,CMD,1,24
< CAPI,BOARDA,CAPS,CAP,OTA,1
< CAPI,BOARDA,CAPS,END
```

## SERVO (version 1)

### Requests

| Request | Reply |
|---|---|
| `CAPI,<b>,SERVO,LIST?` | Every servo, each one's REC line followed by its POS lines, then `END` |
| `CAPI,<b>,SERVO,LIST?,<n>` | Servo `n`'s REC and POS lines, then `END`. Use this to re-read one servo, since a full list of 19 servos takes about 2 s at 9600 baud |
| `CAPI,<b>,SERVO,SET,<n>,MIN,<us>` | `OK` or `ERR` |
| `CAPI,<b>,SERVO,SET,<n>,MAX,<us>` | |
| `CAPI,<b>,SERVO,SET,<n>,ACCEL,<accel or empty>` | Empty means the board's default |
| `CAPI,<b>,SERVO,SET,<n>,POS,<name>,<us>[,<ms>]` | Without `ms`, an existing position keeps its speed, and a new one gets the board's default |
| `CAPI,<b>,SERVO,SET,<n>,DELPOS,<name>` | |
| `CAPI,<b>,SERVO,SET,<n>,LABEL,<label>` | Optional (`readonly`) |
| `CAPI,<b>,SERVO,SET,<n>,GROUP,<group>` | Optional (`readonly`) |
| `CAPI,<b>,SERVO,SAVE` | `OK,SAVE,-`, or `ERR,SAVE,-,storage` |
| `CAPI,<b>,SERVO,RESET,<n or *>` | |
| `CAPI,<b>,SERVO,MOVE,<n>,<target>[,<ms>]` | The target is a position name, a whole number of µs, or `NN%` (0–100) |
| `CAPI,<b>,SERVO,HOME` | `OK,HOME,-` |
| `CAPI,<b>,SERVO,RELAX,<n or *>` | |

For `SET`, the reply's verb is `SET` and its index is `n`.

**Telling a MOVE target apart:**
- It ends in `%`: a percentage.
- It is all digits: µs.
- Anything else: a position name. A position can't be named with digits only.

### Records

```
CAPI,<b>,SERVO,REC,<n>,<channel>,<group>,<legacy_mask>,<flags>,<min_us>,<max_us>,<accel>,<state>,<label>
CAPI,<b>,SERVO,POS,<n>,<name>,<us>,<ms>
```

- `flags` is its letters run together (`MP`), or empty.
- `accel` is empty when absent.
- Positions go on their own lines because six of them would push a REC line past 179 characters.

**Example:**
```
> CAPI,BOARDB,SERVO,LIST?,0
< CAPI,BOARDB,SERVO,REC,0,D2,Head/Panels,0,P,1100,2000,,held,Panel 1
< CAPI,BOARDB,SERVO,POS,0,Closed,1100,500
< CAPI,BOARDB,SERVO,POS,0,Open,2000,500
< CAPI,BOARDB,SERVO,POS,0,TinyOpen,1800,500
< CAPI,BOARDB,SERVO,END
> CAPI,BOARDB,SERVO,SET,0,LABEL,Panel One
< CAPI,BOARDB,SERVO,ERR,SET,0,readonly
```

## CMD (version 1)

| Request | Reply |
|---|---|
| `CAPI,<b>,CMD,LIST?` | For each command, a REC line and, if it has a description, a DESC line. Then `END` |
| `CAPI,<b>,CMD,LIST?,<n>` | The same for command `n` |

```
CAPI,<b>,CMD,REC,<n>,<duration_ms or empty>,<command>
CAPI,<b>,CMD,DESC,<n>,<description>
```

## Worst-case lengths

With every field at its limit and the longest board id (6 characters):

| Line | Length | Limit |
|---|---|---|
| `SERVO,SET,<n>,GROUP` request | 62 | 63 |
| `SERVO,SET,<n>,POS` request | 50 | 63 |
| `CAPS,HERE` reply, 4-character nonce | 55 | 179 |
| `CAPS,HDR` reply | 81 | 179 |
| `SERVO,REC` reply, with all 26 flag letters | 147 | 179 |
| `CMD,REC` reply | 93 | 179 |
| `DESC` reply with `n` | 153 | 179 |

The C++ implementation's tests check each of these against the limit.

## Test vectors

[`vectors/serial.jsonl`](../vectors/serial.jsonl) has one test case per line, as JSON:

| Key | Meaning |
|---|---|
| `dir` | `request` (client to board) or `reply` (board to client) |
| `line` | The line, without its terminator |
| `expect` | What it parses to, in the model's field names. `null` marks an optional field left empty. A MOVE `target` is `{"name": ...}`, `{"us": ...}` or `{"percent": ...}`. An `n` of `*` is the string `"*"` |
| `error` | The request is addressed to the board but can't be carried out. The board answers with `ERR`, and the expected `verb`, `n` (`null` for `-`) and `reason` are given |
| `ignore` | The receiver must ignore the line and send nothing |

- **Requests** are read by a board whose id is `BOARDA`, and which supports `SERVO` and `CMD`.
- **Replies** are read by a client.
- **Implementations:** any of them, in any language, runs every case.
