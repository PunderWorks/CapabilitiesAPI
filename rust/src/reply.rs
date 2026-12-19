//! Replies: the lines a board sends and a client reads (`docs/serial.md`).

use crate::checksum::{ChecksumStatus, check_checksum};
use crate::protocol::{
    ArgType, AxisState, AxisUnit, Capability, ErrorReason, LightState, MAX_ARG_DEFAULT_LENGTH,
    MAX_ARG_DETAIL_LENGTH, MAX_BOARD_TYPE_LENGTH, MAX_COMMAND_LENGTH, MAX_DESCRIPTION_LENGTH,
    MAX_FIRMWARE_LENGTH, MAX_INDEX, MAX_NAME_LENGTH, MAX_PARAM_VALUE_LENGTH, MAX_REPLY_LENGTH,
    MAX_TELEM_UNIT_LENGTH, MAX_TELEM_VALUE_LENGTH, MAX_WIFI_AP_IP_LENGTH, MAX_WIFI_AP_SSID_LENGTH, ParamType,
    ReplyKind, ServoState, TelemType, WifiApState,
};
use crate::text::{
    FieldReader, is_printable, is_valid_board_id, is_valid_capability_name, is_valid_channel, is_valid_date,
    is_valid_flags, is_valid_group, is_valid_key, is_valid_label, is_valid_nonce, is_valid_prefix,
    is_valid_text, parse_decimal, parse_hex, parse_rgb, parse_signed_decimal,
};
use crate::writer::LineWriter;

/// A board's description, from HERE and HDR. HERE carries every field but
/// `board_type` and `dirty`, which it leaves empty and false.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct BoardInfo<'a> {
    /// The protocol version the board speaks.
    pub protocol: u8,
    /// The kind of board (HDR only).
    pub board_type: &'a str,
    /// The firmware version: opaque, compared exactly.
    pub firmware: &'a str,
    /// YYYY-MM-DD, or empty when the board doesn't know. A reader treats a
    /// malformed date as empty.
    pub firmware_date: &'a str,
    /// Changes with any setting change, or `None` when the board doesn't
    /// keep one.
    pub config_rev: Option<u16>,
    /// Settings changed since the last SAVE (HDR only).
    pub dirty: bool,
    /// The board's name.
    pub name: &'a str,
}

/// One capability a board supports, from a CAP line.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct CapabilityEntry<'a> {
    /// The capability's name.
    pub name: &'a str,
    /// Its version, from 1.
    pub version: u8,
    /// How many items it has, for one that lists items.
    pub count: Option<u8>,
}

/// One servo, from a SERVO REC line.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct ServoRecord<'a> {
    /// The servo's index.
    pub index: u8,
    /// Where it is wired.
    pub channel: &'a str,
    /// Its group, `/`-separated, or empty.
    pub group: &'a str,
    /// The legacy group bits.
    pub legacy_mask: u32,
    /// Flag letters: M managed, P panel.
    pub flags: &'a str,
    /// The closed position, in µs.
    pub closed_us: u16,
    /// The open position, in µs.
    pub open_us: u16,
    /// The move time, in ms.
    pub speed_ms: u16,
    /// Acceleration, or `None` for the default.
    pub accel: Option<u8>,
    /// Its state.
    pub state: ServoState,
    /// Its label.
    pub label: &'a str,
}

/// One command, from a CMD REC line.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct CommandRecord<'a> {
    /// The command's index.
    pub index: u8,
    /// How long it runs, when known.
    pub duration_ms: Option<u16>,
    /// The command text.
    pub command: &'a str,
    /// Optional category path, same rules as servo `group`.
    pub group: &'a str,
    /// Optional uppercase flag letters (`A` admin, `D` destructive, `T` template).
    pub flags: &'a str,
}

/// One parameter descriptor for a template command, from a `CMD,ARG` line.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct CommandArgRecord<'a> {
    /// The owning command's index.
    pub command_index: u8,
    /// The argument's index within the command.
    pub arg_index: u8,
    /// Argument name matching `{name}` in the command template.
    pub name: &'a str,
    /// Argument type.
    pub arg_type: ArgType,
    /// Optional uppercase flag letters (`O` optional).
    pub flags: &'a str,
    /// Optional minimum value (for `int`).
    pub min: Option<i32>,
    /// Optional maximum value (for `int`).
    pub max: Option<i32>,
    /// Default value text.
    pub default_value: &'a str,
    /// `|`-separated choices for `enum`, or unit for `int`.
    pub detail: &'a str,
}

/// One lighting zone, from a `LIGHT,REC` line.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LightRecord<'a> {
    /// Zone index.
    pub index: u8,
    /// Group path, or empty.
    pub group: &'a str,
    /// Flag letters (`P` power, `B` brightness, `C` color, `M` modes, `R` random).
    pub flags: &'a str,
    /// Current state.
    pub state: LightState,
    /// Optional brightness percentage (`0..=100`).
    pub brightness: Option<u8>,
    /// Optional RGB color (`0x000000..=0xFFFFFF`).
    pub color: Option<u32>,
    /// Optional active mode index.
    pub mode: Option<u8>,
    /// How many named modes the zone has.
    pub mode_count: u8,
    /// Zone label.
    pub label: &'a str,
}

/// One named mode of a lighting zone, from a `LIGHT,MODE` line.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct LightModeRecord<'a> {
    /// Owning zone index.
    pub zone_index: u8,
    /// Mode index within the zone.
    pub mode_index: u8,
    /// Mode name (`1..=24` chars).
    pub label: &'a str,
}

