//! Protocol constants and the names that appear on the wire (`docs/model.md`,
//! `docs/serial.md`).

/// The protocol version this crate reads and writes.
pub const PROTOCOL_VERSION: u8 = 1;

/// The longest request line, checksum included, terminator not.
pub const MAX_REQUEST_LENGTH: usize = 63;
/// The longest reply line, checksum included, terminator not.
pub const MAX_REPLY_LENGTH: usize = 179;
/// The longest HERE line any board can send (`docs/serial.md`, worst-case
/// lengths), so a board can hold one back for its roll-call delay.
pub const MAX_HERE_LENGTH: usize = 108;

/// Board id: 1-6 characters.
pub const MAX_BOARD_ID_LENGTH: usize = 6;
/// Roll-call nonce: 1-4 characters.
pub const MAX_NONCE_LENGTH: usize = 4;
/// Capability name: 1-8 characters.
pub const MAX_CAPABILITY_NAME_LENGTH: usize = 8;
/// Board name.
pub const MAX_NAME_LENGTH: usize = 24;
/// Board type.
pub const MAX_BOARD_TYPE_LENGTH: usize = 16;
/// Firmware version.
pub const MAX_FIRMWARE_LENGTH: usize = 32;
/// A DESC line's text.
pub const MAX_DESCRIPTION_LENGTH: usize = 128;
/// Servo channel.
pub const MAX_CHANNEL_LENGTH: usize = 6;
/// Servo group.
pub const MAX_GROUP_LENGTH: usize = 28;
/// Servo label.
pub const MAX_LABEL_LENGTH: usize = 24;
/// A CMD record's command.
pub const MAX_COMMAND_LENGTH: usize = 63;
/// A command prefix: 1-16 characters.
pub const MAX_PREFIX_LENGTH: usize = 16;
/// The most command prefixes a board declares.
pub const MAX_PREFIXES: usize = 16;
/// A key or argument name: 1-16 characters.
pub const MAX_KEY_LENGTH: usize = 16;
/// A `CMD,ARG` default value.
pub const MAX_ARG_DEFAULT_LENGTH: usize = 24;
/// A `CMD,ARG` detail field (`|`-separated choices or unit).
pub const MAX_ARG_DETAIL_LENGTH: usize = 48;
/// A `TELEM,REC` unit string.
pub const MAX_TELEM_UNIT_LENGTH: usize = 8;
/// A `TELEM,REC`/`VAL` value string.
pub const MAX_TELEM_VALUE_LENGTH: usize = 24;
/// A `PARAM,REC`/`OPT`/`SET` value string.
pub const MAX_PARAM_VALUE_LENGTH: usize = 16;
/// A `WIFIAP,STAT` SSID.
pub const MAX_WIFI_AP_SSID_LENGTH: usize = 32;
/// A `WIFIAP,STAT` IP address.
pub const MAX_WIFI_AP_IP_LENGTH: usize = 39;
/// The highest item index.
pub const MAX_INDEX: u8 = 254;

