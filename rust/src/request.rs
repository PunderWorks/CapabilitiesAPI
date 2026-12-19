//! Requests: the lines a client sends and a board reads (`docs/serial.md`).

use crate::checksum::{ChecksumStatus, check_checksum};
use crate::protocol::{
    Capability, CapabilitySet, ErrorReason, MAX_INDEX, MAX_PARAM_VALUE_LENGTH, MAX_REQUEST_LENGTH,
    MoveEasing, ServoField, Verb,
};
use crate::text::{
    FieldReader, NumberError, is_printable, is_valid_board_id, is_valid_group, is_valid_label,
    is_valid_nonce, is_valid_text, parse_decimal, parse_hex, parse_rgb, parse_signed_decimal,
};
use crate::writer::LineWriter;

/// The item a RESET or RELAX names.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Index {
    /// One item, 0-254.
    Item(u8),
    /// Every item (`*`).
    All,
}

/// The setting a SET changes, with its new value.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ServoSetting<'a> {
    /// The closed position, in µs.
    Closed(u16),
    /// The open position, in µs.
    Open(u16),
    /// The move time, in ms.
    Speed(u16),
    /// Acceleration, or `None` for the board's default.
    Accel(Option<u8>),
    /// The label.
    Label(&'a str),
    /// The group.
    Group(&'a str),
}

impl ServoSetting<'_> {
    /// The field this setting changes.
    #[must_use]
    pub const fn field(&self) -> ServoField {
        match self {
            ServoSetting::Closed(_) => ServoField::Closed,
            ServoSetting::Open(_) => ServoField::Open,
            ServoSetting::Speed(_) => ServoField::Speed,
            ServoSetting::Accel(_) => ServoField::Accel,
            ServoSetting::Label(_) => ServoField::Label,
            ServoSetting::Group(_) => ServoField::Group,
        }
    }
}

/// Where a MOVE sends a servo.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum MoveTarget {
    /// A pulse width, in µs.
    Microseconds(u16),
    /// A percentage of the way from closed (0) to open (100).
    Percent(u8),
}

/// Target mode for `LIGHT,MODE`.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum LightModeTarget {
    /// A specific mode index (`0..254`).
    Index(u8),
    /// Random mode (`R`).
    Random,
}

/// What a request asks for.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum RequestBody<'a> {
    /// `WHO?`: the roll call, or a ping of one board.
    Who {
        /// 1-4 characters, A-Z0-9.
        nonce: &'a str,
    },
    /// `CAPS?`: discovery.
    CapsQuery,
    /// `LIST?`, of one item or all of them.
    List {
        /// The item, or `None` for all.
        index: Option<u8>,
    },
    /// `SET`: change one setting of a servo.
    Set {
        /// The servo.
        index: u8,
        /// The setting and its new value.
        setting: ServoSetting<'a>,
    },
    /// `SAVE`: store the servo settings.
    Save,
    /// `RESET`: restore servo settings to their defaults.
    Reset {
        /// The servo, or all of them.
        index: Index,
    },
    /// `MOVE`: move a servo.
    Move {
        /// The servo.
        index: u8,
        /// Where to.
        target: MoveTarget,
        /// How long the move takes, or `None` for the servo's speed.
        ms: Option<u16>,
        /// Easing curve (defaults to [`MoveEasing::Linear`]).
        easing: MoveEasing,
    },
    /// `MOVES`: move every servo selected by a non-zero 32-bit bitmask.
    Moves {
        /// Non-zero bitmask; bit `i` selects servo index `i` (`0..31`).
        mask: u32,
        /// Where to.
        target: MoveTarget,
        /// How long the move takes, or `None` for each servo's speed.
        ms: Option<u16>,
        /// Easing curve (defaults to [`MoveEasing::Linear`]).
        easing: MoveEasing,
    },
    /// `HOME`: move every servo to its closed position.
    Home,
    /// `RELAX`: stop holding servos.
    Relax {
        /// The servo, or all of them.
        index: Index,
    },
    /// `SYS,STOP`: board-level emergency stop (unicast or silent broadcast).
    Stop,
    /// `SYS,RESET`: restore board defaults live.
    SysReset,
    /// `SYS,REBOOT`: reboot the board after replying `OK`.
    Reboot,
    /// `LIGHT,MODES?`: list named modes for a light zone.
    Modes {
        /// The light zone.
        index: u8,
    },
    /// `LIGHT,POWER`: turn one or all light zones off/on.
    Power {
        /// The zone, or all of them.
        index: Index,
        /// `false` for off/blackout, `true` for on.
        on: bool,
    },
    /// `LIGHT,BRIGHT`: set brightness percentage on one or all light zones.
    Bright {
        /// The zone, or all of them.
        index: Index,
        /// Brightness percentage (`0..=100`).
        percent: u8,
    },
    /// `LIGHT,COLOR`: set RGB color on one or all light zones.
    Color {
        /// The zone, or all of them.
        index: Index,
        /// RGB value (`0x000000..=0xFFFFFF`).
        rgb: u32,
    },
    /// `LIGHT,MODE`: select a mode or random mode on a light zone.
    Mode {
        /// The light zone.
        index: u8,
        /// Mode index or random.
        mode: LightModeTarget,
    },
    /// `AXIS,MOVE`: move an axis to a signed absolute target.
    AxisMove {
        /// The axis.
        index: u8,
        /// Signed target position.
        target: i32,
        /// Optional speed (`0..=100`).
        speed: Option<u8>,
    },
    /// `AXIS,REL`: move an axis by a signed relative delta.
    AxisRel {
        /// The axis.
        index: u8,
        /// Signed relative delta.
        delta: i32,
        /// Optional speed (`0..=100`).
        speed: Option<u8>,
    },
    /// `AXIS,VEL`: set continuous velocity on an axis.
    AxisVel {
        /// The axis.
        index: u8,
        /// Signed velocity (`-100..=100`).
        speed: i8,
    },
    /// `AXIS,HOME`: home one or all axes.
    AxisHome {
        /// The axis, or all homeable non-managed axes.
        index: Index,
    },
    /// `AXIS,STOP`: stop one or all axes.
    AxisStop {
        /// The axis, or all of them.
        index: Index,
    },
    /// `TELEM,POLL?`: poll compact live telemetry values.
    Poll {
        /// The channel, or `None` for all.
        index: Option<u8>,
    },
    /// `PARAM,OPTS?`: list allowed option values for an enum parameter.
    Opts {
        /// The parameter.
        index: u8,
    },
    /// `PARAM,SET`: set the live value of a parameter.
    ParamSet {
        /// The parameter.
        index: u8,
        /// The new value text.
        value: &'a str,
    },
    /// `PARAM,RESET`: restore defaults for one or all parameters.
    ParamReset {
        /// The parameter, or all of them.
        index: Index,
    },
    /// `WIFIAP,STATUS?`: query runtime Wi-Fi AP status.
    Status,
    /// `WIFIAP,ON`: enable the `SoftAP` at runtime.
    On,
    /// `WIFIAP,OFF`: disable the `SoftAP` at runtime.
    Off,
}