/// One non-servo actuator axis, from an `AXIS,REC` line.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct AxisRecord<'a> {
    /// Axis index.
    pub index: u8,
    /// Group path, or empty.
    pub group: &'a str,
    /// Flag letters (`H` homeable, `R` rel, `V` vel, `W` wraps, `M` managed).
    pub flags: &'a str,
    /// Position/move unit.
    pub unit: AxisUnit,
    /// Minimum absolute target (`min <= max`).
    pub min: i32,
    /// Maximum absolute target (`min <= max`).
    pub max: i32,
    /// Last known/commanded position, or `None` if unknown/unhomed.
    pub pos: Option<i32>,
    /// Current state.
    pub state: AxisState,
    /// Axis label.
    pub label: &'a str,
}

/// One read-only live telemetry channel, from a `TELEM,REC` line.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct TelemRecord<'a> {
    /// Channel index.
    pub index: u8,
    /// Group path, or empty.
    pub group: &'a str,
    /// Stable machine key.
    pub key: &'a str,
    /// Value type hint.
    pub telem_type: TelemType,
    /// Display unit (`0..=8` chars).
    pub unit: &'a str,
    /// Flag letters (`F` fault, `W` warning).
    pub flags: &'a str,
    /// Current formatted value (`0..=24` chars).
    pub value: &'a str,
    /// Channel label.
    pub label: &'a str,
}

/// Compact live reading of a telemetry channel, from a `TELEM,VAL` line.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct TelemValRecord<'a> {
    /// Channel index.
    pub index: u8,
    /// Flag letters (`F` fault, `W` warning).
    pub flags: &'a str,
    /// Current formatted value (`0..=24` chars).
    pub value: &'a str,
}

/// One typed remote configuration parameter, from a `PARAM,REC` line.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ParamRecord<'a> {
    /// Parameter index.
    pub index: u8,
    /// Group path, or empty.
    pub group: &'a str,
    /// Stable machine key.
    pub key: &'a str,
    /// Parameter type.
    pub param_type: ParamType,
    /// Flag letters (`R` readonly, `A` admin/expert, `B` reboot required).
    pub flags: &'a str,
    /// Optional minimum value (for `int`).
    pub min: Option<i32>,
    /// Optional maximum value (for `int`).
    pub max: Option<i32>,
    /// How many allowed values `OPTS?` reports (for `enum`).
    pub opt_count: u8,
    /// Current value text (`0..=16` chars).
    pub value: &'a str,
    /// Parameter label.
    pub label: &'a str,
}

/// One allowed option value for an enum parameter, from a `PARAM,OPT` line.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct ParamOptionRecord<'a> {
    /// Owning parameter index.
    pub param_index: u8,
    /// Option index within the parameter.
    pub option_index: u8,
    /// Allowed option text (`1..=16` chars).
    pub value: &'a str,
}

/// Runtime Wi-Fi AP status, from a `WIFIAP,STAT` line.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct WifiApStatus<'a> {
    /// Current runtime AP state.
    pub state: WifiApState,
    /// AP SSID (`0..=32` printable ASCII chars, no `,`).
    pub ssid: &'a str,
    /// AP IP address (`0..=39` printable ASCII chars, no `,`), empty if off/unknown.
    pub ip: &'a str,
}

