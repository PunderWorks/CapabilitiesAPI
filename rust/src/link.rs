//! Portable multi-path paced responder for [`Board`] (`docs/serial.md`).
//!
//! Carries CAPI request lines from one or more transports (such as USB serial
//! and a WCB mesh) to a [`Board`], and sends reply lines back on the path each
//! request arrived on:
//! - A roll call (`WHO?`) is accepted from any path. The board answers each
//!   nonce once, and the path whose copy arrived first becomes the active
//!   path.
//! - Every other request is accepted only from the active path (or any path
//!   before the first roll call), so a late copy on another path cannot undo a
//!   newer write.
//! - A roll-call `HERE` is held back for `sink.roll_call_delay()` ms (clamped
//!   to 0-250 ms).
//! - Multi-line replies are paced by `sink.can_send()` and rebuilt on demand
//!   with [`Board::answer`], keeping only the request and line 0 buffered.
//! - [`BoardLink::path_lost`] clears the active path and drops any pending
//!   `HERE` or in-flight reply on that path.

use crate::board::{
    AxisHandler, Board, CommandHandler, LightHandler, ParamHandler, ServoHandler, SystemHandler,
    TelemHandler, WifiApHandler,
};
use crate::protocol::{Capability, MAX_HERE_LENGTH, MAX_REPLY_LENGTH, MAX_REQUEST_LENGTH, Verb};
use crate::request::ParsedRequest;

/// Sentinel indicating no active path has been selected yet.
pub const NO_PATH: u8 = 0;

/// Maximum roll-call `HERE` delay, in milliseconds (`docs/serial.md`).
pub const MAX_ROLL_CALL_DELAY_MS: u16 = 250;

/// Transport hooks used by [`BoardLink`].
pub trait BoardLinkSink {
    /// Current monotonic time, in milliseconds.
    fn now_ms(&self) -> u32;
    /// True when the link to `origin` can accept one more reply line now.
    fn can_send(&self, origin: u8) -> bool;
    /// Sends one reply line, without its terminator.
    fn send(&mut self, origin: u8, line: &[u8]);
    /// The roll-call delay in ms (clamped to [`MAX_ROLL_CALL_DELAY_MS`]).
    fn roll_call_delay(&mut self) -> u16;
    /// Maps an origin id to a non-zero path id (`0` is [`NO_PATH`]). The
    /// default treats origin `0` as serial (path `1`) and all others as mesh
    /// (path `2`).
    fn path_of(&self, origin: u8) -> u8 {
        if origin == 0 { 1 } else { 2 }
    }
}

/// Stateful multi-path paced link wrapper around [`Board`].
#[derive(Clone, Debug)]
pub struct BoardLink {
    active_path: u8,
    here: [u8; MAX_HERE_LENGTH],
    here_length: usize,
    here_origin: u8,
    here_at: u32,
    here_delay: u16,
    request: [u8; MAX_REQUEST_LENGTH],
    request_length: usize,
    reply_origin: u8,
    replying: bool,
    next_line: u8,
    first: [u8; MAX_REPLY_LENGTH],
    first_length: usize,
    first_more: bool,
}

impl Default for BoardLink {
    fn default() -> Self {
        Self::new()
    }
}

impl BoardLink {
    /// Creates a new link with no active path or pending replies.
    #[must_use]
    pub const fn new() -> Self {
        Self {
            active_path: NO_PATH,
            here: [0; MAX_HERE_LENGTH],
            here_length: 0,
            here_origin: 0,
            here_at: 0,
            here_delay: 0,
            request: [0; MAX_REQUEST_LENGTH],
            request_length: 0,
            reply_origin: 0,
            replying: false,
            next_line: 0,
            first: [0; MAX_REPLY_LENGTH],
            first_length: 0,
            first_more: false,
        }
    }

    /// True for a line starting with `CAPI,`.
    #[must_use]
    pub fn is_capi(line: &[u8]) -> bool {
        line.starts_with(b"CAPI,")
    }

    /// True if a parsed request from `origin` should be handled on the current
    /// active path. `WHO?` is always accepted so a new roll call can switch
    /// paths.
    #[must_use]
    pub fn accepts(&self, parsed: &ParsedRequest<'_>, sink: &impl BoardLinkSink, origin: u8) -> bool {
        let always = match parsed {
            ParsedRequest::Request(request) => {
                request.body.verb() == Verb::Who
                    || (request.board == "*"
                        && request.capability == Capability::Sys
                        && request.body.verb() == Verb::Stop)
            }
            ParsedRequest::Error(error) => error.verb_name == Verb::Who.name(),
            ParsedRequest::Ignore => false,
        };
        always || self.active_path == NO_PATH || self.active_path == sink.path_of(origin)
    }