/// Defines an enum of wire names with `name()` and `from_name()`.
macro_rules! named {
    ($(#[$meta:meta])* $name:ident { $($(#[$vmeta:meta])* $variant:ident = $text:literal,)* }) => {
        $(#[$meta])*
        #[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
        pub enum $name {
            $($(#[$vmeta])* $variant,)*
        }

        impl $name {
            /// Every value, in wire order.
            pub const ALL: &'static [$name] = &[$($name::$variant,)*];

            /// The name on the wire.
            #[must_use]
            pub const fn name(self) -> &'static str {
                match self {
                    $($name::$variant => $text,)*
                }
            }

            /// The value with this wire name.
            #[must_use]
            pub fn from_name(name: &str) -> Option<Self> {
                match name {
                    $($text => Some($name::$variant),)*
                    _ => None,
                }
            }
        }
    };
}

named! {
    /// The verb of a request.
    Verb {
        /// The roll call, or a ping of one board.
        Who = "WHO?",
        /// Discovery.
        CapsQuery = "CAPS?",
        /// List a capability's items.
        List = "LIST?",
        /// Change a servo setting.
        Set = "SET",
        /// Store the servo settings.
        Save = "SAVE",
        /// Restore servo settings to their defaults.
        Reset = "RESET",
        /// Move a servo.
        Move = "MOVE",
        /// Move multiple servos identified by a 32-bit bitmask.
        Moves = "MOVES",
        /// Move every servo to its closed position.
        Home = "HOME",
        /// Stop holding servos.
        Relax = "RELAX",
        /// Board-level emergency stop.
        Stop = "STOP",
        /// Reboot the board.
        Reboot = "REBOOT",
        /// List named modes for a light zone.
        Modes = "MODES?",
        /// Set power/blackout on a light zone.
        Power = "POWER",
        /// Set brightness on a light zone.
        Bright = "BRIGHT",
        /// Set RGB color on a light zone.
        Color = "COLOR",
        /// Set active mode on a light zone.
        Mode = "MODE",
        /// Move an axis by a signed relative delta.
        Rel = "REL",
        /// Set continuous velocity on an axis.
        Vel = "VEL",
        /// Poll compact live telemetry values.
        Poll = "POLL?",
        /// List allowed option values for an enum parameter.
        Opts = "OPTS?",
        /// Query Wi-Fi AP runtime status.
        Status = "STATUS?",
        /// Enable Wi-Fi AP at runtime.
        On = "ON",
        /// Disable Wi-Fi AP at runtime.
        Off = "OFF",
    }
}

named! {
    /// The kind of a reply line.
    ReplyKind {
        /// The answer to WHO?.
        Here = "HERE",
        /// The first line of discovery.
        Header = "HDR",
        /// A description.
        Description = "DESC",
        /// One capability in discovery.
        Capability = "CAP",
        /// One item of a list.
        Record = "REC",
        /// A write was carried out.
        Ok = "OK",
        /// A request couldn't be carried out.
        Error = "ERR",
        /// The last line of a list or discovery.
        End = "END",
        /// One command prefix the board acts on, in discovery.
        Prefix = "PREFIX",
        /// One parameter descriptor for a template command.
        Arg = "ARG",
        /// One named mode of a light zone.
        Mode = "MODE",
        /// Compact live reading of a telemetry channel.
        Val = "VAL",
        /// One allowed option value for an enum parameter.
        Opt = "OPT",
        /// Runtime Wi-Fi AP status.
        Stat = "STAT",
    }
}

named! {
    /// A servo setting that SET changes.
    ServoField {
        /// The closed position, in µs.
        Closed = "CLOSED",
        /// The open position, in µs.
        Open = "OPEN",
        /// The move time, in ms.
        Speed = "SPEED",
        /// Acceleration.
        Accel = "ACCEL",
        /// The label.
        Label = "LABEL",
        /// The group.
        Group = "GROUP",
    }
}

/// The capability field of a line. `Caps` is the roll call and discovery.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Capability {
    /// `CAPS`: the roll call and discovery.
    Caps,
    /// `SERVO`.
    Servo,
    /// `CMD`.
    Cmd,
    /// `SYS`: board-level control.
    Sys,
    /// `LIGHT`: lighting zones.
    Light,
    /// `AXIS`: non-servo actuators.
    Axis,
    /// `TELEM`: read-only live telemetry channels.
    Telem,
    /// `PARAM`: typed remote configuration parameters.
    Param,
    /// `WIFIAP`: Wi-Fi AP status and runtime ON/OFF control.
    WifiAp,
}

impl Capability {
    /// The name on the wire.
    #[must_use]
    pub const fn name(self) -> &'static str {
        match self {
            Capability::Caps => "CAPS",
            Capability::Servo => "SERVO",
            Capability::Cmd => "CMD",
            Capability::Sys => "SYS",
            Capability::Light => "LIGHT",
            Capability::Axis => "AXIS",
            Capability::Telem => "TELEM",
            Capability::Param => "PARAM",
            Capability::WifiAp => "WIFIAP",
        }
    }

    /// The capability with this wire name, or `None` for one this crate
    /// doesn't know.
    #[must_use]
    pub fn from_name(name: &str) -> Option<Self> {
        match name {
            "CAPS" => Some(Capability::Caps),
            "SERVO" => Some(Capability::Servo),
            "CMD" => Some(Capability::Cmd),
            "SYS" => Some(Capability::Sys),
            "LIGHT" => Some(Capability::Light),
            "AXIS" => Some(Capability::Axis),
            "TELEM" => Some(Capability::Telem),
            "PARAM" => Some(Capability::Param),
            "WIFIAP" => Some(Capability::WifiAp),
            _ => None,
        }
    }
}

/// The capabilities a board answers requests for.
#[allow(clippy::struct_excessive_bools)]
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct CapabilitySet {
    /// It answers SERVO requests.
    pub servo: bool,
    /// It answers CMD requests.
    pub cmd: bool,
    /// It answers SYS requests.
    pub sys: bool,
    /// It answers LIGHT requests.
    pub light: bool,
    /// It answers AXIS requests.
    pub axis: bool,
    /// It answers TELEM requests.
    pub telem: bool,
    /// It answers PARAM requests.
    pub param: bool,
    /// It answers WIFIAP requests.
    pub wifi_ap: bool,
}

impl CapabilitySet {
    /// Whether the board answers requests for `capability`.
    #[must_use]
    pub const fn contains(self, capability: Capability) -> bool {
        match capability {
            Capability::Caps => false,
            Capability::Servo => self.servo,
            Capability::Cmd => self.cmd,
            Capability::Sys => self.sys,
            Capability::Light => self.light,
            Capability::Axis => self.axis,
            Capability::Telem => self.telem,
            Capability::Param => self.param,
            Capability::WifiAp => self.wifi_ap,
        }
    }
}

/// A servo's state.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum ServoState {
    /// At rest.
    Idle,
    /// Moving.
    Moving,
    /// Held at its position.
    Held,
    /// In a fault.
    Fault,
    /// A state this crate doesn't know, read from a newer board. It can't be
    /// written.
    Unknown,
}