/// What a reply line says, by kind.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ReplyBody<'a> {
    /// `HERE`: the answer to WHO?.
    Here {
        /// The WHO?'s nonce.
        nonce: &'a str,
        /// The board, without `board_type` and `dirty`.
        info: BoardInfo<'a>,
    },
    /// `HDR`: the first line of discovery.
    Header(BoardInfo<'a>),
    /// `DESC`: the board's description (on CAPS), or an item's.
    Description {
        /// The item, for a capability's DESC; `None` on CAPS.
        index: Option<u8>,
        /// The text, which may contain commas.
        text: &'a str,
    },
    /// `CAP`: one capability in discovery.
    Capability(CapabilityEntry<'a>),
    /// `REC` of SERVO.
    Servo(ServoRecord<'a>),
    /// `REC` of CMD.
    Command(CommandRecord<'a>),
    /// `ARG` of CMD.
    CommandArg(CommandArgRecord<'a>),
    /// `REC` of LIGHT.
    Light(LightRecord<'a>),
    /// `MODE` of LIGHT.
    LightMode(LightModeRecord<'a>),
    /// `REC` of AXIS.
    Axis(AxisRecord<'a>),
    /// `REC` of TELEM.
    Telem(TelemRecord<'a>),
    /// `VAL` of TELEM.
    TelemVal(TelemValRecord<'a>),
    /// `REC` of PARAM.
    Param(ParamRecord<'a>),
    /// `OPT` of PARAM.
    ParamOpt(ParamOptionRecord<'a>),
    /// `STAT` of WIFIAP.
    WifiApStatus(WifiApStatus<'a>),
    /// `OK`: a write was carried out.
    Ok {
        /// The request's verb, as received.
        verb: &'a str,
        /// The item it named, if any.
        index: Option<u8>,
    },
    /// `ERR`: a request couldn't be carried out.
    Error {
        /// The request's verb, as received.
        verb: &'a str,
        /// The item it named, if any.
        index: Option<u8>,
        /// The reason as written: [`ErrorReason::name`], or one from a newer
        /// board. See [`ReplyBody::error_reason`].
        reason: &'a str,
    },
    /// `END`: the last line of a list or discovery.
    End,
    /// `PREFIX`: one command prefix the board acts on, in discovery.
    Prefix {
        /// The prefix text.
        prefix: &'a str,
        /// Optional uppercase flag letters (`I` case-insensitive, `W` whole-word).
        flags: &'a str,
    },
}

impl ReplyBody<'_> {
    /// The line's kind.
    #[must_use]
    pub const fn kind(&self) -> ReplyKind {
        match self {
            ReplyBody::Here { .. } => ReplyKind::Here,
            ReplyBody::Header(_) => ReplyKind::Header,
            ReplyBody::Description { .. } => ReplyKind::Description,
            ReplyBody::Capability(_) => ReplyKind::Capability,
            ReplyBody::Servo(_)
            | ReplyBody::Command(_)
            | ReplyBody::Light(_)
            | ReplyBody::Axis(_)
            | ReplyBody::Telem(_)
            | ReplyBody::Param(_) => ReplyKind::Record,
            ReplyBody::TelemVal(_) => ReplyKind::Val,
            ReplyBody::ParamOpt(_) => ReplyKind::Opt,
            ReplyBody::WifiApStatus(_) => ReplyKind::Stat,
            ReplyBody::CommandArg(_) => ReplyKind::Arg,
            ReplyBody::LightMode(_) => ReplyKind::Mode,
            ReplyBody::Ok { .. } => ReplyKind::Ok,
            ReplyBody::Error { .. } => ReplyKind::Error,
            ReplyBody::End => ReplyKind::End,
            ReplyBody::Prefix { .. } => ReplyKind::Prefix,
        }
    }

    /// An ERR's reason, or `None` for one this crate doesn't know (or another
    /// kind of line).
    #[must_use]
    pub fn error_reason(&self) -> Option<ErrorReason> {
        match self {
            ReplyBody::Error { reason, .. } => ErrorReason::from_name(reason),
            _ => None,
        }
    }
}

/// One reply line. Its text fields borrow from the line it was parsed from.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Reply<'a> {
    /// The board's id.
    pub board: &'a str,
    /// The capability as named on the line. A board echoes an unknown
    /// capability in an ERR; a reader accepts only the ones it knows.
    pub capability: &'a str,
    /// What the line says.
    pub body: ReplyBody<'a>,
    /// Fields after the ones this protocol version defines, which a reader
    /// ignores (`docs/model.md`, "Versions"). Not written.
    pub extra_fields: u8,
}

// Field readers. Each returns `None` when the field is missing or malformed,
// which makes the client ignore the line.

fn text<'a>(fields: &mut FieldReader<'a>, min: usize, max: usize) -> Option<&'a str> {
    fields.next().filter(|text| is_valid_text(text, min, max))
}

fn number<T: TryFrom<u32>>(fields: &mut FieldReader, min: u32, max: u32) -> Option<T> {
    let value = parse_decimal(fields.next()?, max)
        .ok()
        .filter(|&value| value >= min)?;
    T::try_from(value).ok()
}

/// A field that is there but malformed.
struct Malformed;

/// A number that may be left empty. A missing field counts as empty.
fn optional<T: TryFrom<u32>>(fields: &mut FieldReader, max: u32) -> Result<Option<T>, Malformed> {
    match fields.next() {
        None | Some("") => Ok(None),
        Some(text) => parse_decimal(text, max)
            .ok()
            .and_then(|value| T::try_from(value).ok())
            .map(Some)
            .ok_or(Malformed),
    }
}

/// `-` for no index, as OK and ERR write it. A missing field is malformed.
fn echoed_index(fields: &mut FieldReader) -> Result<Option<u8>, Malformed> {
    match fields.next() {
        Some("-") => Ok(None),
        Some(text) => parse_decimal(text, u32::from(MAX_INDEX))
            .ok()
            .and_then(|value| u8::try_from(value).ok())
            .map(Some)
            .ok_or(Malformed),
        None => Err(Malformed),
    }
}

/// `firmware_date`: a reader treats anything but YYYY-MM-DD as empty.
fn date<'a>(fields: &mut FieldReader<'a>) -> Option<&'a str> {
    fields
        .next()
        .map(|date| if is_valid_date(date) { date } else { "" })
}

fn read_here<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let nonce = fields.next().filter(|nonce| is_valid_nonce(nonce))?;
    let protocol = number(fields, 1, 255)?;
    let name = text(fields, 1, MAX_NAME_LENGTH)?;
    let firmware = text(fields, 1, MAX_FIRMWARE_LENGTH)?;
    let firmware_date = date(fields)?;
    let config_rev = optional(fields, 65535).ok()?;
    let info = BoardInfo {
        protocol,
        firmware,
        firmware_date,
        config_rev,
        name,
        ..BoardInfo::default()
    };
    Some(ReplyBody::Here { nonce, info })
}

fn read_header<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let protocol = number(fields, 1, 255)?;
    let board_type = text(fields, 1, MAX_BOARD_TYPE_LENGTH)?;
    let firmware = text(fields, 1, MAX_FIRMWARE_LENGTH)?;
    let firmware_date = date(fields)?;
    let config_rev = optional(fields, 65535).ok()?;
    let dirty = match fields.next()? {
        "0" => false,
        "1" => true,
        _ => return None,
    };
    let name = text(fields, 1, MAX_NAME_LENGTH)?;
    Some(ReplyBody::Header(BoardInfo {
        protocol,
        board_type,
        firmware,
        firmware_date,
        config_rev,
        dirty,
        name,
    }))
}

fn read_description<'a>(fields: &mut FieldReader<'a>, caps: bool) -> Option<ReplyBody<'a>> {
    let index = if caps {
        None
    } else {
        Some(number(fields, 0, u32::from(MAX_INDEX))?)
    };
    let text = fields.rest().unwrap_or_default();
    (text.len() <= MAX_DESCRIPTION_LENGTH).then_some(ReplyBody::Description { index, text })
}

fn read_capability<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let name = fields.next().filter(|name| is_valid_capability_name(name))?;
    let version = number(fields, 1, 255)?;
    let count = optional(fields, u32::from(MAX_INDEX)).ok()?;
    Some(ReplyBody::Capability(CapabilityEntry { name, version, count }))
}

fn read_servo<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let index = number(fields, 0, u32::from(MAX_INDEX))?;
    let channel = fields.next().filter(|channel| is_valid_channel(channel))?;
    let group = fields.next().filter(|group| is_valid_group(group))?;
    let legacy_mask = parse_hex(fields.next()?)?;
    let flags = fields.next().filter(|flags| is_valid_flags(flags))?;
    let closed_us = number(fields, 0, 65535)?;
    let open_us = number(fields, 0, 65535)?;
    let speed_ms = number(fields, 0, 65535)?;
    let accel = optional(fields, 255).ok()?;
    // A state this crate doesn't know reads as unknown.
    let state = ServoState::from_name(fields.next().filter(|state| !state.is_empty())?);
    let label = fields.next().filter(|label| is_valid_label(label))?;
    Some(ReplyBody::Servo(ServoRecord {
        index,
        channel,
        group,
        legacy_mask,
        flags,
        closed_us,
        open_us,
        speed_ms,
        accel,
        state,
        label,
    }))
}