impl RequestBody<'_> {
    /// The request's verb.
    #[must_use]
    pub const fn verb(&self) -> Verb {
        match self {
            RequestBody::Who { .. } => Verb::Who,
            RequestBody::CapsQuery => Verb::CapsQuery,
            RequestBody::List { .. } => Verb::List,
            RequestBody::Set { .. } | RequestBody::ParamSet { .. } => Verb::Set,
            RequestBody::Save => Verb::Save,
            RequestBody::Reset { .. } | RequestBody::SysReset | RequestBody::ParamReset { .. } => Verb::Reset,
            RequestBody::Move { .. } | RequestBody::AxisMove { .. } => Verb::Move,
            RequestBody::Moves { .. } => Verb::Moves,
            RequestBody::Home | RequestBody::AxisHome { .. } => Verb::Home,
            RequestBody::Relax { .. } => Verb::Relax,
            RequestBody::Stop | RequestBody::AxisStop { .. } => Verb::Stop,
            RequestBody::Reboot => Verb::Reboot,
            RequestBody::Modes { .. } => Verb::Modes,
            RequestBody::Power { .. } => Verb::Power,
            RequestBody::Bright { .. } => Verb::Bright,
            RequestBody::Color { .. } => Verb::Color,
            RequestBody::Mode { .. } => Verb::Mode,
            RequestBody::AxisRel { .. } => Verb::Rel,
            RequestBody::AxisVel { .. } => Verb::Vel,
            RequestBody::Poll { .. } => Verb::Poll,
            RequestBody::Opts { .. } => Verb::Opts,
            RequestBody::Status => Verb::Status,
            RequestBody::On => Verb::On,
            RequestBody::Off => Verb::Off,
        }
    }

    /// The item the request names, if it names one: what an OK or ERR echoes.
    #[must_use]
    pub const fn index(&self) -> Option<Index> {
        match *self {
            RequestBody::List { index: Some(index) }
            | RequestBody::Poll { index: Some(index) }
            | RequestBody::Set { index, .. }
            | RequestBody::Move { index, .. }
            | RequestBody::Modes { index }
            | RequestBody::Mode { index, .. }
            | RequestBody::AxisMove { index, .. }
            | RequestBody::AxisRel { index, .. }
            | RequestBody::AxisVel { index, .. }
            | RequestBody::Opts { index }
            | RequestBody::ParamSet { index, .. } => Some(Index::Item(index)),
            RequestBody::Reset { index }
            | RequestBody::Relax { index }
            | RequestBody::Power { index, .. }
            | RequestBody::Bright { index, .. }
            | RequestBody::Color { index, .. }
            | RequestBody::AxisHome { index }
            | RequestBody::AxisStop { index }
            | RequestBody::ParamReset { index } => Some(index),
            _ => None,
        }
    }
}

/// One request. Its text fields borrow from the line it was parsed from.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Request<'a> {
    /// The board id, or `*` for the roll call.
    pub board: &'a str,
    /// `Caps` for WHO? and CAPS?, which have no capability field: the
    /// capability their replies use.
    pub capability: Capability,
    /// What it asks for.
    pub body: RequestBody<'a>,
}

/// A request addressed to this board that can't be carried out: what its ERR
/// reply echoes.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct RequestError<'a> {
    /// The capability as named on the line (`CAPS` for WHO? and CAPS?).
    pub capability_name: &'a str,
    /// The verb as received.
    pub verb_name: &'a str,
    /// The item, if the request named a valid one before the error.
    pub index: Option<u8>,
    /// Why.
    pub reason: ErrorReason,
}

