# Boards and bridges

The protocol is generic. Any board can answer it, and any controller can be the client. This page
says what every board and every bridge between a board and a client must do. A particular droid's
boards, ids and wiring are documented in that droid's own repos, not here.

## Every board

- **Id:** its firmware defines its board id ([model.md](model.md#board-id)).
- **Roll call and ping:** it answers each `WHO?` nonce with one `HERE` line, after a random
  0–250 ms delay, on the path the request arrived on first. The line carries its firmware version
  and build date, so a client can tell from a ping that it was reflashed.
- **Reply path:** it replies on the path a request arrived on.
- **Line buffer:** it reads request lines of up to 63 characters plus a terminator, so its line
  buffer is at least 64 bytes.
- **Checksum:** it ends every reply line with a checksum, and checks the checksum of a request
  that carries one ([serial.md](serial.md#checksum)).
- **On CAN:** it answers the PunderCAN service `punderworks.capi.Exchange` with the same lines
  ([serial.md](serial.md#can)), and answers a roll call at once, without the random delay.
- **What it ignores:**
  - lines that don't start with `CAPI,`;
  - `CAPI` lines addressed to another board id;
  - requests over 63 characters, or with a wrong checksum;
  - `CAPI` lines on any path it can't reply on.
- **Silent boards:** a board that can't reply at all, such as one on a one-way wire, still works.
  The client shows it as "not reporting".

## Boards that pass input through

- Some boards copy the commands they receive onto another link, to reach boards further along.
  Such a board passes `CAPI` lines along like any other line.
- **What that means:**
  - A `CAPI,*,WHO?` typed into that board also reaches every board behind it.
  - Each of those boards answers on its own path, which isn't necessarily the one the line was
    typed into.
  - Board ids and nonces keep this harmless.
- **When testing by hand:** look for the replies on the link the boards answer on.

## Bridges between a board and the client

- **Routing:** a serial bridge, a mesh such as WCB, or a CAN-to-serial bridge must carry `CAPI`
  lines both ways: requests from the client to the board, and replies from the board back to the
  client's port or node.
- **Unchanged:** a bridge forwards a line as it is, checksum included.
- **CAN-to-serial:** a board behind such a bridge stays serial. The bridge carries its lines in
  a wrapper of its own, which is still to be defined.
- **Whole lines:** a bridge must forward whole lines, so replies from different boards can
  interleave without damaging one another.
- **One path to a board:** if a bridge would forward a request onto several paths that reach the
  same board, for example a mesh broadcast and a serial port, do one of these:
  - set the bridge to use one path;
  - have the board listen for `CAPI` on only one path.

  Copies on two paths can arrive out of order, and a late copy of an older write undoes a newer
  one.

## Wi-Fi AP control (`WIFIAP` v2)

- **Shared Wi-Fi links (e.g. WCB ESP-NOW mesh):** `OFF` must stop only the SoftAP (`WIFI_STA`)
  rather than powering down the Wi-Fi radio completely; otherwise the board drops off the mesh and
  cannot be re-enabled remotely. `ON` must coexist on the mesh channel (`WIFI_AP_STA`).
- **Wired serial or CAN boards:** may power down the Wi-Fi radio completely on `OFF`.
- **Runtime-only:** toggling `ON`/`OFF` must not persist to flash or change the board's boot
  default, and must not bump `config_rev` or set `dirty`. After a reboot (such as after an OTA
  firmware update), the board returns to its boot default.