fn read_command<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let index = number(fields, 0, u32::from(MAX_INDEX))?;
    let duration_ms = optional(fields, 65535).ok()?;
    let command = text(fields, 1, MAX_COMMAND_LENGTH)?;
    let group = match fields.next() {
        None => "",
        Some(group) if is_valid_group(group) => group,
        Some(_) => return None,
    };
    let flags = match fields.next() {
        None => "",
        Some(flags) if is_valid_flags(flags) => flags,
        Some(_) => return None,
    };
    Some(ReplyBody::Command(CommandRecord {
        index,
        duration_ms,
        command,
        group,
        flags,
    }))
}

fn optional_signed(fields: &mut FieldReader) -> Result<Option<i32>, Malformed> {
    match fields.next() {
        None | Some("") => Ok(None),
        Some(text) => parse_signed_decimal(text, i32::MIN, i32::MAX)
            .ok()
            .map(Some)
            .ok_or(Malformed),
    }
}

fn read_command_arg<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let command_index = number(fields, 0, u32::from(MAX_INDEX))?;
    let arg_index = number(fields, 0, u32::from(MAX_INDEX))?;
    let name = fields.next().filter(|name| is_valid_key(name))?;
    let arg_type = ArgType::from_name(fields.next().filter(|t| !t.is_empty())?);
    let flags = fields.next().filter(|flags| is_valid_flags(flags))?;
    let min = optional_signed(fields).ok()?;
    let max = optional_signed(fields).ok()?;
    let default_value = text(fields, 0, MAX_ARG_DEFAULT_LENGTH)?;
    let detail = text(fields, 0, MAX_ARG_DETAIL_LENGTH)?;
    Some(ReplyBody::CommandArg(CommandArgRecord {
        command_index,
        arg_index,
        name,
        arg_type,
        flags,
        min,
        max,
        default_value,
        detail,
    }))
}

fn optional_rgb(fields: &mut FieldReader) -> Result<Option<u32>, Malformed> {
    match fields.next() {
        None | Some("") => Ok(None),
        Some(text) => parse_rgb(text).map(Some).ok_or(Malformed),
    }
}

fn read_light<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let index = number(fields, 0, u32::from(MAX_INDEX))?;
    let group = fields.next().filter(|group| is_valid_group(group))?;
    let flags = fields.next().filter(|flags| is_valid_flags(flags))?;
    let state = LightState::from_name(fields.next().filter(|state| !state.is_empty())?);
    let brightness = optional(fields, 100).ok()?;
    let color = optional_rgb(fields).ok()?;
    let mode = optional(fields, u32::from(MAX_INDEX)).ok()?;
    let mode_count = number(fields, 0, u32::from(MAX_INDEX))?;
    let label = fields.next().filter(|label| is_valid_label(label))?;
    Some(ReplyBody::Light(LightRecord {
        index,
        group,
        flags,
        state,
        brightness,
        color,
        mode,
        mode_count,
        label,
    }))
}

fn read_light_mode<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let zone_index = number(fields, 0, u32::from(MAX_INDEX))?;
    let mode_index = number(fields, 0, u32::from(MAX_INDEX))?;
    let label = fields
        .next()
        .filter(|label| !label.is_empty() && is_valid_label(label))?;
    Some(ReplyBody::LightMode(LightModeRecord {
        zone_index,
        mode_index,
        label,
    }))
}

fn read_signed(fields: &mut FieldReader) -> Option<i32> {
    parse_signed_decimal(fields.next()?, i32::MIN, i32::MAX).ok()
}

fn read_axis<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let index = number(fields, 0, u32::from(MAX_INDEX))?;
    let group = fields.next().filter(|group| is_valid_group(group))?;
    let flags = fields.next().filter(|flags| is_valid_flags(flags))?;
    let unit = AxisUnit::from_name(fields.next().filter(|u| !u.is_empty())?);
    let min = read_signed(fields)?;
    let max = read_signed(fields)?;
    if min > max {
        return None;
    }
    let pos = optional_signed(fields).ok()?;
    let state = AxisState::from_name(fields.next().filter(|s| !s.is_empty())?);
    let label = fields.next().filter(|label| is_valid_label(label))?;
    Some(ReplyBody::Axis(AxisRecord {
        index,
        group,
        flags,
        unit,
        min,
        max,
        pos,
        state,
        label,
    }))
}

fn read_telem<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let index = number(fields, 0, u32::from(MAX_INDEX))?;
    let group = fields.next().filter(|group| is_valid_group(group))?;
    let key = fields.next().filter(|key| is_valid_key(key))?;
    let telem_type = TelemType::from_name(fields.next().filter(|t| !t.is_empty())?);
    let unit = text(fields, 0, MAX_TELEM_UNIT_LENGTH)?;
    let flags = fields.next().filter(|flags| is_valid_flags(flags))?;
    let value = text(fields, 0, MAX_TELEM_VALUE_LENGTH)?;
    let label = fields.next().filter(|label| is_valid_label(label))?;
    Some(ReplyBody::Telem(TelemRecord {
        index,
        group,
        key,
        telem_type,
        unit,
        flags,
        value,
        label,
    }))
}