/// What [`parse_request`] found.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ParsedRequest<'a> {
    /// Not for this board, or not a valid CAPI line: send nothing.
    Ignore,
    /// A request to carry out.
    Request(Request<'a>),
    /// Addressed to this board but can't be carried out: answer ERR.
    Error(RequestError<'a>),
}

fn number_reason(error: NumberError) -> ErrorReason {
    match error {
        NumberError::Syntax => ErrorReason::Syntax,
        NumberError::Range => ErrorReason::Range,
    }
}

fn read_number(text: Option<&str>, max: u32) -> Result<u32, ErrorReason> {
    parse_decimal(text.ok_or(ErrorReason::Syntax)?, max).map_err(number_reason)
}

/// Narrows a number already checked against a `u16` or `u8` maximum.
fn narrow<T: TryFrom<u32>>(value: u32) -> T {
    T::try_from(value).ok().expect("parsed within range")
}

/// Reads one item's index. A number that isn't one is `syntax`; one above
/// 254 is `index`. A valid index is kept in `seen`, for the ERR of a later
/// error.
fn read_item(text: Option<&str>, seen: &mut Option<u8>) -> Result<u8, ErrorReason> {
    let value =
        parse_decimal(text.ok_or(ErrorReason::Syntax)?, u32::from(MAX_INDEX)).map_err(
            |error| match error {
                NumberError::Syntax => ErrorReason::Syntax,
                NumberError::Range => ErrorReason::Index,
            },
        )?;
    let index = narrow(value);
    *seen = Some(index);
    Ok(index)
}

/// An item's index, or `*` for all of them (RESET and RELAX).
fn read_index(text: Option<&str>, seen: &mut Option<u8>) -> Result<Index, ErrorReason> {
    match text {
        Some("*") => Ok(Index::All),
        text => read_item(text, seen).map(Index::Item),
    }
}

/// LIST? with an optional index. An empty index field counts as none.
fn read_list<'a>(
    fields: &mut FieldReader<'a>,
    seen: &mut Option<u8>,
) -> Result<RequestBody<'a>, ErrorReason> {
    let index = match fields.next() {
        None | Some("") => None,
        text => Some(read_item(text, seen)?),
    };
    Ok(RequestBody::List { index })
}

fn read_set<'a>(fields: &mut FieldReader<'a>, seen: &mut Option<u8>) -> Result<RequestBody<'a>, ErrorReason> {
    let index = read_item(fields.next(), seen)?;
    let field =
        ServoField::from_name(fields.next().ok_or(ErrorReason::Syntax)?).ok_or(ErrorReason::Unknown)?;
    let value = fields.next();
    let setting = match field {
        ServoField::Closed => ServoSetting::Closed(narrow(read_number(value, 65535)?)),
        ServoField::Open => ServoSetting::Open(narrow(read_number(value, 65535)?)),
        ServoField::Speed => ServoSetting::Speed(narrow(read_number(value, 65535)?)),
        ServoField::Accel => match value.ok_or(ErrorReason::Syntax)? {
            "" => ServoSetting::Accel(None), // the board's default
            text => ServoSetting::Accel(Some(narrow(read_number(Some(text), 255)?))),
        },
        ServoField::Label => {
            let text = value.ok_or(ErrorReason::Syntax)?;
            if !is_valid_label(text) {
                return Err(ErrorReason::Range);
            }
            ServoSetting::Label(text)
        }
        ServoField::Group => {
            let text = value.ok_or(ErrorReason::Syntax)?;
            if !is_valid_group(text) {
                return Err(ErrorReason::Range);
            }
            ServoSetting::Group(text)
        }
    };
    Ok(RequestBody::Set { index, setting })
}

fn read_move_params(
    fields: &mut FieldReader<'_>,
) -> Result<(MoveTarget, Option<u16>, MoveEasing), ErrorReason> {
    let target = match fields.next() {
        None | Some("") => return Err(ErrorReason::Syntax),
        Some(text) => match text.strip_suffix('%') {
            Some(percent) => MoveTarget::Percent(narrow(read_number(Some(percent), 100)?)),
            None => MoveTarget::Microseconds(narrow(read_number(Some(text), 65535)?)),
        },
    };
    let ms = match fields.next() {
        None | Some("") => None,
        text => Some(narrow(read_number(text, 65535)?)),
    };
    let easing = match fields.next() {
        None | Some("") => MoveEasing::Linear,
        Some(text) => MoveEasing::from_name(text).ok_or(ErrorReason::Syntax)?,
    };
    Ok((target, ms, easing))
}

fn read_move<'a>(
    fields: &mut FieldReader<'a>,
    seen: &mut Option<u8>,
) -> Result<RequestBody<'a>, ErrorReason> {
    let index = read_item(fields.next(), seen)?;
    let (target, ms, easing) = read_move_params(fields)?;
    Ok(RequestBody::Move {
        index,
        target,
        ms,
        easing,
    })
}

fn read_moves<'a>(fields: &mut FieldReader<'a>) -> Result<RequestBody<'a>, ErrorReason> {
    let mask = parse_hex(fields.next().ok_or(ErrorReason::Syntax)?).ok_or(ErrorReason::Syntax)?;
    if mask == 0 {
        return Err(ErrorReason::Range);
    }
    let (target, ms, easing) = read_move_params(fields)?;
    Ok(RequestBody::Moves {
        mask,
        target,
        ms,
        easing,
    })
}