    /// Handles `line` if it starts with `CAPI,`. Returns `true` when the line
    /// was a CAPI frame (even if ignored or addressed to another board) so
    /// callers skip normal command dispatch.
    pub fn handle<
        S: ServoHandler,
        C: CommandHandler,
        Y: SystemHandler,
        L: LightHandler,
        A: AxisHandler,
        T: TelemHandler,
        P: ParamHandler,
        W: WifiApHandler,
    >(
        &mut self,
        board: &mut Board<'_, S, C, Y, L, A, T, P, W>,
        sink: &mut impl BoardLinkSink,
        line: &[u8],
        origin: u8,
    ) -> bool {
        if !Self::is_capi(line) {
            return false;
        }
        let parsed = board.parse(line);
        if matches!(parsed, ParsedRequest::Ignore) || !self.accepts(&parsed, sink, origin) {
            return true;
        }

        let mut out = [0u8; MAX_REPLY_LENGTH];
        let answer = board.answer(line, 0, &mut out);
        if answer.roll_call {
            if answer.length == 0 || answer.length > MAX_HERE_LENGTH {
                return true;
            }
            self.here[..answer.length].copy_from_slice(&out[..answer.length]);
            self.here_length = answer.length;
            self.here_origin = origin;
            self.here_at = sink.now_ms();
            self.here_delay = sink.roll_call_delay().min(MAX_ROLL_CALL_DELAY_MS);
            self.active_path = sink.path_of(origin);
            self.poll(board, sink);
            return true;
        }

        if answer.length == 0 || line.len() > MAX_REQUEST_LENGTH {
            return true;
        }
        self.request[..line.len()].copy_from_slice(line);
        self.request_length = line.len();
        self.reply_origin = origin;
        self.first[..answer.length].copy_from_slice(&out[..answer.length]);
        self.first_length = answer.length;
        self.first_more = answer.more;
        self.next_line = 0;
        self.replying = true;
        self.poll(board, sink);
        true
    }

    /// Flushes any due roll-call `HERE` reply or paced multi-line reply lines.
    pub fn poll<
        S: ServoHandler,
        C: CommandHandler,
        Y: SystemHandler,
        L: LightHandler,
        A: AxisHandler,
        T: TelemHandler,
        P: ParamHandler,
        W: WifiApHandler,
    >(
        &mut self,
        board: &mut Board<'_, S, C, Y, L, A, T, P, W>,
        sink: &mut impl BoardLinkSink,
    ) {
        if self.here_length != 0
            && sink.now_ms().wrapping_sub(self.here_at) >= u32::from(self.here_delay)
            && sink.can_send(self.here_origin)
        {
            sink.send(self.here_origin, &self.here[..self.here_length]);
            self.here_length = 0;
        }

        while self.replying && sink.can_send(self.reply_origin) {
            if self.next_line == 0 {
                if self.first_length != 0 {
                    sink.send(self.reply_origin, &self.first[..self.first_length]);
                }
                if !self.first_more {
                    self.replying = false;
                    break;
                }
                self.next_line = 1;
                continue;
            }
            let mut out = [0u8; MAX_REPLY_LENGTH];
            let answer = board.answer(&self.request[..self.request_length], self.next_line, &mut out);
            if answer.length != 0 {
                sink.send(self.reply_origin, &out[..answer.length]);
            }
            if !answer.more || self.next_line == u8::MAX {
                self.replying = false;
                break;
            }
            self.next_line += 1;
        }
    }

    /// Forgets `path` if active and cancels any pending `HERE` or in-flight
    /// reply on that path.
    pub fn path_lost(&mut self, sink: &impl BoardLinkSink, path: u8) {
        if self.active_path == path {
            self.active_path = NO_PATH;
        }
        if self.here_length != 0 && sink.path_of(self.here_origin) == path {
            self.here_length = 0;
        }
        if self.replying && sink.path_of(self.reply_origin) == path {
            self.replying = false;
        }
    }

    /// The currently active path id, or [`NO_PATH`] before the first roll call
    /// or after [`path_lost`](Self::path_lost).
    #[must_use]
    pub const fn active_path(&self) -> u8 {
        self.active_path
    }

