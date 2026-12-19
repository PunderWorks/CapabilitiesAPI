//! The Droid Capabilities API (CAPI): how a droid board describes what it can
//! do, and the text lines boards and clients exchange on serial and CAN.
//!
//! This crate is the Rust implementation of the spec in the repository's
//! `docs/` (`model.md`, `serial.md`), checked against `vectors/serial.jsonl`.
//! It is `no_std`, uses no heap and has no dependencies. A parsed line
//! borrows its text fields from the caller's buffer.
//!
//! - [`parse_request`] and [`format_reply`] are a board's side.
//! - [`format_request`] and [`parse_reply`] are a client's side.
//! - [`Board`] answers every request from a board's description and its
//!   [`ServoHandler`] and [`CommandHandler`].
//! - [`LineWriter`] builds a line field by field, with its checksum.

//!
//! A board answers each request line, one reply line at a time:
//!
//! ```
//! use capabilities::{Board, BoardDescription, MAX_REPLY_LENGTH};
//!
//! let description = BoardDescription {
//!     id: "BOARDA",
//!     name: "Board A",
//!     board_type: "ESP32-C5",
//!     firmware: "0.1.0",
//!     command_prefixes: &["PS:"],
//!     ..BoardDescription::default()
//! };
//! // Start config_rev from storage, or at a random value.
//! let mut board = Board::new(description, 7);
//! let mut out = [0u8; MAX_REPLY_LENGTH];
//! let answer = board.answer(b"CAPI,*,WHO?,1", 0, &mut out);
//! assert!(answer.roll_call && !answer.more);
//! assert!(out[..answer.length].starts_with(b"CAPI,BOARDA,CAPS,HERE,1,1,Board A,0.1.0,,7*"));
//! ```
//!
//! Add servos and commands with [`Board::with_servos`] and
//! [`Board::with_commands`].

#![no_std]

mod board;
mod checksum;
mod link;
mod protocol;
mod reply;
mod request;
mod text;
mod writer;

pub use board::{
    Answer, AxisHandler, Board, BoardDescription, CommandHandler, FlagCapabilities, LightHandler, NoAxes,
    NoCommands, NoLights, NoParams, NoServos, NoSystem, NoTelem, NoWifiAp, ParamHandler, ServoHandler,
    ServoMove, SystemHandler, TelemHandler, WifiApHandler, move_duration_ms, percent_to_us,
};
pub use checksum::{ChecksumStatus, check_checksum, crc8, write_checksum};
pub use link::{BoardLink, BoardLinkSink, MAX_ROLL_CALL_DELAY_MS, NO_PATH};
pub use protocol::*;
pub use reply::{
    AxisRecord, BoardInfo, CapabilityEntry, CommandArgRecord, CommandRecord, LightModeRecord, LightRecord,
    ParamOptionRecord, ParamRecord, Reply, ReplyBody, ServoRecord, TelemRecord, TelemValRecord, WifiApStatus,
    format_reply, parse_reply,
};
pub use request::{
    Index, LightModeTarget, MoveTarget, ParsedRequest, Request, RequestBody, RequestError, ServoSetting,
    format_request, parse_request,
};
pub use text::{
    FieldReader, NumberError, is_printable, is_valid_board_id, is_valid_capability_name, is_valid_channel,
    is_valid_date, is_valid_flags, is_valid_group, is_valid_key, is_valid_label, is_valid_nonce,
    is_valid_prefix, is_valid_text, parse_decimal, parse_hex, parse_rgb, parse_signed_decimal,
};
pub use writer::LineWriter;