fn write_move_params(
    line: &mut LineWriter,
    target: MoveTarget,
    ms: Option<u16>,
    easing: MoveEasing,
) -> Option<()> {
    match target {
        MoveTarget::Microseconds(us) => line.number(u32::from(us)),
        MoveTarget::Percent(percent) if percent <= 100 => {
            line.number(u32::from(percent));
            line.append(b'%');
        }
        MoveTarget::Percent(_) => return None,
    }
    if easing != MoveEasing::Linear {
        line.optional_number(ms.map(u32::from));
        line.field(easing.name());
    } else if let Some(ms) = ms {
        line.number(u32::from(ms));
    }
    Some(())
}

fn read_servo<'a>(
    verb: Verb,
    fields: &mut FieldReader<'a>,
    seen: &mut Option<u8>,
) -> Result<RequestBody<'a>, ErrorReason> {
    match verb {
        Verb::List => read_list(fields, seen),
        Verb::Set => read_set(fields, seen),
        Verb::Save => Ok(RequestBody::Save),
        Verb::Home => Ok(RequestBody::Home),
        Verb::Reset => Ok(RequestBody::Reset {
            index: read_index(fields.next(), seen)?,
        }),
        Verb::Relax => Ok(RequestBody::Relax {
            index: read_index(fields.next(), seen)?,
        }),
        Verb::Move => read_move(fields, seen),
        Verb::Moves => read_moves(fields),
        _ => Err(ErrorReason::Unknown),
    }
}

fn read_light<'a>(
    verb: Verb,
    fields: &mut FieldReader<'a>,
    seen: &mut Option<u8>,
) -> Result<RequestBody<'a>, ErrorReason> {
    match verb {
        Verb::List => read_list(fields, seen),
        Verb::Modes => Ok(RequestBody::Modes {
            index: read_item(fields.next(), seen)?,
        }),
        Verb::Power => {
            let index = read_index(fields.next(), seen)?;
            let on = read_number(fields.next(), 1)? != 0;
            Ok(RequestBody::Power { index, on })
        }
        Verb::Bright => {
            let index = read_index(fields.next(), seen)?;
            let percent = narrow(read_number(fields.next(), 100)?);
            Ok(RequestBody::Bright { index, percent })
        }
        Verb::Color => {
            let index = read_index(fields.next(), seen)?;
            let rgb = parse_rgb(fields.next().ok_or(ErrorReason::Syntax)?).ok_or(ErrorReason::Syntax)?;
            Ok(RequestBody::Color { index, rgb })
        }
        Verb::Mode => {
            let index = read_item(fields.next(), seen)?;
            let mode = match fields.next() {
                None | Some("") => return Err(ErrorReason::Syntax),
                Some("R") => LightModeTarget::Random,
                Some(text) => LightModeTarget::Index(narrow(read_number(Some(text), u32::from(MAX_INDEX))?)),
            };
            Ok(RequestBody::Mode { index, mode })
        }
        _ => Err(ErrorReason::Unknown),
    }
}

fn read_sys<'a>(verb: Verb) -> Result<RequestBody<'a>, ErrorReason> {
    match verb {
        Verb::Stop => Ok(RequestBody::Stop),
        Verb::Save => Ok(RequestBody::Save),
        Verb::Reset => Ok(RequestBody::SysReset),
        Verb::Reboot => Ok(RequestBody::Reboot),
        _ => Err(ErrorReason::Unknown),
    }
}

fn read_wifi_ap<'a>(verb: Verb) -> Result<RequestBody<'a>, ErrorReason> {
    match verb {
        Verb::Status => Ok(RequestBody::Status),
        Verb::On => Ok(RequestBody::On),
        Verb::Off => Ok(RequestBody::Off),
        _ => Err(ErrorReason::Unknown),
    }
}

fn read_signed(text: Option<&str>, min: i32, max: i32) -> Result<i32, ErrorReason> {
    parse_signed_decimal(text.ok_or(ErrorReason::Syntax)?, min, max).map_err(number_reason)
}

fn read_optional_speed(fields: &mut FieldReader<'_>) -> Result<Option<u8>, ErrorReason> {
    match fields.next() {
        None | Some("") => Ok(None),
        text => Ok(Some(narrow(read_number(text, 100)?))),
    }
}

fn read_axis<'a>(
    verb: Verb,
    fields: &mut FieldReader<'a>,
    seen: &mut Option<u8>,
) -> Result<RequestBody<'a>, ErrorReason> {
    match verb {
        Verb::List => read_list(fields, seen),
        Verb::Move => {
            let index = read_item(fields.next(), seen)?;
            let target = read_signed(fields.next(), i32::MIN, i32::MAX)?;
            let speed = read_optional_speed(fields)?;
            Ok(RequestBody::AxisMove { index, target, speed })
        }
        Verb::Rel => {
            let index = read_item(fields.next(), seen)?;
            let delta = read_signed(fields.next(), i32::MIN, i32::MAX)?;
            let speed = read_optional_speed(fields)?;
            Ok(RequestBody::AxisRel { index, delta, speed })
        }
        Verb::Vel => {
            let index = read_item(fields.next(), seen)?;
            let speed =
                i8::try_from(read_signed(fields.next(), -100, 100)?).map_err(|_| ErrorReason::Range)?;
            Ok(RequestBody::AxisVel { index, speed })
        }
        Verb::Home => Ok(RequestBody::AxisHome {
            index: read_index(fields.next(), seen)?,
        }),
        Verb::Stop => Ok(RequestBody::AxisStop {
            index: read_index(fields.next(), seen)?,
        }),
        _ => Err(ErrorReason::Unknown),
    }
}

