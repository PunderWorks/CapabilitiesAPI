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
//! - [`LineWriter`] builds a line field by field, with its checksum.

#![no_std]

mod checksum;
mod protocol;
mod reply;
mod request;
mod text;
mod writer;

pub use checksum::{ChecksumStatus, check_checksum, crc8, write_checksum};
pub use protocol::*;
pub use reply::{
    BoardInfo, CapabilityEntry, CommandRecord, Reply, ReplyBody, ServoRecord, format_reply, parse_reply,
};
pub use request::{
    Index, MoveTarget, ParsedRequest, Request, RequestBody, RequestError, ServoSetting, format_request,
    parse_request,
};
pub use text::{
    FieldReader, NumberError, is_printable, is_valid_board_id, is_valid_capability_name, is_valid_channel,
    is_valid_date, is_valid_flags, is_valid_group, is_valid_label, is_valid_nonce, is_valid_prefix,
    is_valid_text, parse_decimal, parse_hex,
};
pub use writer::LineWriter;