impl ServoState {
    /// The name on the wire, or `None` for `Unknown`.
    #[must_use]
    pub const fn name(self) -> Option<&'static str> {
        match self {
            ServoState::Idle => Some("idle"),
            ServoState::Moving => Some("moving"),
            ServoState::Held => Some("held"),
            ServoState::Fault => Some("fault"),
            ServoState::Unknown => None,
        }
    }

    /// The state with this wire name. A name this crate doesn't know reads as
    /// `Unknown`.
    #[must_use]
    pub fn from_name(name: &str) -> Self {
        match name {
            "idle" => ServoState::Idle,
            "moving" => ServoState::Moving,
            "held" => ServoState::Held,
            "fault" => ServoState::Fault,
            _ => ServoState::Unknown,
        }
    }
}

named! {
    /// Easing curve for `MOVE` and `MOVES`.
    #[derive(Default)]
    MoveEasing {
        /// Linear (default).
        #[default]
        Linear = "L",
        /// Quadratic ease-in.
        EaseIn = "I",
        /// Quadratic ease-out.
        EaseOut = "O",
        /// Quadratic ease-in-out.
        EaseInOut = "IO",
        /// Bounce ease-out.
        BounceOut = "B",
    }
}

/// A light zone's state.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub enum LightState {
    /// Turned off.
    #[default]
    Off,
    /// Turned on.
    On,
    /// In a fault.
    Fault,
    /// A state this crate doesn't know, read from a newer board. It can't be
    /// written.
    Unknown,
}

impl LightState {
    /// The name on the wire, or `None` for `Unknown`.
    #[must_use]
    pub const fn name(self) -> Option<&'static str> {
        match self {
            LightState::Off => Some("off"),
            LightState::On => Some("on"),
            LightState::Fault => Some("fault"),
            LightState::Unknown => None,
        }
    }

    /// The state with this wire name. Unknown names read as `Unknown`.
    #[must_use]
    pub fn from_name(name: &str) -> Self {
        match name {
            "off" => LightState::Off,
            "on" => LightState::On,
            "fault" => LightState::Fault,
            _ => LightState::Unknown,
        }
    }
}

/// Position/move unit for `AXIS`.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub enum AxisUnit {
    /// Percentage (`pct`).
    #[default]
    Percent,
    /// Degrees (`deg`).
    Degrees,
    /// Millimeters (`mm`).
    Millimeters,
    /// Encoder or motor steps (`steps`).
    Steps,
    /// A unit this crate doesn't know, read from a newer board. It can't be
    /// written.
    Unknown,
}