fn read_telem<'a>(
    verb: Verb,
    fields: &mut FieldReader<'a>,
    seen: &mut Option<u8>,
) -> Result<RequestBody<'a>, ErrorReason> {
    match verb {
        Verb::List => read_list(fields, seen),
        Verb::Poll => match read_list(fields, seen)? {
            RequestBody::List { index } => Ok(RequestBody::Poll { index }),
            _ => Err(ErrorReason::Unknown),
        },
        _ => Err(ErrorReason::Unknown),
    }
}

fn read_param<'a>(
    verb: Verb,
    fields: &mut FieldReader<'a>,
    seen: &mut Option<u8>,
) -> Result<RequestBody<'a>, ErrorReason> {
    match verb {
        Verb::List => read_list(fields, seen),
        Verb::Opts => Ok(RequestBody::Opts {
            index: read_item(fields.next(), seen)?,
        }),
        Verb::Set => {
            let index = read_item(fields.next(), seen)?;
            let value = fields.next().ok_or(ErrorReason::Syntax)?;
            if !is_valid_text(value, 0, MAX_PARAM_VALUE_LENGTH) || value.contains('*') {
                return Err(ErrorReason::Range);
            }
            Ok(RequestBody::ParamSet { index, value })
        }
        Verb::Save => Ok(RequestBody::Save),
        Verb::Reset => Ok(RequestBody::ParamReset {
            index: read_index(fields.next(), seen)?,
        }),
        _ => Err(ErrorReason::Unknown),
    }
}

/// Reads one request line, without its terminator, as the board `board_id`
/// that answers requests for `capabilities`.
#[must_use]
pub fn parse_request<'a>(line: &'a [u8], board_id: &str, capabilities: CapabilitySet) -> ParsedRequest<'a> {
    if line.len() > MAX_REQUEST_LENGTH || !is_printable(line) {
        return ParsedRequest::Ignore;
    }
    let (status, body) = check_checksum(line);
    if status == ChecksumStatus::Invalid {
        return ParsedRequest::Ignore;
    }
    // Printable ASCII is always UTF-8.
    let Some(body) = core::str::from_utf8(body)
        .ok()
        .and_then(|body| body.strip_prefix("CAPI,"))
    else {
        return ParsedRequest::Ignore;
    };
    let mut fields = FieldReader::new(body);
    let board = fields.next().unwrap_or_default();
    let every_board = board == "*";
    if !every_board && board != board_id {
        return ParsedRequest::Ignore;
    }
    let word = fields.next().unwrap_or_default();
    let mut error = RequestError {
        capability_name: Capability::Caps.name(),
        verb_name: word,
        index: None,
        reason: ErrorReason::Syntax,
    };
    let request = |capability, body| {
        ParsedRequest::Request(Request {
            board,
            capability,
            body,
        })
    };

    if word == Verb::Who.name() {
        return match fields.next() {
            Some(nonce) if is_valid_nonce(nonce) => request(Capability::Caps, RequestBody::Who { nonce }),
            _ if every_board => ParsedRequest::Ignore,
            _ => ParsedRequest::Error(error),
        };
    }
    if every_board {
        if word == Capability::Sys.name()
            && fields.next() == Some(Verb::Stop.name())
            && capabilities.contains(Capability::Sys)
        {
            return request(Capability::Sys, RequestBody::Stop);
        }
        return ParsedRequest::Ignore;
    }
    if word == Verb::CapsQuery.name() {
        return request(Capability::Caps, RequestBody::CapsQuery);
    }

    // A capability, then its verb.
    let verb_name = fields.next().unwrap_or_default();
    error.capability_name = word;
    error.verb_name = verb_name;
    let Some(capability) =
        Capability::from_name(word).filter(|&capability| capabilities.contains(capability))
    else {
        return ParsedRequest::Error(RequestError {
            reason: ErrorReason::Unknown,
            ..error
        });
    };
    let result = match Verb::from_name(verb_name) {
        _ if verb_name.is_empty() => Err(ErrorReason::Syntax),
        Some(verb) if capability == Capability::Servo => read_servo(verb, &mut fields, &mut error.index),
        Some(verb) if capability == Capability::Light => read_light(verb, &mut fields, &mut error.index),
        Some(verb) if capability == Capability::Axis => read_axis(verb, &mut fields, &mut error.index),
        Some(verb) if capability == Capability::Telem => read_telem(verb, &mut fields, &mut error.index),
        Some(verb) if capability == Capability::Param => read_param(verb, &mut fields, &mut error.index),
        Some(verb) if capability == Capability::WifiAp => read_wifi_ap(verb),
        Some(verb) if capability == Capability::Sys => read_sys(verb),
        Some(Verb::List) => read_list(&mut fields, &mut error.index),
        _ => Err(ErrorReason::Unknown),
    };
    match result {
        Ok(body) => request(capability, body),
        Err(reason) => ParsedRequest::Error(RequestError { reason, ..error }),
    }
}