fn read_telem_val<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let index = number(fields, 0, u32::from(MAX_INDEX))?;
    let flags = fields.next().filter(|flags| is_valid_flags(flags))?;
    let value = text(fields, 0, MAX_TELEM_VALUE_LENGTH)?;
    Some(ReplyBody::TelemVal(TelemValRecord { index, flags, value }))
}

fn read_param<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let index = number(fields, 0, u32::from(MAX_INDEX))?;
    let group = fields.next().filter(|group| is_valid_group(group))?;
    let key = fields.next().filter(|key| is_valid_key(key))?;
    let param_type = ParamType::from_name(fields.next().filter(|t| !t.is_empty())?);
    let flags = fields.next().filter(|flags| is_valid_flags(flags))?;
    let min = optional_signed(fields).ok()?;
    let max = optional_signed(fields).ok()?;
    if let (Some(lo), Some(hi)) = (min, max)
        && lo > hi
    {
        return None;
    }
    let opt_count = number(fields, 0, u32::from(MAX_INDEX))?;
    let value = text(fields, 0, MAX_PARAM_VALUE_LENGTH)?;
    let label = fields.next().filter(|label| is_valid_label(label))?;
    Some(ReplyBody::Param(ParamRecord {
        index,
        group,
        key,
        param_type,
        flags,
        min,
        max,
        opt_count,
        value,
        label,
    }))
}

fn read_param_opt<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let param_index = number(fields, 0, u32::from(MAX_INDEX))?;
    let option_index = number(fields, 0, u32::from(MAX_INDEX))?;
    let value = text(fields, 1, MAX_PARAM_VALUE_LENGTH)?;
    Some(ReplyBody::ParamOpt(ParamOptionRecord {
        param_index,
        option_index,
        value,
    }))
}

fn read_wifi_ap_stat<'a>(fields: &mut FieldReader<'a>) -> Option<ReplyBody<'a>> {
    let state = WifiApState::from_name(fields.next().filter(|s| !s.is_empty())?);
    let ssid = text(fields, 0, MAX_WIFI_AP_SSID_LENGTH)?;
    let ip = text(fields, 0, MAX_WIFI_AP_IP_LENGTH)?;
    Some(ReplyBody::WifiApStatus(WifiApStatus { state, ssid, ip }))
}

fn read_body<'a>(
    fields: &mut FieldReader<'a>,
    capability: Capability,
    kind: ReplyKind,
) -> Option<ReplyBody<'a>> {
    let caps = capability == Capability::Caps;
    match kind {
        ReplyKind::Here if caps => read_here(fields),
        ReplyKind::Header if caps => read_header(fields),
        ReplyKind::Capability if caps => read_capability(fields),
        ReplyKind::Prefix if caps => {
            let prefix = fields.next().filter(|prefix| is_valid_prefix(prefix))?;
            let flags = match fields.next() {
                None => "",
                Some(flags) if is_valid_flags(flags) => flags,
                Some(_) => return None,
            };
            Some(ReplyBody::Prefix { prefix, flags })
        }
        ReplyKind::Description => read_description(fields, caps),
        ReplyKind::Record => match capability {
            Capability::Servo => read_servo(fields),
            Capability::Cmd => read_command(fields),
            Capability::Light => read_light(fields),
            Capability::Axis => read_axis(fields),
            Capability::Telem => read_telem(fields),
            Capability::Param => read_param(fields),
            Capability::Caps | Capability::Sys | Capability::WifiAp => None,
        },
        ReplyKind::Arg if capability == Capability::Cmd => read_command_arg(fields),
        ReplyKind::Mode if capability == Capability::Light => read_light_mode(fields),
        ReplyKind::Val if capability == Capability::Telem => read_telem_val(fields),
        ReplyKind::Opt if capability == Capability::Param => read_param_opt(fields),
        ReplyKind::Stat if capability == Capability::WifiAp => read_wifi_ap_stat(fields),
        ReplyKind::Here
        | ReplyKind::Header
        | ReplyKind::Capability
        | ReplyKind::Prefix
        | ReplyKind::Arg
        | ReplyKind::Mode
        | ReplyKind::Val
        | ReplyKind::Opt
        | ReplyKind::Stat => None,
        ReplyKind::Ok => {
            let verb = fields.next()?;
            let index = echoed_index(fields).ok()?;
            Some(ReplyBody::Ok { verb, index })
        }
        ReplyKind::Error => {
            let verb = fields.next()?;
            let index = echoed_index(fields).ok()?;
            let reason = fields.next().filter(|reason| !reason.is_empty())?;
            Some(ReplyBody::Error { verb, index, reason })
        }
        ReplyKind::End => Some(ReplyBody::End),
    }
}

/// Reads one reply line, without its terminator. `None` means the client
/// ignores it: it isn't a CAPI reply, its checksum is missing or wrong, it
/// names a capability or kind this crate doesn't know, or a field is
/// malformed.
#[must_use]
pub fn parse_reply(line: &[u8]) -> Option<Reply<'_>> {
    if line.len() > MAX_REPLY_LENGTH || !is_printable(line) {
        return None;
    }
    let (status, body) = check_checksum(line);
    if status != ChecksumStatus::Valid {
        return None;
    }
    let body = core::str::from_utf8(body).ok()?.strip_prefix("CAPI,")?;
    let mut fields = FieldReader::new(body);
    let board = fields.next().filter(|board| is_valid_board_id(board))?;
    let capability_name = fields.next()?;
    let capability = Capability::from_name(capability_name)?;
    let kind = ReplyKind::from_name(fields.next()?)?;
    let body = read_body(&mut fields, capability, kind)?;
    let extra_fields = u8::try_from(fields.count()).unwrap_or(u8::MAX);
    Some(Reply {
        board,
        capability: capability_name,
        body,
        extra_fields,
    })
}

// Formatting.

fn write_text(line: &mut LineWriter, text: &str, min: usize, max: usize) {
    if !is_valid_text(text, min, max) {
        line.fail();
    }
    line.field(text);
}