impl AxisUnit {
    /// The name on the wire, or `None` for `Unknown`.
    #[must_use]
    pub const fn name(self) -> Option<&'static str> {
        match self {
            AxisUnit::Percent => Some("pct"),
            AxisUnit::Degrees => Some("deg"),
            AxisUnit::Millimeters => Some("mm"),
            AxisUnit::Steps => Some("steps"),
            AxisUnit::Unknown => None,
        }
    }

    /// The unit with this wire name. Unknown names read as `Unknown`.
    #[must_use]
    pub fn from_name(name: &str) -> Self {
        match name {
            "pct" => AxisUnit::Percent,
            "deg" => AxisUnit::Degrees,
            "mm" => AxisUnit::Millimeters,
            "steps" => AxisUnit::Steps,
            _ => AxisUnit::Unknown,
        }
    }
}

/// An axis's state.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub enum AxisState {
    /// At rest.
    #[default]
    Idle,
    /// Moving to a target.
    Moving,
    /// Running a homing cycle.
    Homing,
    /// Spinning continuously.
    Spinning,
    /// Held at its position.
    Held,
    /// In a fault.
    Fault,
    /// Not yet homed.
    Unhomed,
    /// A state this crate doesn't know, read from a newer board. It can't be
    /// written.
    Unknown,
}

impl AxisState {
    /// The name on the wire, or `None` for `Unknown`.
    #[must_use]
    pub const fn name(self) -> Option<&'static str> {
        match self {
            AxisState::Idle => Some("idle"),
            AxisState::Moving => Some("moving"),
            AxisState::Homing => Some("homing"),
            AxisState::Spinning => Some("spinning"),
            AxisState::Held => Some("held"),
            AxisState::Fault => Some("fault"),
            AxisState::Unhomed => Some("unhomed"),
            AxisState::Unknown => None,
        }
    }

    /// The state with this wire name. Unknown names read as `Unknown`.
    #[must_use]
    pub fn from_name(name: &str) -> Self {
        match name {
            "idle" => AxisState::Idle,
            "moving" => AxisState::Moving,
            "homing" => AxisState::Homing,
            "spinning" => AxisState::Spinning,
            "held" => AxisState::Held,
            "fault" => AxisState::Fault,
            "unhomed" => AxisState::Unhomed,
            _ => AxisState::Unknown,
        }
    }
}

/// Parameter type for `CMD,ARG`.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub enum ArgType {
    /// Signed integer.
    #[default]
    Int,
    /// Boolean.
    Bool,
    /// Enumerated choices separated by `|`.
    Enum,
    /// RGB hex color.
    Rgb,
    /// Free text string.
    Str,
    /// A type this crate doesn't know, read from a newer board. It can't be
    /// written.
    Unknown,
}

impl ArgType {
    /// The name on the wire, or `None` for `Unknown`.
    #[must_use]
    pub const fn name(self) -> Option<&'static str> {
        match self {
            ArgType::Int => Some("int"),
            ArgType::Bool => Some("bool"),
            ArgType::Enum => Some("enum"),
            ArgType::Rgb => Some("rgb"),
            ArgType::Str => Some("str"),
            ArgType::Unknown => None,
        }
    }

    /// The type with this wire name. Unknown names read as `Unknown`.
    #[must_use]
    pub fn from_name(name: &str) -> Self {
        match name {
            "int" => ArgType::Int,
            "bool" => ArgType::Bool,
            "enum" => ArgType::Enum,
            "rgb" => ArgType::Rgb,
            "str" => ArgType::Str,
            _ => ArgType::Unknown,
        }
    }
}

/// Value type hint for `TELEM,REC`.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub enum TelemType {
    /// Integer value.
    #[default]
    Int,
    /// Decimal value.
    Dec,
    /// Boolean value (`0`/`1`).
    Bool,
    /// Free text value.
    Str,
    /// A type this crate doesn't know, read from a newer board. It can't be
    /// written.
    Unknown,
}

impl TelemType {
    /// The name on the wire, or `None` for `Unknown`.
    #[must_use]
    pub const fn name(self) -> Option<&'static str> {
        match self {
            TelemType::Int => Some("int"),
            TelemType::Dec => Some("dec"),
            TelemType::Bool => Some("bool"),
            TelemType::Str => Some("str"),
            TelemType::Unknown => None,
        }
    }

    /// The type with this wire name. Unknown names read as `Unknown`.
    #[must_use]
    pub fn from_name(name: &str) -> Self {
        match name {
            "int" => TelemType::Int,
            "dec" => TelemType::Dec,
            "bool" => TelemType::Bool,
            "str" => TelemType::Str,
            _ => TelemType::Unknown,
        }
    }
}