fn write_item(line: &mut LineWriter, index: u8) -> Option<()> {
    (index <= MAX_INDEX).then(|| line.number(u32::from(index)))
}

fn format_body(line: &mut LineWriter, capability: Capability, body: RequestBody) -> Option<()> {
    match body {
        RequestBody::List { index: Some(index) } | RequestBody::Poll { index: Some(index) } => {
            write_item(line, index)
        }
        RequestBody::Reset { index } | RequestBody::Relax { index } => match index {
            Index::All => {
                line.field("*");
                Some(())
            }
            Index::Item(index) => write_item(line, index),
        },
        RequestBody::Set { index, setting } => {
            write_item(line, index)?;
            line.field(setting.field().name());
            match setting {
                ServoSetting::Closed(value) | ServoSetting::Open(value) | ServoSetting::Speed(value) => {
                    line.number(u32::from(value));
                }
                ServoSetting::Accel(value) => line.optional_number(value.map(u32::from)),
                ServoSetting::Label(text) if is_valid_label(text) => line.field(text),
                ServoSetting::Group(text) if is_valid_group(text) => line.field(text),
                ServoSetting::Label(_) | ServoSetting::Group(_) => return None,
            }
            Some(())
        }
        RequestBody::Move {
            index,
            target,
            ms,
            easing,
        } => {
            write_item(line, index)?;
            write_move_params(line, target, ms, easing)
        }
        RequestBody::Moves {
            mask,
            target,
            ms,
            easing,
        } if mask != 0 => {
            line.hex(mask);
            write_move_params(line, target, ms, easing)
        }
        RequestBody::Moves { .. } => None,
        RequestBody::Modes { .. }
        | RequestBody::Power { .. }
        | RequestBody::Bright { .. }
        | RequestBody::Color { .. }
        | RequestBody::Mode { .. } => {
            (capability == Capability::Light).then_some(())?;
            format_light(line, body)
        }
        RequestBody::AxisMove { .. }
        | RequestBody::AxisRel { .. }
        | RequestBody::AxisVel { .. }
        | RequestBody::AxisHome { .. }
        | RequestBody::AxisStop { .. } => {
            (capability == Capability::Axis).then_some(())?;
            format_axis(line, body)
        }
        RequestBody::Opts { .. } | RequestBody::ParamSet { .. } | RequestBody::ParamReset { .. } => {
            (capability == Capability::Param).then_some(())?;
            format_param(line, body)
        }
        _ => Some(()),
    }
}

fn format_param(line: &mut LineWriter, body: RequestBody) -> Option<()> {
    match body {
        RequestBody::Opts { index } => write_item(line, index),
        RequestBody::ParamSet { index, value }
            if is_valid_text(value, 0, MAX_PARAM_VALUE_LENGTH) && !value.contains('*') =>
        {
            write_item(line, index)?;
            line.field(value);
            Some(())
        }
        RequestBody::ParamReset { index } => {
            match index {
                Index::All => line.field("*"),
                Index::Item(index) => write_item(line, index)?,
            }
            Some(())
        }
        _ => None,
    }
}

fn format_axis(line: &mut LineWriter, body: RequestBody) -> Option<()> {
    match body {
        RequestBody::AxisMove { index, target, speed } => {
            write_item(line, index)?;
            line.signed_number(target);
            if let Some(speed) = speed {
                (speed <= 100).then_some(())?;
                line.number(u32::from(speed));
            }
            Some(())
        }
        RequestBody::AxisRel { index, delta, speed } => {
            write_item(line, index)?;
            line.signed_number(delta);
            if let Some(speed) = speed {
                (speed <= 100).then_some(())?;
                line.number(u32::from(speed));
            }
            Some(())
        }
        RequestBody::AxisVel { index, speed } if (-100..=100).contains(&speed) => {
            write_item(line, index)?;
            line.signed_number(i32::from(speed));
            Some(())
        }
        RequestBody::AxisHome { index } | RequestBody::AxisStop { index } => {
            match index {
                Index::All => line.field("*"),
                Index::Item(index) => write_item(line, index)?,
            }
            Some(())
        }
        _ => None,
    }
}

fn format_light(line: &mut LineWriter, body: RequestBody) -> Option<()> {
    match body {
        RequestBody::Modes { index } => write_item(line, index),
        RequestBody::Power { index, on } => {
            match index {
                Index::All => line.field("*"),
                Index::Item(index) => write_item(line, index)?,
            }
            line.number(u32::from(on));
            Some(())
        }
        RequestBody::Bright { index, percent } if percent <= 100 => {
            match index {
                Index::All => line.field("*"),
                Index::Item(index) => write_item(line, index)?,
            }
            line.number(u32::from(percent));
            Some(())
        }
        RequestBody::Color { index, rgb } if rgb <= 0x00FF_FFFF => {
            match index {
                Index::All => line.field("*"),
                Index::Item(index) => write_item(line, index)?,
            }
            line.rgb(rgb);
            Some(())
        }
        RequestBody::Mode { index, mode } => {
            write_item(line, index)?;
            match mode {
                LightModeTarget::Random => line.field("R"),
                LightModeTarget::Index(mode_index) => write_item(line, mode_index)?,
            }
            Some(())
        }
        _ => None,
    }
}

