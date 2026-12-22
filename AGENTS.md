# CapabilitiesAPI — Agent Notes

## Purpose

CapabilitiesAPI holds the Droid Capabilities schema and the C++ interfaces around it: how a
PunderWorks droid controller or board describes what it can do, so that every device describes
itself the same way. It is software only. There is no PCB in this repo, and no board-specific
firmware: boards pull this library in through `lib_deps` (or the Arduino IDE).

Read [docs/design.md](docs/design.md), [docs/model.md](docs/model.md) and
[docs/serial.md](docs/serial.md) before changing anything. It records the constraints and
the decisions made so far. Add to it rather than re-deciding something settled there.

## Design principles

- **One source of truth.** The schema lives here. Board repos consume this library instead of
  keeping their own copies of the types.
- **The schema is language-neutral.** Not every board is C++: some firmware is Rust (as
  DroidPowerSense already is). The schema and its rules (encoding, versioning, compatibility) are
  defined in a language-neutral form in this repo, and that definition, not the C++ code, is the
  source of truth. The C++ library is one implementation of it. Never settle a schema question in
  C++ alone: write the rule down in the docs first, so a Rust
  implementation can follow it. Prefer generating language bindings from the definition (as
  PunderCAN does from DSDL) over hand-keeping parallel copies.
- **Runs on ESP32 and classic Arduino.** The C++ library must build on the ESP32-S3, the ESP32-C3 and
  AVR boards such as the Uno. That means C++11 (avr-gcc), no STL, no exceptions and no RTTI.
  Include `<stdint.h>`-style C headers, not `<cstdint>`, since AVR has no C++ standard library.
- **Portable core.** Nothing outside `src/capabilities/arduino/` may include Arduino, ESP-IDF or
  other platform headers. Adapters there are thin, with no logic worth testing. The logic lives
  in the core, which is compiled and tested natively. The PunderCAN adapters follow the same rule
  in `src/capabilities/pundercan/`: header-only, included only by sketches that use CAN (PunderCAN
  builds at C++14), with their routing and paging in the tested `CanClientPort`.
- **No heap after init.** Storage comes from template sizes or caller-provided buffers. An Uno
  has 2 KB of RAM.
- **Generic.** Any board can answer the protocol, and any controller can be the client. Don't write
  a particular droid, board set, id or wiring into the spec, the vectors or the library. A real
  setup is documented in its own repos. Examples use placeholder ids such as `BOARDA`.