    /// True while a roll-call `HERE` reply is waiting to be sent.
    #[must_use]
    pub const fn here_pending(&self) -> bool {
        self.here_length != 0
    }

    /// True while a request reply is still being sent.
    #[must_use]
    pub const fn replying(&self) -> bool {
        self.replying
    }
}

#[cfg(test)]
mod tests {
    extern crate std;
    use std::string::String;
    use std::vec::Vec;

    use super::*;
    use crate::board::{BoardDescription, CommandHandler};
    use crate::checksum::{ChecksumStatus, check_checksum};
    use crate::reply::CommandRecord;

    struct FakeCommands;
    impl CommandHandler for FakeCommands {
        fn command_count(&self) -> u8 {
            2
        }
        fn command_record(&self, index: u8) -> (CommandRecord<'_>, &str) {
            let cmds = [":OP01", ":CL01"];
            (
                CommandRecord {
                    index,
                    duration_ms: None,
                    command: cmds[usize::from(index)],
                    group: "",
                    flags: "",
                },
                "",
            )
        }
    }

    struct FakeSink {
        now: u32,
        delay: u16,
        send_budget: usize,
        sent: Vec<(u8, String)>,
        custom_paths: bool,
    }

    impl FakeSink {
        fn new() -> Self {
            Self {
                now: 0,
                delay: 0,
                send_budget: usize::MAX,
                sent: Vec::new(),
                custom_paths: false,
            }
        }

        fn bodies(&self) -> Vec<(u8, String)> {
            self.sent
                .iter()
                .map(|(origin, line)| {
                    let (status, body) = check_checksum(line.as_bytes());
                    assert_eq!(status, ChecksumStatus::Valid, "{line}");
                    (*origin, String::from_utf8(body.to_vec()).unwrap())
                })
                .collect()
        }
    }

    impl BoardLinkSink for FakeSink {
        fn now_ms(&self) -> u32 {
            self.now
        }
        fn can_send(&self, _: u8) -> bool {
            self.send_budget > 0
        }
        fn send(&mut self, origin: u8, line: &[u8]) {
            if self.send_budget != usize::MAX {
                self.send_budget -= 1;
            }
            self.sent
                .push((origin, core::str::from_utf8(line).unwrap().into()));
        }
        fn roll_call_delay(&mut self) -> u16 {
            self.delay
        }
        fn path_of(&self, origin: u8) -> u8 {
            if self.custom_paths {
                origin + 1
            } else if origin == 0 {
                1
            } else {
                2
            }
        }
    }