/// Writes `request` as a line with its checksum into `buffer`. Returns its
/// length, or `None` if a field is invalid or the line doesn't fit in
/// [`MAX_REQUEST_LENGTH`] or the buffer.
#[must_use]
pub fn format_request(request: &Request, buffer: &mut [u8]) -> Option<usize> {
    let mut line = LineWriter::new(buffer, MAX_REQUEST_LENGTH, true);
    let every_board = request.board == "*";
    if !every_board && !is_valid_board_id(request.board) {
        line.fail();
    }
    line.field(request.board);
    let body = &request.body;
    match *body {
        RequestBody::Who { nonce } => {
            if !is_valid_nonce(nonce) {
                line.fail();
            }
            line.field(Verb::Who.name());
            line.field(nonce);
            return line.finish();
        }
        RequestBody::Stop if request.capability == Capability::Sys => {
            line.field(Capability::Sys.name());
            line.field(Verb::Stop.name());
            return line.finish();
        }
        _ if every_board => return None,
        RequestBody::CapsQuery => {
            line.field(Verb::CapsQuery.name());
            return line.finish();
        }
        _ => {}
    }
    if request.capability == Capability::Caps {
        return None;
    }
    if request.capability == Capability::Sys {
        if !matches!(
            body,
            RequestBody::Stop | RequestBody::Save | RequestBody::SysReset | RequestBody::Reboot
        ) {
            return None;
        }
        line.field(request.capability.name());
        line.field(body.verb().name());
        return line.finish();
    }
    if request.capability == Capability::WifiAp {
        if !matches!(body, RequestBody::Status | RequestBody::On | RequestBody::Off) {
            return None;
        }
        line.field(request.capability.name());
        line.field(body.verb().name());
        return line.finish();
    }
    if request.capability == Capability::Light
        && !matches!(
            body,
            RequestBody::List { .. }
                | RequestBody::Modes { .. }
                | RequestBody::Power { .. }
                | RequestBody::Bright { .. }
                | RequestBody::Color { .. }
                | RequestBody::Mode { .. }
        )
    {
        return None;
    }
    if request.capability == Capability::Axis
        && !matches!(
            body,
            RequestBody::List { .. }
                | RequestBody::AxisMove { .. }
                | RequestBody::AxisRel { .. }
                | RequestBody::AxisVel { .. }
                | RequestBody::AxisHome { .. }
                | RequestBody::AxisStop { .. }
        )
    {
        return None;
    }
    if request.capability == Capability::Telem
        && !matches!(body, RequestBody::List { .. } | RequestBody::Poll { .. })
    {
        return None;
    }
    if request.capability == Capability::Param
        && !matches!(
            body,
            RequestBody::List { .. }
                | RequestBody::Opts { .. }
                | RequestBody::ParamSet { .. }
                | RequestBody::Save
                | RequestBody::ParamReset { .. }
        )
    {
        return None;
    }
    line.field(request.capability.name());
    line.field(body.verb().name());
    format_body(&mut line, request.capability, *body)?;
    line.finish()
}

#[cfg(test)]
mod tests {
    use super::*;

    const ALL: CapabilitySet = CapabilitySet {
        servo: true,
        cmd: true,
        sys: true,
        light: true,
        axis: true,
        telem: true,
        param: true,
        wifi_ap: true,
    };

    fn format(request: &Request) -> Option<String> {
        let mut buffer = [0u8; MAX_REQUEST_LENGTH];
        let length = format_request(request, &mut buffer)?;
        Some(core::str::from_utf8(&buffer[..length]).unwrap().into())
    }

    fn servo(body: RequestBody) -> Request {
        Request {
            board: "BOARDA",
            capability: Capability::Servo,
            body,
        }
    }

    extern crate std;
    use std::string::String;