fn write_date(line: &mut LineWriter, date: &str) {
    if !date.is_empty() && !is_valid_date(date) {
        line.fail();
    }
    line.field(date);
}

fn write_index(line: &mut LineWriter, index: u8) {
    if index > MAX_INDEX {
        line.fail();
    }
    line.number(u32::from(index));
}

fn write_echoed_index(line: &mut LineWriter, index: Option<u8>) {
    match index {
        Some(index) if index <= MAX_INDEX => line.number(u32::from(index)),
        _ => line.field("-"),
    }
}

fn write_servo(line: &mut LineWriter, servo: &ServoRecord) {
    if !is_valid_channel(servo.channel)
        || !is_valid_group(servo.group)
        || !is_valid_flags(servo.flags)
        || !is_valid_label(servo.label)
    {
        line.fail();
    }
    write_index(line, servo.index);
    line.field(servo.channel);
    line.field(servo.group);
    line.hex(servo.legacy_mask);
    line.field(servo.flags);
    line.number(u32::from(servo.closed_us));
    line.number(u32::from(servo.open_us));
    line.number(u32::from(servo.speed_ms));
    line.optional_number(servo.accel.map(u32::from));
    match servo.state.name() {
        Some(state) => line.field(state),
        None => line.fail(), // an unknown state can't be written
    }
    line.field(servo.label);
}

fn write_info(line: &mut LineWriter, info: &BoardInfo, header: bool) {
    if info.protocol == 0 {
        line.fail();
    }
    line.number(u32::from(info.protocol));
    if header {
        write_text(line, info.board_type, 1, MAX_BOARD_TYPE_LENGTH);
    } else {
        write_text(line, info.name, 1, MAX_NAME_LENGTH);
    }
    write_text(line, info.firmware, 1, MAX_FIRMWARE_LENGTH);
    write_date(line, info.firmware_date);
    line.optional_number(info.config_rev.map(u32::from));
    if header {
        line.number(u32::from(info.dirty));
        write_text(line, info.name, 1, MAX_NAME_LENGTH);
    }
}

fn write_command_arg(line: &mut LineWriter, capability: Option<Capability>, arg: &CommandArgRecord) {
    if capability != Some(Capability::Cmd) || !is_valid_key(arg.name) || !is_valid_flags(arg.flags) {
        line.fail();
    }
    write_index(line, arg.command_index);
    write_index(line, arg.arg_index);
    line.field(arg.name);
    match arg.arg_type.name() {
        Some(name) => line.field(name),
        None => line.fail(),
    }
    line.field(arg.flags);
    line.optional_signed_number(arg.min);
    line.optional_signed_number(arg.max);
    write_text(line, arg.default_value, 0, MAX_ARG_DEFAULT_LENGTH);
    write_text(line, arg.detail, 0, MAX_ARG_DETAIL_LENGTH);
}

fn write_light(line: &mut LineWriter, capability: Option<Capability>, light: &LightRecord) {
    if capability != Some(Capability::Light)
        || !is_valid_group(light.group)
        || !is_valid_flags(light.flags)
        || light.brightness.is_some_and(|b| b > 100)
        || light.mode.is_some_and(|m| m > MAX_INDEX)
        || light.mode_count > MAX_INDEX
        || !is_valid_label(light.label)
    {
        line.fail();
    }
    write_index(line, light.index);
    line.field(light.group);
    line.field(light.flags);
    match light.state.name() {
        Some(state) => line.field(state),
        None => line.fail(),
    }
    line.optional_number(light.brightness.map(u32::from));
    line.optional_rgb(light.color);
    line.optional_number(light.mode.map(u32::from));
    line.number(u32::from(light.mode_count));
    line.field(light.label);
}

fn write_axis(line: &mut LineWriter, capability: Option<Capability>, axis: &AxisRecord) {
    if capability != Some(Capability::Axis)
        || !is_valid_group(axis.group)
        || !is_valid_flags(axis.flags)
        || axis.min > axis.max
        || !is_valid_label(axis.label)
    {
        line.fail();
    }
    write_index(line, axis.index);
    line.field(axis.group);
    line.field(axis.flags);
    match axis.unit.name() {
        Some(unit) => line.field(unit),
        None => line.fail(),
    }
    line.signed_number(axis.min);
    line.signed_number(axis.max);
    line.optional_signed_number(axis.pos);
    match axis.state.name() {
        Some(state) => line.field(state),
        None => line.fail(),
    }
    line.field(axis.label);
}

fn write_telem(line: &mut LineWriter, capability: Option<Capability>, telem: &TelemRecord) {
    if capability != Some(Capability::Telem)
        || !is_valid_group(telem.group)
        || !is_valid_key(telem.key)
        || !is_valid_flags(telem.flags)
        || !is_valid_label(telem.label)
    {
        line.fail();
    }
    write_index(line, telem.index);
    line.field(telem.group);
    line.field(telem.key);
    match telem.telem_type.name() {
        Some(name) => line.field(name),
        None => line.fail(),
    }
    write_text(line, telem.unit, 0, MAX_TELEM_UNIT_LENGTH);
    line.field(telem.flags);
    write_text(line, telem.value, 0, MAX_TELEM_VALUE_LENGTH);
    line.field(telem.label);
}

fn write_param(line: &mut LineWriter, capability: Option<Capability>, param: &ParamRecord) {
    if capability != Some(Capability::Param)
        || !is_valid_group(param.group)
        || !is_valid_key(param.key)
        || !is_valid_flags(param.flags)
        || matches!((param.min, param.max), (Some(lo), Some(hi)) if lo > hi)
        || param.opt_count > MAX_INDEX
        || !is_valid_label(param.label)
    {
        line.fail();
    }
    write_index(line, param.index);
    line.field(param.group);
    line.field(param.key);
    match param.param_type.name() {
        Some(name) => line.field(name),
        None => line.fail(),
    }
    line.field(param.flags);
    line.optional_signed_number(param.min);
    line.optional_signed_number(param.max);
    line.number(u32::from(param.opt_count));
    write_text(line, param.value, 0, MAX_PARAM_VALUE_LENGTH);
    line.field(param.label);
}