    fn make_board() -> Board<'static, crate::NoServos, FakeCommands> {
        let description = BoardDescription {
            id: "BOARDA",
            name: "Board A",
            board_type: "ESP32-C5",
            firmware: "0.4.0",
            ..BoardDescription::default()
        };
        Board::new(description, 7).with_commands(FakeCommands)
    }

    #[test]
    fn non_capi_and_ignored_lines() {
        let mut board = make_board();
        let mut sink = FakeSink::new();
        let mut link = BoardLink::default();
        assert!(!BoardLink::is_capi(b"DM:OPEN"));
        assert!(!BoardLink::is_capi(b"CAPI"));
        assert!(BoardLink::is_capi(b"CAPI,"));
        assert!(!link.handle(&mut board, &mut sink, b"DM:OPEN", 0));
        assert!(link.handle(&mut board, &mut sink, b"CAPI,OTHER,CAPS?", 0));
        assert_eq!(sink.sent.len(), 0);
        assert_eq!(link.active_path(), NO_PATH);
        assert!(!link.here_pending());
        assert!(!link.replying());
    }

    #[test]
    fn roll_call_delay_clamp_wraparound_and_active_path() {
        let mut board = make_board();
        let mut sink = FakeSink::new();
        sink.now = u32::MAX - 100;
        sink.delay = 999; // clamped to 250 ms
        let mut link = BoardLink::new();

        // Copy arrives on mesh origin 5 first.
        assert!(link.handle(&mut board, &mut sink, b"CAPI,*,WHO?,1", 5));
        assert_eq!(link.active_path(), 2);
        assert!(link.here_pending());
        assert_eq!(sink.sent.len(), 0);

        // Duplicate nonce on serial is ignored and leaves pending HERE intact.
        assert!(link.handle(&mut board, &mut sink, b"CAPI,*,WHO?,1", 0));
        assert_eq!(link.active_path(), 2);
        assert!(link.here_pending());

        // Advance 249 ms (wrapping across u32::MAX): still waiting.
        sink.now = sink.now.wrapping_add(249);
        link.poll(&mut board, &mut sink);
        assert!(link.here_pending());

        // Advance 1 ms more: HERE goes out on origin 5.
        sink.now = sink.now.wrapping_add(1);
        link.poll(&mut board, &mut sink);
        assert!(!link.here_pending());
        assert_eq!(sink.sent.len(), 1);
        assert_eq!(sink.bodies()[0].0, 5);
        assert!(
            sink.bodies()[0]
                .1
                .starts_with("CAPI,BOARDA,CAPS,HERE,1,1,Board A")
        );

        // Non-WHO? from serial (path 1) is dropped while mesh (path 2) is active.
        assert!(link.handle(&mut board, &mut sink, b"CAPI,BOARDA,CAPS?", 0));
        assert_eq!(sink.sent.len(), 1);

        // New WHO? on serial switches the active path to serial.
        sink.delay = 0;
        assert!(link.handle(&mut board, &mut sink, b"CAPI,BOARDA,WHO?,2", 0));
        assert_eq!(link.active_path(), 1);
        assert!(!link.here_pending());
        assert_eq!(sink.bodies()[1].0, 0);

        // Malformed WHO? on another path answers ERR and keeps active path.
        assert!(link.handle(&mut board, &mut sink, b"CAPI,BOARDA,WHO?", 5));
        assert_eq!(link.active_path(), 1);
        assert_eq!(sink.bodies()[2], (5, "CAPI,BOARDA,CAPS,ERR,WHO?,-,syntax".into()));
    }

    #[test]
    fn paced_multiline_and_supersede() {
        let mut board = make_board();
        let mut sink = FakeSink::new();
        sink.send_budget = 1;
        let mut link = BoardLink::new();

        assert!(link.handle(&mut board, &mut sink, b"CAPI,BOARDA,CMD,LIST?", 0));
        assert!(link.replying());
        assert_eq!(sink.sent.len(), 1);

        // Duplicate WHO? while replying leaves reply intact.
        sink.delay = 0;
        assert!(link.handle(&mut board, &mut sink, b"CAPI,*,WHO?,7", 0));
        assert!(link.here_pending()); // budget exhausted
        sink.send_budget = 1;
        link.poll(&mut board, &mut sink); // flushes HERE only
        assert!(!link.here_pending());
        assert!(link.replying());
        assert!(link.handle(&mut board, &mut sink, b"CAPI,*,WHO?,7", 0));
        assert!(link.replying());

        // Supersede in-flight CMD,LIST? with CMD,LIST?,1.
        sink.send_budget = 10;
        assert!(link.handle(&mut board, &mut sink, b"CAPI,BOARDA,CMD,LIST?,1", 0));
        assert!(!link.replying());
        let bodies = sink.bodies();
        assert_eq!(bodies[0].1, "CAPI,BOARDA,CMD,REC,0,,:OP01");
        assert_eq!(bodies[1].1, "CAPI,BOARDA,CAPS,HERE,7,1,Board A,0.4.0,,7");
        assert_eq!(bodies[2].1, "CAPI,BOARDA,CMD,REC,1,,:CL01");
        assert_eq!(bodies[3].1, "CAPI,BOARDA,CMD,END");
    }

    #[test]
    fn path_lost_and_custom_paths() {
        let mut board = make_board();
        let mut sink = FakeSink::new();
        sink.custom_paths = true;
        sink.delay = 10;
        sink.send_budget = 0;
        let mut link = BoardLink::new();

        assert!(link.handle(&mut board, &mut sink, b"CAPI,*,WHO?,1", 2));
        assert_eq!(link.active_path(), 3);
        assert!(link.here_pending());
        assert!(link.handle(&mut board, &mut sink, b"CAPI,BOARDA,CMD,LIST?", 2));
        assert!(link.replying());

        // Losing an unrelated path changes nothing.
        link.path_lost(&sink, 1);
        assert_eq!(link.active_path(), 3);
        assert!(link.here_pending());
        assert!(link.replying());

        // Losing path 3 clears everything on it.
        link.path_lost(&sink, 3);
        assert_eq!(link.active_path(), NO_PATH);
        assert!(!link.here_pending());
        assert!(!link.replying());
    }
}