/// Parameter type for `PARAM,REC`.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub enum ParamType {
    /// Signed integer parameter.
    #[default]
    Int,
    /// Boolean parameter (`0`/`1`).
    Bool,
    /// Enumerated option parameter.
    Enum,
    /// Free text string parameter.
    Str,
    /// A type this crate doesn't know, read from a newer board. It can't be
    /// written.
    Unknown,
}

impl ParamType {
    /// The name on the wire, or `None` for `Unknown`.
    #[must_use]
    pub const fn name(self) -> Option<&'static str> {
        match self {
            ParamType::Int => Some("int"),
            ParamType::Bool => Some("bool"),
            ParamType::Enum => Some("enum"),
            ParamType::Str => Some("str"),
            ParamType::Unknown => None,
        }
    }

    /// The type with this wire name. Unknown names read as `Unknown`.
    #[must_use]
    pub fn from_name(name: &str) -> Self {
        match name {
            "int" => ParamType::Int,
            "bool" => ParamType::Bool,
            "enum" => ParamType::Enum,
            "str" => ParamType::Str,
            _ => ParamType::Unknown,
        }
    }
}

/// Runtime state of a board's Wi-Fi access point (`WIFIAP` v2).
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub enum WifiApState {
    /// Access point is disabled.
    #[default]
    Off,
    /// Access point is enabled.
    On,
    /// A state this crate doesn't know, read from a newer board. It can't be
    /// written.
    Unknown,
}

impl WifiApState {
    /// The name on the wire, or `None` for `Unknown`.
    #[must_use]
    pub const fn name(self) -> Option<&'static str> {
        match self {
            WifiApState::Off => Some("off"),
            WifiApState::On => Some("on"),
            WifiApState::Unknown => None,
        }
    }

    /// The state with this wire name. Unknown names read as `Unknown`.
    #[must_use]
    pub fn from_name(name: &str) -> Self {
        match name {
            "off" => WifiApState::Off,
            "on" => WifiApState::On,
            _ => WifiApState::Unknown,
        }
    }
}