fn write_command(line: &mut LineWriter, capability: Option<Capability>, command: &CommandRecord) {
    if capability != Some(Capability::Cmd) || !is_valid_group(command.group) || !is_valid_flags(command.flags)
    {
        line.fail();
    }
    write_index(line, command.index);
    line.optional_number(command.duration_ms.map(u32::from));
    write_text(line, command.command, 1, MAX_COMMAND_LENGTH);
    if !command.flags.is_empty() {
        line.field(command.group);
        line.field(command.flags);
    } else if !command.group.is_empty() {
        line.field(command.group);
    }
}

fn write_wifi_ap_stat(line: &mut LineWriter, capability: Option<Capability>, status: &WifiApStatus) {
    if capability != Some(Capability::WifiAp) {
        line.fail();
    }
    match status.state.name() {
        Some(state) => line.field(state),
        None => line.fail(),
    }
    write_text(line, status.ssid, 0, MAX_WIFI_AP_SSID_LENGTH);
    write_text(line, status.ip, 0, MAX_WIFI_AP_IP_LENGTH);
}

fn write_body(line: &mut LineWriter, capability: Option<Capability>, body: &ReplyBody) {
    let caps = capability == Some(Capability::Caps);
    let needs = |line: &mut LineWriter, ok: bool| {
        if !ok {
            line.fail();
        }
    };
    match body {
        ReplyBody::Here { nonce, info } => {
            needs(line, caps && is_valid_nonce(nonce));
            line.field(nonce);
            write_info(line, info, false);
        }
        ReplyBody::Header(info) => {
            needs(line, caps);
            write_info(line, info, true);
        }
        ReplyBody::Capability(entry) => {
            needs(
                line,
                caps && is_valid_capability_name(entry.name)
                    && entry.version != 0
                    && entry.count.is_none_or(|count| count <= MAX_INDEX),
            );
            line.field(entry.name);
            line.number(u32::from(entry.version));
            if let Some(count) = entry.count {
                line.number(u32::from(count));
            }
        }
        ReplyBody::Description { index, text } => {
            needs(
                line,
                text.len() <= MAX_DESCRIPTION_LENGTH && caps == index.is_none(),
            );
            if let Some(index) = *index {
                write_index(line, index);
            }
            line.free_text(text);
        }
        ReplyBody::Servo(servo) => {
            needs(line, capability == Some(Capability::Servo));
            write_servo(line, servo);
        }
        ReplyBody::Command(command) => write_command(line, capability, command),
        ReplyBody::CommandArg(arg) => write_command_arg(line, capability, arg),
        ReplyBody::Light(light) => write_light(line, capability, light),
        ReplyBody::Axis(axis) => write_axis(line, capability, axis),
        ReplyBody::Telem(telem) => write_telem(line, capability, telem),
        ReplyBody::TelemVal(val) => {
            needs(
                line,
                capability == Some(Capability::Telem) && is_valid_flags(val.flags),
            );
            write_index(line, val.index);
            line.field(val.flags);
            write_text(line, val.value, 0, MAX_TELEM_VALUE_LENGTH);
        }
        ReplyBody::Param(param) => write_param(line, capability, param),
        ReplyBody::ParamOpt(opt) => {
            needs(line, capability == Some(Capability::Param));
            write_index(line, opt.param_index);
            write_index(line, opt.option_index);
            write_text(line, opt.value, 1, MAX_PARAM_VALUE_LENGTH);
        }
        ReplyBody::WifiApStatus(status) => write_wifi_ap_stat(line, capability, status),
        ReplyBody::LightMode(mode) => {
            needs(
                line,
                capability == Some(Capability::Light) && !mode.label.is_empty() && is_valid_label(mode.label),
            );
            write_index(line, mode.zone_index);
            write_index(line, mode.mode_index);
            line.field(mode.label);
        }
        ReplyBody::Ok { verb, index } => {
            line.field(verb);
            write_echoed_index(line, *index);
        }
        ReplyBody::Error { verb, index, reason } => {
            needs(line, !reason.is_empty());
            line.field(verb);
            write_echoed_index(line, *index);
            line.field(reason);
        }
        ReplyBody::End => {}
        ReplyBody::Prefix { prefix, flags } => {
            needs(line, caps && is_valid_prefix(prefix) && is_valid_flags(flags));
            line.field(prefix);
            if !flags.is_empty() {
                line.field(flags);
            }
        }
    }
}

/// Writes `reply` as a line with its checksum into `buffer`. Returns its
/// length, or `None` if a field is invalid or the line doesn't fit in
/// [`MAX_REPLY_LENGTH`] or the buffer. `extra_fields` is not written.
#[must_use]
pub fn format_reply(reply: &Reply, buffer: &mut [u8]) -> Option<usize> {
    let mut line = LineWriter::new(buffer, MAX_REPLY_LENGTH, false);
    if !is_valid_board_id(reply.board) || reply.capability.is_empty() {
        line.fail();
    }
    line.field(reply.board);
    line.field(reply.capability);
    line.field(reply.body.kind().name());
    write_body(&mut line, Capability::from_name(reply.capability), &reply.body);
    line.finish()
}

#[cfg(test)]
mod tests {
    use super::*;

    extern crate std;
    use std::string::String;

    fn format(reply: &Reply) -> Option<String> {
        let mut buffer = [0u8; MAX_REPLY_LENGTH];
        let length = format_reply(reply, &mut buffer)?;
        Some(core::str::from_utf8(&buffer[..length]).unwrap().into())
    }

    fn reply<'a>(capability: &'a str, body: ReplyBody<'a>) -> Reply<'a> {
        Reply {
            board: "BOARDA",
            capability,
            body,
            extra_fields: 0,
        }
    }

