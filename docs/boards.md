# Boards and setups

The protocol is generic. Any board can answer it, and any controller can be the client. The
first section here is normative. The rest describes one real droid, as an example of how the
pieces fit, and is not part of the spec.

## Every board

- **Id:** its firmware defines its board id ([model.md](model.md#board-id)).
- **Roll call:** it answers each `WHO?` nonce with one `HERE` line, after a random 0–250 ms delay,
  on the path the request arrived on first.
- **Reply path:** it replies on the path a request arrived on.
- **Line buffer:** it reads request lines of up to 63 characters plus a terminator, so its line
  buffer is at least 64 bytes.
- **What it ignores:** lines that don't start with `QC,`, and `QC` lines addressed to another
  board id.
- **Silent boards:** a board that can't reply at all, such as one on a one-way wire, still works.
  The client shows it as "not reporting".

## Bridges between a board and the client

- **Routing:** a serial bridge, a mesh such as WCB, or a CAN-to-serial bridge must carry `QC`
  lines both ways: requests from the client to the board, and replies from the board back to the
  client's port or node.
- **Whole lines:** a bridge must forward whole lines, so replies from different boards can
  interleave without damaging one another.

## Example: Jessica's R2 (not normative)

Amidala is the client. It finds these boards with the roll call.

| Id | Board | MCU | Link to Amidala |
|---|---|---|---|
| `ASTRO` | AstroPixels (dome) | ESP32 | Serial2 to a WCB, then on to Amidala |
| `BODY` | R2D2 Body Controller | ESP32-C3 | WCB mesh unicast, both ways. Also UART0 at 9600 through a WCB |
| `DOMEC` | [R2D2 Dome Controller](https://github.com/thePunderWoman/R2D2DomeController) | ATmega328P (Pro Mini) | Its single serial port, shared with its other commands and status text |

### ASTRO

- **Servos:** on I2C, through two PCA9685s. Channels are `P1`–`P32`.
- **Link:**
  - Serial2 goes to a WCB and also carries its `BD:` lines to the Body.
  - By default it copies Marcduino input from USB and Wi-Fi onto Serial2, so ignoring `QC` lines
    addressed to other boards matters here.
- **WCB setup:** the WCB must route `QC` replies from ASTRO's port back to Amidala. It's still
  open whether WCB can route by the `QC` prefix, or forwards everything from a port.
- **Later:** ASTRO will sit behind a CAN-to-serial bridge.

### BODY

- **Link:** replies go back as a WCB mesh unicast, which is where the 179-character reply limit
  comes from.
- **Wi-Fi:** with Wi-Fi off, it can't reply over the mesh.

### DOMEC

- **Line buffer:** its current one is 32 bytes and cuts longer lines short without an error, so it
  must grow to 64 bytes.
- **Port:** commands, replies and status text all share its one serial port.
- **Servos:** 12 panel servos on pins `D2`–`D13`. All share the same compiled-in limits and
  positions.
- **Storage:** 1 KB of EEPROM. That's enough for limits, acceleration and up to six positions per
  servo, if names are stored as an index into a fixed name table.
- **What it refuses:**
  - `SET LABEL` and `SET GROUP` get `readonly`.
  - A position name outside its fixed set gets `name`.