- **Compatibility is versioned.** The protocol and each capability have an integer version, bumped
  only for a breaking change. Compatible changes append fields, and readers ignore what they don't
  know ([docs/model.md](docs/model.md#versions)). Say in the PR when a change is breaking.
- **Lines have hard limits.** A request is at most 63 characters and a reply at most 179. A new or
  longer field must keep the worst-case table in [docs/serial.md](docs/serial.md) within them.
- **The vectors are part of the spec.** A change to the encoding comes with a change to
  `vectors/serial.jsonl` in the same PR.
- Prefer small, focused classes and functions with clear responsibilities.

## Other repos

The boards that will use this library live in sibling repos (Amidala, SnipsControllers and
others). Don't edit other repos from here: read them, and report what they need.

## Testing

```
pio test -e native
scripts/coverage.sh --fail-under 80
```

- All new logic gets unit tests in `test/`, on the native PlatformIO environment, with no hardware.
  Don't add test dependencies that need Arduino or physical devices.
- The native env compiles at `-std=c++11 -Wall -Wextra -Werror`, so a newer language feature or a
  warning fails the tests before it can break an AVR build.
- The native envs build with AddressSanitizer and UndefinedBehaviorSanitizer
  (`scripts/native_sanitizers.py`). A suite that dies as `ERRORED` (on Linux, `signal SIGHUP`) is
  usually a sanitizer finding: run `.pio/build/native/program` to see the report. Set
  `CAPABILITIES_NO_SANITIZERS=1` to build without them.
- GCC's UBSan (CI runs on Linux) checks a few things macOS clang's doesn't, such as `memcpy` from a
  null pointer even for 0 bytes, so a CI-only finding is possible.
- Every bug fix gets a regression test that would have caught it.
- CI fails below 80 % line coverage of `src/` (excluding `src/capabilities/arduino/`). The
  threshold catches regressions and is not a target. Don't lower it, or grow the exclusion list,
  to get a PR through.

### Rust

```
cd rust
cargo test
cargo fmt --check && cargo clippy --all-targets -- -D warnings
cargo build --target riscv32imac-unknown-none-elf
cargo llvm-cov --fail-under-lines 80
```

- The crate in `rust/` is `no_std`, with no heap and no dependencies (`serde_json` is a
  dev-dependency, for reading the vectors in tests). `rust/rust-toolchain.toml` pins the
  toolchain DroidPowerSense uses, and the no_std build proves nothing pulls in `std`.
- Clippy runs with `pedantic` warnings as errors. `tests/vectors.rs` runs every case in
  `vectors/serial.jsonl`, as the C++ `test_vectors` does.
- CI fails below 80 % line coverage of the crate, on the same terms as the C++ floor.

## CI

`.github/workflows/ci.yml`. The only required check on `main` is `CI Result`, a final job that
passes only if every other job succeeded or was skipped. Add any new job to its `needs` list, or
that job won't block merges. Pin PlatformIO platforms by exact version or release URL: unpinned
platforms share one cache slot on Jessica's machine.

The board builds compile every sketch in `examples/` for each supported target. Sketches named
`can_*` need PunderCAN and an ESP32, so they build on the ESP32 targets only, with PunderCAN pinned by
the `PUNDERCAN` variable in the workflow. When a new example exercises more of the library, add it to
those builds.

## Git workflow

**All changes go through pull requests — never push directly to `main`.** History is linear:
rebase, never merge. Land PRs with `gh pr merge --rebase`. The remote is `origin`
(`PunderWorks/CapabilitiesAPI`).

Because PRs land by rebase, `git branch -d` and `--merged` won't recognize a landed branch. Confirm
via `git log --oneline` or `gh pr view <branch> --json state`, then `git branch -D <branch>`.

## Releases

**Every release has an entry in `CHANGELOG.md`, and that entry is its release notes.** The GitHub
release page shows it. Boards pin a tag in `lib_deps`, or in a Cargo git dependency, so lead with
what a board or client must change to update (a `### Before you update` section), then additions,
then fixes. Say there when a change is breaking.

CI's `changelog` job runs on every PR (`python3 scripts/changelog.py check`). It fails if
`library.json`, `library.properties` and `rust/Cargo.toml` don't name the same version, or if that
version has no dated entry. So a version bump brings its entry in the same PR. Every entry is a
release: there's no `## Unreleased` section (the check refuses one), so the changelog only ever
lists what shipped. Whoever bumps the version writes the entry from the PRs since the last release
(`git log --oneline vX.Y.Z..HEAD`).

To cut a release:
1. Open a PR that bumps `version` in `library.json`, `library.properties` and `rust/Cargo.toml`
   (and `rust/Cargo.lock`), and adds the entry, newest first, in the form
   `## [X.Y.Z](https://github.com/PunderWorks/CapabilitiesAPI/releases/tag/vX.Y.Z) - YYYY-MM-DD`.
   Use `###` headings inside it (Before you update, Added, Changed, Fixed, ...), lead each item
   with a bold sentence, and give PR numbers.
2. Once it lands, tag and publish the release from that commit, with the notes taken from the
   changelog:
   ```
   gh release create vX.Y.Z --target main --title vX.Y.Z --notes-file <(python3 scripts/changelog.py notes X.Y.Z)
   ```
3. Fix a typo in a published release's notes in `CHANGELOG.md` too, then
   `gh release edit vX.Y.Z --notes-file <(python3 scripts/changelog.py notes X.Y.Z)`, so the file
   and the release page agree.