    fn signed(body: &str) -> std::vec::Vec<u8> {
        let mut line: std::vec::Vec<u8> = body.as_bytes().into();
        line.extend_from_slice(&crate::write_checksum(body.as_bytes()));
        line
    }

    const INFO: BoardInfo = BoardInfo {
        protocol: 1,
        board_type: "ESP32-C3",
        firmware: "2.0.0",
        firmware_date: "",
        config_rev: None,
        dirty: false,
        name: "Board A",
    };

    const SERVO: ServoRecord = ServoRecord {
        index: 0,
        channel: "D2",
        group: "",
        legacy_mask: 0,
        flags: "",
        closed_us: 1000,
        open_us: 2000,
        speed_ms: 500,
        accel: None,
        state: ServoState::Idle,
        label: "",
    };
    const COMMAND: CommandRecord = CommandRecord {
        index: 0,
        duration_ms: None,
        command: ":OP01",
        group: "",
        flags: "",
    };

    #[test]
    fn error_reasons() {
        let known = ReplyBody::Error {
            verb: "MOVE",
            index: None,
            reason: "range",
        };
        assert_eq!(known.error_reason(), Some(ErrorReason::Range));
        let newer = ReplyBody::Error {
            verb: "MOVE",
            index: None,
            reason: "busy",
        };
        assert_eq!(newer.error_reason(), None);
        assert_eq!(ReplyBody::End.error_reason(), None);
        // An unknown reason, and an unknown capability, are echoed as written.
        assert!(
            format(&reply("LASER", newer))
                .unwrap()
                .starts_with("CAPI,BOARDA,LASER,ERR,MOVE,-,busy*")
        );
    }

    #[test]
    fn ignores_lines_the_vectors_leave_out() {
        for body in [
            "CAPI,BOARDA,SERVO,HERE,7,1,Board A,2.0.0,,",
            "CAPI,BOARDA,CAPS,REC,0,,x",
            "CAPI,BOARDA,CAPS,HDR,1,ESP32,2.0.0,,,2,Board A",
            "CAPI,BOARDA,SERVO,OK,MOVE",
            "CAPI,BOARDA,SERVO,OK,MOVE,255",
        ] {
            assert_eq!(parse_reply(&signed(body)), None, "{body}");
        }
    }

    #[test]
    fn refuses_what_cant_be_written() {
        let (servo, command) = (SERVO, COMMAND);
        assert!(format(&reply("SERVO", ReplyBody::Servo(servo))).is_some());
        assert!(format(&reply("CMD", ReplyBody::Command(command))).is_some());
        let bad = [
            reply(
                "CAPS",
                ReplyBody::Here {
                    nonce: "abc",
                    info: INFO,
                },
            ),
            reply("SERVO", ReplyBody::Header(INFO)),
            reply("CAPS", ReplyBody::Header(BoardInfo { protocol: 0, ..INFO })),
            reply(
                "CAPS",
                ReplyBody::Header(BoardInfo {
                    firmware_date: "2026-1-1",
                    ..INFO
                }),
            ),
            reply("CAPS", ReplyBody::Header(BoardInfo { name: "", ..INFO })),
            reply(
                "CAPS",
                ReplyBody::Capability(CapabilityEntry {
                    name: "SERVO",
                    version: 0,
                    count: None,
                }),
            ),
            reply(
                "CAPS",
                ReplyBody::Capability(CapabilityEntry {
                    name: "SERVO",
                    version: 1,
                    count: Some(255),
                }),
            ),
            reply(
                "CAPS",
                ReplyBody::Description {
                    index: Some(1),
                    text: "x",
                },
            ),
            reply(
                "SERVO",
                ReplyBody::Description {
                    index: None,
                    text: "x",
                },
            ),
            reply(
                "SERVO",
                ReplyBody::Description {
                    index: Some(255),
                    text: "x",
                },
            ),
            reply("CMD", ReplyBody::Servo(servo)),
            reply(
                "SERVO",
                ReplyBody::Servo(ServoRecord {
                    channel: "D-2",
                    ..servo
                }),
            ),
            reply(
                "SERVO",
                ReplyBody::Servo(ServoRecord {
                    state: ServoState::Unknown,
                    ..servo
                }),
            ),
            reply("SERVO", ReplyBody::Command(command)),
            reply(
                "CMD",
                ReplyBody::Command(CommandRecord {
                    command: "",
                    ..command
                }),
            ),
            reply(
                "SERVO",
                ReplyBody::Error {
                    verb: "MOVE",
                    index: None,
                    reason: "",
                },
            ),
            reply("", ReplyBody::End),
            Reply {
                board: "boarda",
                ..reply("CAPS", ReplyBody::End)
            },
        ];
        for reply in bad {
            assert_eq!(format(&reply), None, "{reply:?}");
        }
    }

    #[test]
    fn refuses_invalid_prefix_and_arg() {
        let bad = [
            reply(
                "SERVO",
                ReplyBody::Prefix {
                    prefix: "BD:",
                    flags: "",
                },
            ),
            reply(
                "CAPS",
                ReplyBody::Prefix {
                    prefix: "BD :",
                    flags: "",
                },
            ),
            reply(
                "CAPS",
                ReplyBody::Prefix {
                    prefix: "BD:",
                    flags: "i",
                },
            ),
            reply(
                "CAPS",
                ReplyBody::CommandArg(CommandArgRecord {
                    name: "x",
                    ..CommandArgRecord::default()
                }),
            ),
            reply(
                "CMD",
                ReplyBody::CommandArg(CommandArgRecord {
                    name: "x",
                    arg_type: ArgType::Unknown,
                    ..CommandArgRecord::default()
                }),
            ),
        ];
        for reply in bad {
            assert_eq!(format(&reply), None, "{reply:?}");
        }
    }
}