named! {
    /// Why a request couldn't be carried out.
    ErrorReason {
        /// An unknown capability, verb or field.
        Unknown = "unknown",
        /// A malformed or missing field.
        Syntax = "syntax",
        /// No item at that index.
        Index = "index",
        /// A value out of its range.
        Range = "range",
        /// The servo is managed by the board.
        Managed = "managed",
        /// The setting can't be changed.
        Readonly = "readonly",
        /// Storing failed.
        Storage = "storage",
        /// The board's own stop or emergency stop is holding motion.
        Stopped = "stopped",
        /// A safety interlock prevented the action.
        Interlock = "interlock",
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn names_round_trip() {
        for &verb in Verb::ALL {
            assert_eq!(Verb::from_name(verb.name()), Some(verb));
        }
        for &kind in ReplyKind::ALL {
            assert_eq!(ReplyKind::from_name(kind.name()), Some(kind));
        }
        for &field in ServoField::ALL {
            assert_eq!(ServoField::from_name(field.name()), Some(field));
        }
        for &easing in MoveEasing::ALL {
            assert_eq!(MoveEasing::from_name(easing.name()), Some(easing));
        }
        assert_eq!(MoveEasing::default(), MoveEasing::Linear);
        assert_eq!(MoveEasing::from_name("o"), None);
        assert_eq!(MoveEasing::from_name("X"), None);
        assert_eq!(Verb::from_name("MOVES"), Some(Verb::Moves));
        for capability in [
            Capability::Caps,
            Capability::Servo,
            Capability::Cmd,
            Capability::Sys,
            Capability::Light,
            Capability::Axis,
            Capability::Telem,
            Capability::Param,
            Capability::WifiAp,
        ] {
            assert_eq!(Capability::from_name(capability.name()), Some(capability));
        }
        for state in [WifiApState::Off, WifiApState::On] {
            assert_eq!(WifiApState::from_name(state.name().unwrap()), state);
        }
        assert_eq!(WifiApState::Unknown.name(), None);
        assert_eq!(WifiApState::from_name("starting"), WifiApState::Unknown);
        for t in [TelemType::Int, TelemType::Dec, TelemType::Bool, TelemType::Str] {
            assert_eq!(TelemType::from_name(t.name().unwrap()), t);
        }
        assert_eq!(TelemType::Unknown.name(), None);
        assert_eq!(TelemType::from_name("float"), TelemType::Unknown);
        for t in [ParamType::Int, ParamType::Bool, ParamType::Enum, ParamType::Str] {
            assert_eq!(ParamType::from_name(t.name().unwrap()), t);
        }
        assert_eq!(ParamType::Unknown.name(), None);
        assert_eq!(ParamType::from_name("custom"), ParamType::Unknown);
        for unit in [
            AxisUnit::Percent,
            AxisUnit::Degrees,
            AxisUnit::Millimeters,
            AxisUnit::Steps,
        ] {
            assert_eq!(AxisUnit::from_name(unit.name().unwrap()), unit);
        }
        assert_eq!(AxisUnit::Unknown.name(), None);
        assert_eq!(AxisUnit::from_name("rad"), AxisUnit::Unknown);
        for state in [
            AxisState::Idle,
            AxisState::Moving,
            AxisState::Homing,
            AxisState::Spinning,
            AxisState::Held,
            AxisState::Fault,
            AxisState::Unhomed,
        ] {
            assert_eq!(AxisState::from_name(state.name().unwrap()), state);
        }
        assert_eq!(AxisState::Unknown.name(), None);
        assert_eq!(AxisState::from_name("stalled"), AxisState::Unknown);
        for state in [LightState::Off, LightState::On, LightState::Fault] {
            assert_eq!(LightState::from_name(state.name().unwrap()), state);
        }
        assert_eq!(LightState::Unknown.name(), None);
        assert_eq!(LightState::from_name("dimming"), LightState::Unknown);
        for arg_type in [
            ArgType::Int,
            ArgType::Bool,
            ArgType::Enum,
            ArgType::Rgb,
            ArgType::Str,
        ] {
            assert_eq!(ArgType::from_name(arg_type.name().unwrap()), arg_type);
        }
        assert_eq!(ArgType::Unknown.name(), None);
        assert_eq!(ArgType::from_name("custom"), ArgType::Unknown);
        assert_eq!(ErrorReason::from_name("interlock"), Some(ErrorReason::Interlock));
        for state in [
            ServoState::Idle,
            ServoState::Moving,
            ServoState::Held,
            ServoState::Fault,
        ] {
            assert_eq!(ServoState::from_name(state.name().unwrap()), state);
        }
        assert_eq!(ServoState::Unknown.name(), None);
        assert_eq!(ServoState::from_name("stalled"), ServoState::Unknown);
        assert_eq!(Verb::from_name("who?"), None);
        assert_eq!(Capability::from_name("LASER"), None);
        assert_eq!(ErrorReason::from_name("storage"), Some(ErrorReason::Storage));
        assert_eq!(ErrorReason::from_name("stopped"), Some(ErrorReason::Stopped));
        assert_eq!(ErrorReason::from_name("busy"), None);
    }

    #[test]
    fn capability_sets() {
        let servo = CapabilitySet {
            servo: true,
            ..CapabilitySet::default()
        };
        assert!(servo.contains(Capability::Servo));
        assert!(!servo.contains(Capability::Cmd));
        assert!(!servo.contains(Capability::Sys));
        assert!(!servo.contains(Capability::Light));
        assert!(!servo.contains(Capability::Axis));
        assert!(!servo.contains(Capability::Telem));
        assert!(!servo.contains(Capability::Param));
        assert!(!servo.contains(Capability::WifiAp));
        assert!(!servo.contains(Capability::Caps));
        assert!(
            CapabilitySet {
                cmd: true,
                ..CapabilitySet::default()
            }
            .contains(Capability::Cmd)
        );
        assert!(
            CapabilitySet {
                sys: true,
                ..CapabilitySet::default()
            }
            .contains(Capability::Sys)
        );
        assert!(
            CapabilitySet {
                light: true,
                ..CapabilitySet::default()
            }
            .contains(Capability::Light)
        );
        assert!(
            CapabilitySet {
                axis: true,
                ..CapabilitySet::default()
            }
            .contains(Capability::Axis)
        );
        assert!(
            CapabilitySet {
                telem: true,
                ..CapabilitySet::default()
            }
            .contains(Capability::Telem)
        );
        assert!(
            CapabilitySet {
                param: true,
                ..CapabilitySet::default()
            }
            .contains(Capability::Param)
        );
        assert!(
            CapabilitySet {
                wifi_ap: true,
                ..CapabilitySet::default()
            }
            .contains(Capability::WifiAp)
        );
    }
}