    #[test]
    fn errors_the_vectors_leave_out() {
        fn error(line: &str) -> RequestError<'_> {
            match parse_request(line.as_bytes(), "BOARDA", ALL) {
                ParsedRequest::Error(error) => error,
                other => panic!("{line}: {other:?}"),
            }
        }
        // A verb that isn't SERVO's.
        assert_eq!(error("CAPI,BOARDA,SERVO,WHO?,1").reason, ErrorReason::Unknown);
        // An unknown SET field, and SET's missing parts.
        assert_eq!(
            error("CAPI,BOARDA,SERVO,SET,1,SPIN,3").reason,
            ErrorReason::Unknown
        );
        assert_eq!(error("CAPI,BOARDA,SERVO,SET,1").reason, ErrorReason::Syntax);
        assert_eq!(error("CAPI,BOARDA,SERVO,SET,1,ACCEL").reason, ErrorReason::Syntax);
        assert_eq!(error("CAPI,BOARDA,SERVO,SET,1,LABEL").reason, ErrorReason::Syntax);
        assert_eq!(error("CAPI,BOARDA,SERVO,SET,1,GROUP").reason, ErrorReason::Syntax);
        assert_eq!(
            error("CAPI,BOARDA,SERVO,SET,1,ACCEL,256").reason,
            ErrorReason::Range
        );
        assert_eq!(
            error("CAPI,BOARDA,SERVO,MOVE,1,1000,x").reason,
            ErrorReason::Syntax
        );
        assert_eq!(
            error("CAPI,BOARDA,SERVO,MOVE,1,1000,,Z").reason,
            ErrorReason::Syntax
        );
        assert_eq!(error("CAPI,BOARDA,SERVO,MOVES").reason, ErrorReason::Syntax);
        assert_eq!(error("CAPI,BOARDA,SERVO,MOVES,0,50%").reason, ErrorReason::Range);
        assert_eq!(error("CAPI,BOARDA,CMD,MOVES,1,50%").reason, ErrorReason::Unknown);
        assert_eq!(error("CAPI,BOARDA,SERVO,RESET").reason, ErrorReason::Syntax);
        // A capability this board doesn't answer for.
        let servo_only = CapabilitySet {
            servo: true,
            ..CapabilitySet::default()
        };
        assert!(matches!(
            parse_request(b"CAPI,BOARDA,CMD,LIST?", "BOARDA", servo_only),
            ParsedRequest::Error(RequestError {
                reason: ErrorReason::Unknown,
                ..
            })
        ));
        // Lines that aren't requests.
        for line in ["CAPI,BOARDA,CAPS?*00", "CAPX,BOARDA,CAPS?", "CAPI,BOARDA,CAPS?\t"] {
            assert_eq!(
                parse_request(line.as_bytes(), "BOARDA", ALL),
                ParsedRequest::Ignore,
                "{line}"
            );
        }
    }

    #[test]
    fn formats_every_body() {
        let set = |setting| servo(RequestBody::Set { index: 1, setting });
        assert_eq!(
            format(&set(ServoSetting::Accel(Some(9)))).unwrap(),
            "CAPI,BOARDA,SERVO,SET,1,ACCEL,9*82"
        );
        assert!(
            format(&set(ServoSetting::Accel(None)))
                .unwrap()
                .starts_with("CAPI,BOARDA,SERVO,SET,1,ACCEL,*")
        );
        assert!(format(&set(ServoSetting::Speed(500))).is_some());
        assert!(
            format(&servo(RequestBody::Relax { index: Index::All }))
                .unwrap()
                .contains("RELAX,*")
        );
        assert!(
            format(&servo(RequestBody::Reset {
                index: Index::Item(2)
            }))
            .unwrap()
            .contains("RESET,2")
        );
        assert!(format(&servo(RequestBody::Home)).is_some());
        let list = Request {
            board: "BOARDA",
            capability: Capability::Cmd,
            body: RequestBody::List { index: Some(4) },
        };
        assert!(format(&list).unwrap().starts_with("CAPI,BOARDA,CMD,LIST?,4*"));
        let stop = Request {
            board: "*",
            capability: Capability::Sys,
            body: RequestBody::Stop,
        };
        assert!(format(&stop).unwrap().starts_with("CAPI,*,SYS,STOP*"));
        let reboot = Request {
            board: "BOARDA",
            capability: Capability::Sys,
            body: RequestBody::Reboot,
        };
        assert!(format(&reboot).unwrap().starts_with("CAPI,BOARDA,SYS,REBOOT*"));
    }

    #[test]
    fn refuses_what_cant_be_written() {
        let bad = [
            Request {
                board: "*",
                capability: Capability::Sys,
                body: RequestBody::Reboot,
            },
            Request {
                board: "BOARDA",
                capability: Capability::Sys,
                body: RequestBody::Home,
            },
            Request {
                board: "boarda",
                capability: Capability::Caps,
                body: RequestBody::CapsQuery,
            },
            Request {
                board: "*",
                capability: Capability::Caps,
                body: RequestBody::CapsQuery,
            },
            Request {
                board: "*",
                capability: Capability::Caps,
                body: RequestBody::Who { nonce: "abc" },
            },
            Request {
                board: "BOARDA",
                capability: Capability::Caps,
                body: RequestBody::Save,
            },
            servo(RequestBody::List { index: Some(255) }),
            servo(RequestBody::Relax {
                index: Index::Item(255),
            }),
            servo(RequestBody::Set {
                index: 1,
                setting: ServoSetting::Label("a*b"),
            }),
            servo(RequestBody::Set {
                index: 1,
                setting: ServoSetting::Group("/"),
            }),
            servo(RequestBody::Move {
                index: 1,
                target: MoveTarget::Percent(101),
                ms: None,
                easing: MoveEasing::Linear,
            }),
            servo(RequestBody::Moves {
                mask: 0,
                target: MoveTarget::Percent(50),
                ms: None,
                easing: MoveEasing::Linear,
            }),
            servo(RequestBody::Moves {
                mask: 1,
                target: MoveTarget::Percent(101),
                ms: None,
                easing: MoveEasing::EaseOut,
            }),
            Request {
                board: "BOARDA",
                capability: Capability::Light,
                body: RequestBody::Bright {
                    index: Index::Item(0),
                    percent: 101,
                },
            },
            Request {
                board: "BOARDA",
                capability: Capability::Light,
                body: RequestBody::Color {
                    index: Index::Item(0),
                    rgb: 0x0100_0000,
                },
            },
            Request {
                board: "BOARDA",
                capability: Capability::Servo,
                body: RequestBody::Power {
                    index: Index::Item(0),
                    on: true,
                },
            },
        ];
        for request in bad {
            assert_eq!(format(&request), None, "{request:?}");
        }
    }
}
