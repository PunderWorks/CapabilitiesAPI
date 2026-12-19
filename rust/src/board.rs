//! The board side of CAPI: answers requests from the board's own description
//! and its servo and command handlers (`docs/serial.md`, `docs/boards.md`).
//!
//! A [`Board`] is link-independent and keeps no state between the lines of
//! one reply: line N of a reply is rebuilt on demand, as CAN paging needs. A
//! link adapter reads request lines and sends what [`Board::answer`] returns.

use crate::protocol::{
    Capability, CapabilitySet, ErrorReason, MAX_INDEX, MAX_NONCE_LENGTH, MAX_PREFIXES, MoveEasing,
    PROTOCOL_VERSION, ParamType,
};
use crate::reply::{
    AxisRecord, BoardInfo, CapabilityEntry, CommandArgRecord, CommandRecord, LightModeRecord, LightRecord,
    ParamOptionRecord, ParamRecord, Reply, ReplyBody, ServoRecord, TelemRecord, TelemValRecord, WifiApStatus,
    format_reply,
};
use crate::request::{
    Index, LightModeTarget, MoveTarget, ParsedRequest, Request, RequestBody, ServoSetting, parse_request,
};
use crate::text::parse_signed_decimal;

const CAPABILITY_VERSION: u8 = 1;

/// A MOVE or MOVES, after the board has checked it against the servo ends.
///
/// For `MOVES` with `percent` set to `Some`, `us` is `0` and each servo
/// computes its own pulse width with [`percent_to_us`].
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct ServoMove {
    /// The target pulse width, between `closed_us` and `open_us` (or `0` for
    /// a percentage `MOVES`).
    pub us: u16,
    /// The percentage the request gave, if it gave one (0-100).
    pub percent: Option<u8>,
    /// How long the move takes, when the request overrides `speed_ms`.
    pub ms: Option<u16>,
    /// The easing curve (defaults to [`MoveEasing::Linear`]).
    pub easing: MoveEasing,
}

/// The board's servos. Implemented by the board's firmware.
pub trait ServoHandler {
    /// How many servos there are.
    fn servo_count(&self) -> u8;
    /// Servo `index` (always below [`servo_count`](Self::servo_count)). The
    /// board fills in the record's `index` itself.
    fn servo_record(&self, index: u8) -> ServoRecord<'_>;
    /// SET: changes one live setting of servo `index`. The board has already
    /// checked the index, and that the servo isn't managed.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives, e.g. [`ErrorReason::Readonly`].
    fn set_servo(&mut self, index: u8, setting: ServoSetting<'_>) -> Result<(), ErrorReason>;
    /// MOVE. A panel (flag `P`) runs its close or open action for 0 % and
    /// 100 %. The board has checked the index, the ends and that the servo
    /// isn't managed.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives, e.g. [`ErrorReason::Stopped`] while
    /// the board's stop holds motion.
    fn move_servo(&mut self, index: u8, servo_move: ServoMove) -> Result<(), ErrorReason>;
    /// MOVES: moves every servo whose bit is set in `mask` (bit `i` = servo
    /// `i`). For a percentage move, `servo_move.us` is `0` and each servo
    /// converts `percent` against its own ends. The default calls
    /// [`move_servo`](Self::move_servo) for each targeted servo in order.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives, e.g. [`ErrorReason::Stopped`] while
    /// the board's stop holds motion.
    fn move_servos(&mut self, mask: u32, servo_move: ServoMove) -> Result<(), ErrorReason> {
        for i in 0..32u8 {
            if mask & (1u32 << i) == 0 {
                continue;
            }
            let mut single = servo_move;
            if let Some(percent) = servo_move.percent {
                let servo = self.servo_record(i);
                single.us = percent_to_us(&servo, percent);
            }
            self.move_servo(i, single)?;
        }
        Ok(())
    }
    /// HOME: moves every servo that isn't managed to closed.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn home_servos(&mut self) -> Result<(), ErrorReason>;
    /// RELAX one servo, or all of them.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn relax_servos(&mut self, index: Index) -> Result<(), ErrorReason>;
    /// RESET one servo's settings to the firmware defaults, or every servo's.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn reset_servos(&mut self, index: Index) -> Result<(), ErrorReason>;
    /// SAVE: writes every live setting to storage.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives, usually [`ErrorReason::Storage`].
    fn save_servos(&mut self) -> Result<(), ErrorReason>;
}

/// The board's serial commands. Implemented by the board's firmware.
pub trait CommandHandler {
    /// How many commands there are.
    fn command_count(&self) -> u8;
    /// Command `index` and its description (empty for none). The board fills
    /// in the record's `index` itself.
    fn command_record(&self, index: u8) -> (CommandRecord<'_>, &str);
    /// How many parameter descriptors (`CMD,ARG`) command `index` has.
    fn command_arg_count(&self, _index: u8) -> u8 {
        0
    }
    /// Parameter descriptor `arg_index` for command `index`. The board fills
    /// in `command_index` and `arg_index` itself.
    fn command_arg(&self, _index: u8, _arg_index: u8) -> CommandArgRecord<'_> {
        CommandArgRecord::default()
    }
}

/// Board-level control (`SYS` v1): `STOP`, `SAVE`, `RESET`, `REBOOT`.
pub trait SystemHandler {
    /// `SYS,STOP`: board-level emergency stop.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn stop_board(&mut self) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `SYS,SAVE`: writes live settings to storage.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn save_board(&mut self) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `SYS,RESET`: restores board defaults live.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn reset_board(&mut self) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `SYS,REBOOT`: reboots the board after replying `OK`.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn reboot_board(&mut self) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
}

/// A board with no servos. It can't be built, so a `Board` with it never has
/// servos.
#[derive(Debug)]
pub enum NoServos {}

impl ServoHandler for NoServos {
    fn servo_count(&self) -> u8 {
        match *self {}
    }
    fn servo_record(&self, _: u8) -> ServoRecord<'_> {
        match *self {}
    }
    fn set_servo(&mut self, _: u8, _: ServoSetting<'_>) -> Result<(), ErrorReason> {
        match *self {}
    }
    fn move_servo(&mut self, _: u8, _: ServoMove) -> Result<(), ErrorReason> {
        match *self {}
    }
    fn move_servos(&mut self, _: u32, _: ServoMove) -> Result<(), ErrorReason> {
        match *self {}
    }
    fn home_servos(&mut self) -> Result<(), ErrorReason> {
        match *self {}
    }
    fn relax_servos(&mut self, _: Index) -> Result<(), ErrorReason> {
        match *self {}
    }
    fn reset_servos(&mut self, _: Index) -> Result<(), ErrorReason> {
        match *self {}
    }
    fn save_servos(&mut self) -> Result<(), ErrorReason> {
        match *self {}
    }
}

/// A board with no commands. It can't be built, so a `Board` with it never
/// has commands.
#[derive(Debug)]
pub enum NoCommands {}

impl CommandHandler for NoCommands {
    fn command_count(&self) -> u8 {
        match *self {}
    }
    fn command_record(&self, _: u8) -> (CommandRecord<'_>, &str) {
        match *self {}
    }
}

/// A board with no `SYS` handler. It can't be built.
#[derive(Debug)]
pub enum NoSystem {}

impl SystemHandler for NoSystem {
    fn stop_board(&mut self) -> Result<(), ErrorReason> {
        match *self {}
    }
    fn save_board(&mut self) -> Result<(), ErrorReason> {
        match *self {}
    }
    fn reset_board(&mut self) -> Result<(), ErrorReason> {
        match *self {}
    }
    fn reboot_board(&mut self) -> Result<(), ErrorReason> {
        match *self {}
    }
}

impl<T: ServoHandler + ?Sized> ServoHandler for &mut T {
    fn servo_count(&self) -> u8 {
        (**self).servo_count()
    }
    fn servo_record(&self, index: u8) -> ServoRecord<'_> {
        (**self).servo_record(index)
    }
    fn set_servo(&mut self, index: u8, setting: ServoSetting<'_>) -> Result<(), ErrorReason> {
        (**self).set_servo(index, setting)
    }
    fn move_servo(&mut self, index: u8, servo_move: ServoMove) -> Result<(), ErrorReason> {
        (**self).move_servo(index, servo_move)
    }
    fn move_servos(&mut self, mask: u32, servo_move: ServoMove) -> Result<(), ErrorReason> {
        (**self).move_servos(mask, servo_move)
    }
    fn home_servos(&mut self) -> Result<(), ErrorReason> {
        (**self).home_servos()
    }
    fn relax_servos(&mut self, index: Index) -> Result<(), ErrorReason> {
        (**self).relax_servos(index)
    }
    fn reset_servos(&mut self, index: Index) -> Result<(), ErrorReason> {
        (**self).reset_servos(index)
    }
    fn save_servos(&mut self) -> Result<(), ErrorReason> {
        (**self).save_servos()
    }
}

impl<T: CommandHandler + ?Sized> CommandHandler for &T {
    fn command_count(&self) -> u8 {
        (**self).command_count()
    }
    fn command_record(&self, index: u8) -> (CommandRecord<'_>, &str) {
        (**self).command_record(index)
    }
    fn command_arg_count(&self, index: u8) -> u8 {
        (**self).command_arg_count(index)
    }
    fn command_arg(&self, index: u8, arg_index: u8) -> CommandArgRecord<'_> {
        (**self).command_arg(index, arg_index)
    }
}

impl<T: SystemHandler + ?Sized> SystemHandler for &mut T {
    fn stop_board(&mut self) -> Result<(), ErrorReason> {
        (**self).stop_board()
    }
    fn save_board(&mut self) -> Result<(), ErrorReason> {
        (**self).save_board()
    }
    fn reset_board(&mut self) -> Result<(), ErrorReason> {
        (**self).reset_board()
    }
    fn reboot_board(&mut self) -> Result<(), ErrorReason> {
        (**self).reboot_board()
    }
}

/// Lighting zones (`LIGHT` v1): power/blackout, brightness, RGB color, modes.
pub trait LightHandler {
    /// How many light zones there are.
    fn light_count(&self) -> u8;
    /// Zone `index` (always below [`light_count`](Self::light_count)). The
    /// board fills in the record's `index` itself.
    fn light_record(&self, index: u8) -> LightRecord<'_>;
    /// Name of mode `mode_index` on zone `index`.
    #[allow(clippy::unnecessary_literal_bound)]
    fn light_mode_name(&self, _index: u8, _mode_index: u8) -> &str {
        ""
    }
    /// `LIGHT,POWER`: turns zone `index` (or all) off/on.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn set_light_power(&mut self, _index: Index, _on: bool) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `LIGHT,BRIGHT`: sets brightness (`0..=100`) on zone `index` (or all).
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn set_light_brightness(&mut self, _index: Index, _percent: u8) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `LIGHT,COLOR`: sets RGB color on zone `index` (or all).
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn set_light_color(&mut self, _index: Index, _rgb: u32) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `LIGHT,MODE`: selects a mode or random mode on zone `index`.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn set_light_mode(&mut self, _index: u8, _mode: LightModeTarget) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
}

/// A board with no `LIGHT` handler. It can't be built.
#[derive(Debug)]
pub enum NoLights {}

impl LightHandler for NoLights {
    fn light_count(&self) -> u8 {
        match *self {}
    }
    fn light_record(&self, _: u8) -> LightRecord<'_> {
        match *self {}
    }
}

impl<T: LightHandler + ?Sized> LightHandler for &mut T {
    fn light_count(&self) -> u8 {
        (**self).light_count()
    }
    fn light_record(&self, index: u8) -> LightRecord<'_> {
        (**self).light_record(index)
    }
    fn light_mode_name(&self, index: u8, mode_index: u8) -> &str {
        (**self).light_mode_name(index, mode_index)
    }
    fn set_light_power(&mut self, index: Index, on: bool) -> Result<(), ErrorReason> {
        (**self).set_light_power(index, on)
    }
    fn set_light_brightness(&mut self, index: Index, percent: u8) -> Result<(), ErrorReason> {
        (**self).set_light_brightness(index, percent)
    }
    fn set_light_color(&mut self, index: Index, rgb: u32) -> Result<(), ErrorReason> {
        (**self).set_light_color(index, rgb)
    }
    fn set_light_mode(&mut self, index: u8, mode: LightModeTarget) -> Result<(), ErrorReason> {
        (**self).set_light_mode(index, mode)
    }
}

/// Non-servo actuators (`AXIS` v1): encoder-tracked motors, lifters, rotary axes.
pub trait AxisHandler {
    /// How many axes there are.
    fn axis_count(&self) -> u8;
    /// Axis `index` (always below [`axis_count`](Self::axis_count)). The board
    /// fills in the record's `index` itself.
    fn axis_record(&self, index: u8) -> AxisRecord<'_>;
    /// `AXIS,MOVE`: moves axis `index` to signed absolute `target`.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn move_axis(&mut self, _index: u8, _target: i32, _speed: Option<u8>) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `AXIS,REL`: moves axis `index` by signed relative `delta`.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn move_axis_rel(&mut self, _index: u8, _delta: i32, _speed: Option<u8>) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `AXIS,VEL`: sets continuous velocity (`-100..=100`) on axis `index`.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn set_axis_velocity(&mut self, _index: u8, _speed: i8) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `AXIS,HOME`: homes axis `index` or all homeable non-managed axes.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn home_axis(&mut self, _index: Index) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `AXIS,STOP`: stops axis `index` or all axes.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn stop_axis(&mut self, _index: Index) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
}

/// A board with no `AXIS` handler. It can't be built.
#[derive(Debug)]
pub enum NoAxes {}

impl AxisHandler for NoAxes {
    fn axis_count(&self) -> u8 {
        match *self {}
    }
    fn axis_record(&self, _: u8) -> AxisRecord<'_> {
        match *self {}
    }
}

impl<T: AxisHandler + ?Sized> AxisHandler for &mut T {
    fn axis_count(&self) -> u8 {
        (**self).axis_count()
    }
    fn axis_record(&self, index: u8) -> AxisRecord<'_> {
        (**self).axis_record(index)
    }
    fn move_axis(&mut self, index: u8, target: i32, speed: Option<u8>) -> Result<(), ErrorReason> {
        (**self).move_axis(index, target, speed)
    }
    fn move_axis_rel(&mut self, index: u8, delta: i32, speed: Option<u8>) -> Result<(), ErrorReason> {
        (**self).move_axis_rel(index, delta, speed)
    }
    fn set_axis_velocity(&mut self, index: u8, speed: i8) -> Result<(), ErrorReason> {
        (**self).set_axis_velocity(index, speed)
    }
    fn home_axis(&mut self, index: Index) -> Result<(), ErrorReason> {
        (**self).home_axis(index)
    }
    fn stop_axis(&mut self, index: Index) -> Result<(), ErrorReason> {
        (**self).stop_axis(index)
    }
}

/// Read-only live telemetry channels (`TELEM` v1).
pub trait TelemHandler {
    /// How many telemetry channels there are.
    fn telem_count(&self) -> u8;
    /// Channel `index` (always below [`telem_count`](Self::telem_count)). The
    /// board fills in the record's `index` itself.
    fn telem_record(&self, index: u8) -> TelemRecord<'_>;
}

/// A board with no `TELEM` handler. It can't be built.
#[derive(Debug)]
pub enum NoTelem {}

impl TelemHandler for NoTelem {
    fn telem_count(&self) -> u8 {
        match *self {}
    }
    fn telem_record(&self, _: u8) -> TelemRecord<'_> {
        match *self {}
    }
}

impl<T: TelemHandler + ?Sized> TelemHandler for &T {
    fn telem_count(&self) -> u8 {
        (**self).telem_count()
    }
    fn telem_record(&self, index: u8) -> TelemRecord<'_> {
        (**self).telem_record(index)
    }
}

/// Generic typed remote configuration parameters (`PARAM` v1).
pub trait ParamHandler {
    /// How many parameters there are.
    fn param_count(&self) -> u8;
    /// Parameter `index` (always below [`param_count`](Self::param_count)).
    /// The board fills in the record's `index` itself.
    fn param_record(&self, index: u8) -> ParamRecord<'_>;
    /// Allowed option `opt_index` for enum parameter `index`.
    #[allow(clippy::unnecessary_literal_bound)]
    fn param_option(&self, _index: u8, _opt_index: u8) -> &str {
        ""
    }
    /// `PARAM,SET`: changes live value of parameter `index`.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn set_param(&mut self, _index: u8, _value: &str) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `PARAM,SAVE`: saves live parameters to persistent storage.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn save_params(&mut self) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
    /// `PARAM,RESET`: restores defaults for parameter `index` or all.
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn reset_params(&mut self, _index: Index) -> Result<(), ErrorReason> {
        Err(ErrorReason::Unknown)
    }
}

/// A board with no `PARAM` handler. It can't be built.
#[derive(Debug)]
pub enum NoParams {}

impl ParamHandler for NoParams {
    fn param_count(&self) -> u8 {
        match *self {}
    }
    fn param_record(&self, _: u8) -> ParamRecord<'_> {
        match *self {}
    }
}

impl<T: ParamHandler + ?Sized> ParamHandler for &mut T {
    fn param_count(&self) -> u8 {
        (**self).param_count()
    }
    fn param_record(&self, index: u8) -> ParamRecord<'_> {
        (**self).param_record(index)
    }
    fn param_option(&self, index: u8, opt_index: u8) -> &str {
        (**self).param_option(index, opt_index)
    }
    fn set_param(&mut self, index: u8, value: &str) -> Result<(), ErrorReason> {
        (**self).set_param(index, value)
    }
    fn save_params(&mut self) -> Result<(), ErrorReason> {
        (**self).save_params()
    }
    fn reset_params(&mut self, index: Index) -> Result<(), ErrorReason> {
        (**self).reset_params(index)
    }
}

/// Wi-Fi access point status and runtime ON/OFF control (`WIFIAP` v2).
pub trait WifiApHandler {
    /// Current runtime AP state, SSID, and optional IP.
    fn wifi_ap_status(&self) -> WifiApStatus<'_>;
    /// Enables or disables the `SoftAP` at runtime without persisting to flash
    /// or changing `config_rev`/`dirty`. Default refuses with
    /// [`ErrorReason::Readonly`].
    ///
    /// # Errors
    ///
    /// The reason the ERR reply gives.
    fn set_wifi_ap_enabled(&mut self, _enabled: bool) -> Result<(), ErrorReason> {
        Err(ErrorReason::Readonly)
    }
}

/// A board with no `WIFIAP` v2 handler. It can't be built.
#[derive(Debug)]
pub enum NoWifiAp {}

impl WifiApHandler for NoWifiAp {
    fn wifi_ap_status(&self) -> WifiApStatus<'_> {
        match *self {}
    }
}

impl<T: WifiApHandler + ?Sized> WifiApHandler for &mut T {
    fn wifi_ap_status(&self) -> WifiApStatus<'_> {
        (**self).wifi_ap_status()
    }
    fn set_wifi_ap_enabled(&mut self, enabled: bool) -> Result<(), ErrorReason> {
        (**self).set_wifi_ap_enabled(enabled)
    }
}

/// Capabilities that are only flags (`docs/model.md`, "Capabilities").
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct FlagCapabilities {
    /// `OTA`: firmware updates over the air.
    pub ota: bool,
    /// `CANFW`: firmware updates over CAN.
    pub can_firmware: bool,
    /// `WIFIAP`: a Wi-Fi access point.
    pub wifi_ap: bool,
}

/// What a board says about itself.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct BoardDescription<'d> {
    /// 1-6 characters, A-Z0-9.
    pub id: &'d str,
    /// 1-24 characters.
    pub name: &'d str,
    /// 1-16 characters, e.g. `ESP32-C5`.
    pub board_type: &'d str,
    /// 1-32 characters; should change on every build.
    pub firmware: &'d str,
    /// `YYYY-MM-DD`, or empty if unknown.
    pub firmware_date: &'d str,
    /// 0-128 characters, or empty for none.
    pub description: &'d str,
    /// The flag capabilities.
    pub flags: FlagCapabilities,
    /// The command prefixes the board acts on, e.g. `["DM:", "#AP"]`.
    /// Discovery reports the first [`MAX_PREFIXES`], each 1-16 printable
    /// characters with no comma or space.
    pub command_prefixes: &'d [&'d str],
}

/// One line of an answer.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Answer {
    /// Characters written; 0 means send nothing for this line.
    pub length: usize,
    /// The reply has another line: ask for `line_index + 1`.
    pub more: bool,
    /// A HERE for WHO?: on serial, send it after a random 0-250 ms.
    pub roll_call: bool,
}

/// Answers CAPI requests for one board.
#[derive(Debug)]
pub struct Board<
    'd,
    S = NoServos,
    C = NoCommands,
    Y = NoSystem,
    L = NoLights,
    A = NoAxes,
    T = NoTelem,
    P = NoParams,
    W = NoWifiAp,
> {
    description: BoardDescription<'d>,
    servos: Option<S>,
    commands: Option<C>,
    system: Option<Y>,
    lights: Option<L>,
    axes: Option<A>,
    telem: Option<T>,
    params: Option<P>,
    wifi_ap: Option<W>,
    prefix_flags: &'d [&'d str],
    config_rev: u16,
    dirty: bool,
    last_nonce: [u8; MAX_NONCE_LENGTH],
    last_nonce_length: usize,
}

impl<'d> Board<'d> {
    /// A board with no handlers.
    /// `config_rev` is where `config_rev` starts: the value kept in storage,
    /// or a random one when the board can't keep it (`docs/model.md`).
    #[must_use]
    pub fn new(description: BoardDescription<'d>, config_rev: u16) -> Self {
        Board {
            description,
            servos: None,
            commands: None,
            system: None,
            lights: None,
            axes: None,
            telem: None,
            params: None,
            wifi_ap: None,
            prefix_flags: &[],
            config_rev,
            dirty: false,
            last_nonce: [0; MAX_NONCE_LENGTH],
            last_nonce_length: 0,
        }
    }
}

impl<
    'd,
    S: ServoHandler,
    C: CommandHandler,
    Y: SystemHandler,
    L: LightHandler,
    A: AxisHandler,
    T: TelemHandler,
    P: ParamHandler,
    W: WifiApHandler,
> Board<'d, S, C, Y, L, A, T, P, W>
{
    /// The same board, with servos: SERVO is reported and answered.
    pub fn with_servos<N: ServoHandler>(self, servos: N) -> Board<'d, N, C, Y, L, A, T, P, W> {
        Board {
            description: self.description,
            servos: Some(servos),
            commands: self.commands,
            system: self.system,
            lights: self.lights,
            axes: self.axes,
            telem: self.telem,
            params: self.params,
            wifi_ap: self.wifi_ap,
            prefix_flags: self.prefix_flags,
            config_rev: self.config_rev,
            dirty: self.dirty,
            last_nonce: self.last_nonce,
            last_nonce_length: self.last_nonce_length,
        }
    }

    /// The same board, with commands: CMD is reported and answered.
    pub fn with_commands<N: CommandHandler>(self, commands: N) -> Board<'d, S, N, Y, L, A, T, P, W> {
        Board {
            description: self.description,
            servos: self.servos,
            commands: Some(commands),
            system: self.system,
            lights: self.lights,
            axes: self.axes,
            telem: self.telem,
            params: self.params,
            wifi_ap: self.wifi_ap,
            prefix_flags: self.prefix_flags,
            config_rev: self.config_rev,
            dirty: self.dirty,
            last_nonce: self.last_nonce,
            last_nonce_length: self.last_nonce_length,
        }
    }

    /// The same board, with a `SYS` v1 handler.
    pub fn with_system<N: SystemHandler>(self, system: N) -> Board<'d, S, C, N, L, A, T, P, W> {
        Board {
            description: self.description,
            servos: self.servos,
            commands: self.commands,
            system: Some(system),
            lights: self.lights,
            axes: self.axes,
            telem: self.telem,
            params: self.params,
            wifi_ap: self.wifi_ap,
            prefix_flags: self.prefix_flags,
            config_rev: self.config_rev,
            dirty: self.dirty,
            last_nonce: self.last_nonce,
            last_nonce_length: self.last_nonce_length,
        }
    }

    /// The same board, with a `LIGHT` v1 handler.
    pub fn with_lights<N: LightHandler>(self, lights: N) -> Board<'d, S, C, Y, N, A, T, P, W> {
        Board {
            description: self.description,
            servos: self.servos,
            commands: self.commands,
            system: self.system,
            lights: Some(lights),
            axes: self.axes,
            telem: self.telem,
            params: self.params,
            wifi_ap: self.wifi_ap,
            prefix_flags: self.prefix_flags,
            config_rev: self.config_rev,
            dirty: self.dirty,
            last_nonce: self.last_nonce,
            last_nonce_length: self.last_nonce_length,
        }
    }

    /// The same board, with an `AXIS` v1 handler.
    pub fn with_axes<N: AxisHandler>(self, axes: N) -> Board<'d, S, C, Y, L, N, T, P, W> {
        Board {
            description: self.description,
            servos: self.servos,
            commands: self.commands,
            system: self.system,
            lights: self.lights,
            axes: Some(axes),
            telem: self.telem,
            params: self.params,
            wifi_ap: self.wifi_ap,
            prefix_flags: self.prefix_flags,
            config_rev: self.config_rev,
            dirty: self.dirty,
            last_nonce: self.last_nonce,
            last_nonce_length: self.last_nonce_length,
        }
    }

    /// The same board, with a `TELEM` v1 handler.
    pub fn with_telem<N: TelemHandler>(self, telem: N) -> Board<'d, S, C, Y, L, A, N, P, W> {
        Board {
            description: self.description,
            servos: self.servos,
            commands: self.commands,
            system: self.system,
            lights: self.lights,
            axes: self.axes,
            telem: Some(telem),
            params: self.params,
            wifi_ap: self.wifi_ap,
            prefix_flags: self.prefix_flags,
            config_rev: self.config_rev,
            dirty: self.dirty,
            last_nonce: self.last_nonce,
            last_nonce_length: self.last_nonce_length,
        }
    }

    /// The telemetry handler, if the board has one.
    pub fn telem(&self) -> Option<&T> {
        self.telem.as_ref()
    }

    /// The telemetry handler, if the board has one, to inspect or update.
    pub fn telem_mut(&mut self) -> Option<&mut T> {
        self.telem.as_mut()
    }

    /// The same board, with a `PARAM` v1 handler.
    pub fn with_params<N: ParamHandler>(self, params: N) -> Board<'d, S, C, Y, L, A, T, N, W> {
        Board {
            description: self.description,
            servos: self.servos,
            commands: self.commands,
            system: self.system,
            lights: self.lights,
            axes: self.axes,
            telem: self.telem,
            params: Some(params),
            wifi_ap: self.wifi_ap,
            prefix_flags: self.prefix_flags,
            config_rev: self.config_rev,
            dirty: self.dirty,
            last_nonce: self.last_nonce,
            last_nonce_length: self.last_nonce_length,
        }
    }

    /// The same board, with a `WIFIAP` v2 handler (reports `CAP,WIFIAP,2` and
    /// suppresses the `flags.wifi_ap` v1 flag line).
    pub fn with_wifi_ap<N: WifiApHandler>(self, wifi_ap: N) -> Board<'d, S, C, Y, L, A, T, P, N> {
        Board {
            description: self.description,
            servos: self.servos,
            commands: self.commands,
            system: self.system,
            lights: self.lights,
            axes: self.axes,
            telem: self.telem,
            params: self.params,
            wifi_ap: Some(wifi_ap),
            prefix_flags: self.prefix_flags,
            config_rev: self.config_rev,
            dirty: self.dirty,
            last_nonce: self.last_nonce,
            last_nonce_length: self.last_nonce_length,
        }
    }

    /// The Wi-Fi AP handler, if the board has one.
    pub fn wifi_ap(&self) -> Option<&W> {
        self.wifi_ap.as_ref()
    }

    /// The Wi-Fi AP handler, if the board has one, to inspect or update.
    pub fn wifi_ap_mut(&mut self) -> Option<&mut W> {
        self.wifi_ap.as_mut()
    }

    /// The parameter handler, if the board has one.
    pub fn params(&self) -> Option<&P> {
        self.params.as_ref()
    }

    /// The parameter handler, if the board has one, to inspect or update.
    pub fn params_mut(&mut self) -> Option<&mut P> {
        self.params.as_mut()
    }

    /// The axis handler, if the board has one.
    pub fn axes(&self) -> Option<&A> {
        self.axes.as_ref()
    }

    /// The axis handler, if the board has one, to inspect or update.
    pub fn axes_mut(&mut self) -> Option<&mut A> {
        self.axes.as_mut()
    }

    /// The light handler, if the board has one.
    pub fn lights(&self) -> Option<&L> {
        self.lights.as_ref()
    }

    /// The light handler, if the board has one, to inspect or update.
    pub fn lights_mut(&mut self) -> Option<&mut L> {
        self.lights.as_mut()
    }

    /// Sets optional flags aligned with `description.command_prefixes`.
    #[must_use]
    pub fn with_prefix_flags(mut self, flags: &'d [&'d str]) -> Self {
        self.prefix_flags = flags;
        self
    }

    /// The system handler, if the board has one.
    pub fn system(&self) -> Option<&Y> {
        self.system.as_ref()
    }

    /// The system handler, if the board has one, to inspect or update.
    pub fn system_mut(&mut self) -> Option<&mut Y> {
        self.system.as_mut()
    }

    /// The servo handler, if the board has one.
    pub fn servos(&self) -> Option<&S> {
        self.servos.as_ref()
    }

    /// The servo handler, if the board has one, to change outside CAPI.
    pub fn servos_mut(&mut self) -> Option<&mut S> {
        self.servos.as_mut()
    }

    /// The command handler, if the board has one.
    pub fn commands(&self) -> Option<&C> {
        self.commands.as_ref()
    }

    /// The command handler, if the board has one, to change outside CAPI.
    pub fn commands_mut(&mut self) -> Option<&mut C> {
        self.commands.as_mut()
    }

    /// The board's description.
    pub fn description(&self) -> &BoardDescription<'d> {
        &self.description
    }

    /// The current `config_rev`.
    pub fn config_rev(&self) -> u16 {
        self.config_rev
    }

    /// Settings changed since the last SAVE.
    pub fn dirty(&self) -> bool {
        self.dirty
    }

    /// Settings changed outside CAPI, for example from the board's web page:
    /// bumps `config_rev` and sets `dirty`. SET and RESET call it.
    pub fn settings_changed(&mut self) {
        self.config_rev = self.config_rev.wrapping_add(1);
        self.dirty = true;
    }

    /// Settings were written to storage: clears `dirty`. SAVE calls it.
    pub fn settings_saved(&mut self) {
        self.dirty = false;
    }

    fn capabilities(&self) -> CapabilitySet {
        CapabilitySet {
            servo: self.servos.is_some(),
            cmd: self.commands.is_some(),
            sys: self.system.is_some(),
            light: self.lights.is_some(),
            axis: self.axes.is_some(),
            telem: self.telem.is_some(),
            param: self.params.is_some(),
            wifi_ap: self.wifi_ap.is_some(),
        }
    }

    /// Parses a request line using this board's id and supported capabilities.
    #[must_use]
    pub fn parse<'a>(&self, line: &'a [u8]) -> ParsedRequest<'a> {
        parse_request(line, self.description.id, self.capabilities())
    }

    /// Answers one request line, without its terminator, writing reply line
    /// `line_index` into `out` ([`MAX_REPLY_LENGTH`](crate::MAX_REPLY_LENGTH)
    /// bytes is always enough). Line 0 carries out the request; a write is
    /// carried out only then. Ask for 1, 2 and on while `more` is true.
    pub fn answer(&mut self, line: &[u8], line_index: u8, out: &mut [u8]) -> Answer {
        let request = match self.parse(line) {
            ParsedRequest::Error(error) if line_index == 0 => {
                let body = ReplyBody::Error {
                    verb: error.verb_name,
                    index: error.index,
                    reason: error.reason.name(),
                };
                return self.write(error.capability_name, body, false, out);
            }
            ParsedRequest::Ignore | ParsedRequest::Error(_) => return Answer::default(),
            ParsedRequest::Request(request) => request,
        };
        match request.body {
            RequestBody::Who { nonce } => self.roll_call(nonce, line_index, out),
            RequestBody::CapsQuery => self.discovery(line_index, out),
            RequestBody::List { index } if request.capability == Capability::Servo => {
                self.list_servos(&request, index, line_index, out)
            }
            RequestBody::List { index } if request.capability == Capability::Light => {
                self.list_lights(&request, index, line_index, out)
            }
            RequestBody::List { index } if request.capability == Capability::Axis => {
                self.list_axes(&request, index, line_index, out)
            }
            RequestBody::List { index } if request.capability == Capability::Telem => {
                self.list_telem(&request, index, line_index, out)
            }
            RequestBody::List { index } if request.capability == Capability::Param => {
                self.list_params(&request, index, line_index, out)
            }
            RequestBody::List { index } => self.list_commands(&request, index, line_index, out),
            RequestBody::Modes { index } => self.list_light_modes(&request, index, line_index, out),
            RequestBody::Poll { index } => self.poll_telem(&request, index, line_index, out),
            RequestBody::Opts { index } => self.list_param_opts(&request, index, line_index, out),
            RequestBody::Status => self.wifi_ap_status(&request, line_index, out),
            // A write has a one-line reply, and is carried out only at line
            // 0, so a later page never runs it again.
            _ if line_index != 0 => Answer::default(),
            _ if request.capability == Capability::Sys => self.system_write(&request, out),
            _ if request.capability == Capability::Light => self.light_write(&request, out),
            _ if request.capability == Capability::Axis => self.axis_write(&request, out),
            _ if request.capability == Capability::Param => self.param_write(&request, out),
            _ if request.capability == Capability::WifiAp => self.wifi_ap_write(&request, out),
            _ => self.servo_write(&request, out),
        }
    }

    /// [`answer`](Self::answer) for a link where an empty line ends the
    /// reply, such as CAN's Exchange: `more` is false whenever nothing is
    /// written. Returns the line's length and `more`.
    pub fn answer_exchange(&mut self, line: &[u8], line_index: u8, out: &mut [u8]) -> (usize, bool) {
        let answer = self.answer(line, line_index, out);
        (answer.length, answer.more && answer.length > 0)
    }

    fn write(&self, capability: &str, body: ReplyBody, more: bool, out: &mut [u8]) -> Answer {
        let reply = Reply {
            board: self.description.id,
            capability,
            body,
            extra_fields: 0,
        };
        // A line that can't be written (a handler gave a field over its
        // limit) is sent as nothing.
        Answer {
            length: format_reply(&reply, out).unwrap_or(0),
            more,
            roll_call: false,
        }
    }

    fn error(&self, request: &Request, reason: ErrorReason, out: &mut [u8]) -> Answer {
        let body = ReplyBody::Error {
            verb: request.body.verb().name(),
            index: echoed(request.body.index()),
            reason: reason.name(),
        };
        self.write(request.capability.name(), body, false, out)
    }

    fn info(&self) -> BoardInfo<'d> {
        BoardInfo {
            protocol: PROTOCOL_VERSION,
            board_type: self.description.board_type,
            firmware: self.description.firmware,
            firmware_date: self.description.firmware_date,
            config_rev: Some(self.config_rev),
            dirty: self.dirty,
            name: self.description.name,
        }
    }

    fn roll_call(&mut self, nonce: &str, line_index: u8, out: &mut [u8]) -> Answer {
        // Each nonce is answered once, on the path it arrived on first.
        if line_index != 0 || nonce.as_bytes() == &self.last_nonce[..self.last_nonce_length] {
            return Answer::default();
        }
        self.last_nonce[..nonce.len()].copy_from_slice(nonce.as_bytes());
        self.last_nonce_length = nonce.len();
        let mut info = self.info();
        info.board_type = "";
        info.dirty = false;
        let answer = self.write(
            Capability::Caps.name(),
            ReplyBody::Here { nonce, info },
            false,
            out,
        );
        Answer {
            roll_call: true,
            ..answer
        }
    }

    /// HDR, DESC if there is a description, a CAP line per capability, a
    /// PREFIX line per command prefix, END.
    fn discovery(&self, line_index: u8, out: &mut [u8]) -> Answer {
        let caps = Capability::Caps.name();
        let entry = |name, count| {
            ReplyBody::Capability(CapabilityEntry {
                name,
                version: CAPABILITY_VERSION,
                count,
            })
        };
        let flags = self.description.flags;
        let lines = core::iter::once(ReplyBody::Header(self.info()))
            .chain(
                (!self.description.description.is_empty()).then_some(ReplyBody::Description {
                    index: None,
                    text: self.description.description,
                }),
            )
            .chain(
                self.servos
                    .as_ref()
                    .map(|servos| entry(Capability::Servo.name(), Some(servos.servo_count()))),
            )
            .chain(
                self.commands
                    .as_ref()
                    .map(|commands| entry(Capability::Cmd.name(), Some(commands.command_count()))),
            )
            .chain(self.system.as_ref().map(|_| entry(Capability::Sys.name(), None)))
            .chain(
                self.lights
                    .as_ref()
                    .map(|lights| entry(Capability::Light.name(), Some(lights.light_count()))),
            )
            .chain(
                self.axes
                    .as_ref()
                    .map(|axes| entry(Capability::Axis.name(), Some(axes.axis_count()))),
            )
            .chain(
                self.telem
                    .as_ref()
                    .map(|telem| entry(Capability::Telem.name(), Some(telem.telem_count()))),
            )
            .chain(
                self.params
                    .as_ref()
                    .map(|params| entry(Capability::Param.name(), Some(params.param_count()))),
            )
            .chain(self.wifi_ap.as_ref().map(|_| {
                ReplyBody::Capability(CapabilityEntry {
                    name: Capability::WifiAp.name(),
                    version: 2,
                    count: None,
                })
            }))
            .chain(flags.ota.then(|| entry("OTA", None)))
            .chain(flags.can_firmware.then(|| entry("CANFW", None)))
            .chain((flags.wifi_ap && self.wifi_ap.is_none()).then(|| entry("WIFIAP", None)))
            .chain(
                self.description
                    .command_prefixes
                    .iter()
                    .enumerate()
                    .take(MAX_PREFIXES)
                    .map(|(i, &prefix)| ReplyBody::Prefix {
                        prefix,
                        flags: self.prefix_flags.get(i).copied().unwrap_or(""),
                    }),
            )
            .chain(core::iter::once(ReplyBody::End));
        match lines.enumerate().nth(usize::from(line_index)) {
            Some((_, ReplyBody::End)) => self.write(caps, ReplyBody::End, false, out),
            Some((_, body)) => self.write(caps, body, true, out),
            None => Answer::default(),
        }
    }

    /// A REC line per servo (or for servo n), then END.
    fn list_servos(&self, request: &Request, index: Option<u8>, line_index: u8, out: &mut [u8]) -> Answer {
        let Some(servos) = self.servos.as_ref() else {
            return Answer::default();
        };
        let (first, records) = match index {
            Some(index) if index >= servos.servo_count() => {
                return if line_index == 0 {
                    self.error(request, ErrorReason::Index, out)
                } else {
                    Answer::default()
                };
            }
            Some(index) => (index, 1),
            None => (0, servos.servo_count()),
        };
        let capability = request.capability.name();
        if line_index < records {
            let index = first + line_index;
            let record = ServoRecord {
                index,
                ..servos.servo_record(index)
            };
            return self.write(capability, ReplyBody::Servo(record), true, out);
        }
        if line_index == records {
            return self.write(capability, ReplyBody::End, false, out);
        }
        Answer::default()
    }

    /// For each command (or command n), a REC line and, if it has a
    /// description, a DESC line. Then END.
    fn list_commands(&self, request: &Request, index: Option<u8>, line_index: u8, out: &mut [u8]) -> Answer {
        let Some(commands) = self.commands.as_ref() else {
            return Answer::default();
        };
        let count = commands.command_count();
        let range = match index {
            Some(index) if index >= count => {
                return if line_index == 0 {
                    self.error(request, ErrorReason::Index, out)
                } else {
                    Answer::default()
                };
            }
            Some(index) => index..index + 1,
            None => 0..count,
        };
        let capability = request.capability.name();
        // Walks the commands to find the one line `line_index` belongs to,
        // since a command takes REC + 0..args ARG + optional DESC lines.
        let mut line = 0u16;
        let wanted = u16::from(line_index);
        for index in range {
            let (record, description) = commands.command_record(index);
            if wanted == line {
                return self.write(
                    capability,
                    ReplyBody::Command(CommandRecord { index, ..record }),
                    true,
                    out,
                );
            }
            line += 1;
            let arg_count = commands.command_arg_count(index);
            if wanted >= line && wanted < line + u16::from(arg_count) {
                let arg_index = u8::try_from(wanted - line).expect("within arg_count");
                let arg = CommandArgRecord {
                    command_index: index,
                    arg_index,
                    ..commands.command_arg(index, arg_index)
                };
                return self.write(capability, ReplyBody::CommandArg(arg), true, out);
            }
            line += u16::from(arg_count);
            if !description.is_empty() {
                if wanted == line {
                    let body = ReplyBody::Description {
                        index: Some(index),
                        text: description,
                    };
                    return self.write(capability, body, true, out);
                }
                line += 1;
            }
        }
        if wanted == line {
            return self.write(capability, ReplyBody::End, false, out);
        }
        Answer::default()
    }

    fn system_write(&mut self, request: &Request, out: &mut [u8]) -> Answer {
        let Some(system) = self.system.as_mut() else {
            return Answer::default();
        };
        let result = match request.body {
            RequestBody::Stop => {
                let res = system.stop_board();
                if request.board == "*" {
                    return Answer::default();
                }
                res.map(|()| false)
            }
            RequestBody::Save => match system.save_board() {
                Ok(()) => {
                    self.settings_saved();
                    Ok(false)
                }
                Err(reason) => Err(reason),
            },
            RequestBody::SysReset => system.reset_board().map(|()| true),
            RequestBody::Reboot => system.reboot_board().map(|()| false),
            _ => Err(ErrorReason::Unknown),
        };
        match result {
            Err(reason) => self.error(request, reason, out),
            Ok(changed) => {
                if changed {
                    self.settings_changed();
                }
                let body = ReplyBody::Ok {
                    verb: request.body.verb().name(),
                    index: None,
                };
                self.write(request.capability.name(), body, false, out)
            }
        }
    }

    fn list_lights(&self, request: &Request, index: Option<u8>, line_index: u8, out: &mut [u8]) -> Answer {
        let Some(lights) = self.lights.as_ref() else {
            return Answer::default();
        };
        let (first, records) = match index {
            Some(index) if index >= lights.light_count() => {
                return if line_index == 0 {
                    self.error(request, ErrorReason::Index, out)
                } else {
                    Answer::default()
                };
            }
            Some(index) => (index, 1),
            None => (0, lights.light_count()),
        };
        let capability = request.capability.name();
        if line_index < records {
            let index = first + line_index;
            let record = LightRecord {
                index,
                ..lights.light_record(index)
            };
            return self.write(capability, ReplyBody::Light(record), true, out);
        }
        if line_index == records {
            return self.write(capability, ReplyBody::End, false, out);
        }
        Answer::default()
    }

    fn list_light_modes(&self, request: &Request, index: u8, line_index: u8, out: &mut [u8]) -> Answer {
        let Some(lights) = self.lights.as_ref() else {
            return Answer::default();
        };
        if index >= lights.light_count() {
            return if line_index == 0 {
                self.error(request, ErrorReason::Index, out)
            } else {
                Answer::default()
            };
        }
        let rec = lights.light_record(index);
        let capability = request.capability.name();
        if line_index < rec.mode_count {
            let mode = LightModeRecord {
                zone_index: index,
                mode_index: line_index,
                label: lights.light_mode_name(index, line_index),
            };
            return self.write(capability, ReplyBody::LightMode(mode), true, out);
        }
        if line_index == rec.mode_count {
            return self.write(capability, ReplyBody::End, false, out);
        }
        Answer::default()
    }

    fn light_write(&mut self, request: &Request, out: &mut [u8]) -> Answer {
        let Some(lights) = self.lights.as_mut() else {
            return Answer::default();
        };
        if let Some(Index::Item(index)) = request.body.index()
            && index >= lights.light_count()
        {
            return self.error(request, ErrorReason::Index, out);
        }
        let result = match request.body {
            RequestBody::Power { index, on } => lights.set_light_power(index, on),
            RequestBody::Bright { index, percent } => lights.set_light_brightness(index, percent),
            RequestBody::Color { index, rgb } => lights.set_light_color(index, rgb),
            RequestBody::Mode { index, mode } => {
                let rec = lights.light_record(index);
                match mode {
                    LightModeTarget::Random if !rec.flags.contains('R') => Err(ErrorReason::Unknown),
                    LightModeTarget::Index(m) if m >= rec.mode_count => Err(ErrorReason::Range),
                    _ => lights.set_light_mode(index, mode),
                }
            }
            _ => Err(ErrorReason::Unknown),
        };
        if let Err(reason) = result {
            self.error(request, reason, out)
        } else {
            let body = ReplyBody::Ok {
                verb: request.body.verb().name(),
                index: echoed(request.body.index()),
            };
            self.write(request.capability.name(), body, false, out)
        }
    }

    fn list_axes(&self, request: &Request, index: Option<u8>, line_index: u8, out: &mut [u8]) -> Answer {
        let Some(axes) = self.axes.as_ref() else {
            return Answer::default();
        };
        let (first, records) = match index {
            Some(index) if index >= axes.axis_count() => {
                return if line_index == 0 {
                    self.error(request, ErrorReason::Index, out)
                } else {
                    Answer::default()
                };
            }
            Some(index) => (index, 1),
            None => (0, axes.axis_count()),
        };
        let capability = request.capability.name();
        if line_index < records {
            let index = first + line_index;
            let record = AxisRecord {
                index,
                ..axes.axis_record(index)
            };
            return self.write(capability, ReplyBody::Axis(record), true, out);
        }
        if line_index == records {
            return self.write(capability, ReplyBody::End, false, out);
        }
        Answer::default()
    }

    fn axis_write(&mut self, request: &Request, out: &mut [u8]) -> Answer {
        let Some(axes) = self.axes.as_mut() else {
            return Answer::default();
        };
        if let Some(Index::Item(index)) = request.body.index()
            && index >= axes.axis_count()
        {
            return self.error(request, ErrorReason::Index, out);
        }
        let result = match request.body {
            RequestBody::AxisStop { index } => axes.stop_axis(index),
            RequestBody::AxisHome { index: Index::All } => axes.home_axis(Index::All),
            RequestBody::AxisMove { index, target, speed } => {
                let rec = axes.axis_record(index);
                if rec.flags.contains('M') {
                    Err(ErrorReason::Managed)
                } else if target < rec.min || target > rec.max {
                    Err(ErrorReason::Range)
                } else {
                    axes.move_axis(index, target, speed)
                }
            }
            RequestBody::AxisRel { index, delta, speed } => {
                let rec = axes.axis_record(index);
                if rec.flags.contains('M') {
                    Err(ErrorReason::Managed)
                } else if !rec.flags.contains('R') {
                    Err(ErrorReason::Unknown)
                } else {
                    axes.move_axis_rel(index, delta, speed)
                }
            }
            RequestBody::AxisVel { index, speed } => {
                let rec = axes.axis_record(index);
                if rec.flags.contains('M') {
                    Err(ErrorReason::Managed)
                } else if !rec.flags.contains('V') {
                    Err(ErrorReason::Unknown)
                } else {
                    axes.set_axis_velocity(index, speed)
                }
            }
            RequestBody::AxisHome {
                index: Index::Item(index),
            } => {
                let rec = axes.axis_record(index);
                if rec.flags.contains('M') {
                    Err(ErrorReason::Managed)
                } else if !rec.flags.contains('H') {
                    Err(ErrorReason::Unknown)
                } else {
                    axes.home_axis(Index::Item(index))
                }
            }
            _ => Err(ErrorReason::Unknown),
        };
        if let Err(reason) = result {
            self.error(request, reason, out)
        } else {
            let body = ReplyBody::Ok {
                verb: request.body.verb().name(),
                index: echoed(request.body.index()),
            };
            self.write(request.capability.name(), body, false, out)
        }
    }

    fn list_telem(&self, request: &Request, index: Option<u8>, line_index: u8, out: &mut [u8]) -> Answer {
        let Some(telem) = self.telem.as_ref() else {
            return Answer::default();
        };
        let (first, records) = match index {
            Some(index) if index >= telem.telem_count() => {
                return if line_index == 0 {
                    self.error(request, ErrorReason::Index, out)
                } else {
                    Answer::default()
                };
            }
            Some(index) => (index, 1),
            None => (0, telem.telem_count()),
        };
        let capability = request.capability.name();
        if line_index < records {
            let idx = first + line_index;
            let record = TelemRecord {
                index: idx,
                ..telem.telem_record(idx)
            };
            return self.write(capability, ReplyBody::Telem(record), true, out);
        }
        if line_index == records {
            return self.write(capability, ReplyBody::End, false, out);
        }
        Answer::default()
    }

    fn poll_telem(&self, request: &Request, index: Option<u8>, line_index: u8, out: &mut [u8]) -> Answer {
        let Some(telem) = self.telem.as_ref() else {
            return Answer::default();
        };
        let (first, records) = match index {
            Some(index) if index >= telem.telem_count() => {
                return if line_index == 0 {
                    self.error(request, ErrorReason::Index, out)
                } else {
                    Answer::default()
                };
            }
            Some(index) => (index, 1),
            None => (0, telem.telem_count()),
        };
        let capability = request.capability.name();
        if line_index < records {
            let idx = first + line_index;
            let rec = telem.telem_record(idx);
            let val = TelemValRecord {
                index: idx,
                flags: rec.flags,
                value: rec.value,
            };
            return self.write(capability, ReplyBody::TelemVal(val), true, out);
        }
        if line_index == records {
            return self.write(capability, ReplyBody::End, false, out);
        }
        Answer::default()
    }

    fn list_params(&self, request: &Request, index: Option<u8>, line_index: u8, out: &mut [u8]) -> Answer {
        let Some(params) = self.params.as_ref() else {
            return Answer::default();
        };
        let (first, records) = match index {
            Some(index) if index >= params.param_count() => {
                return if line_index == 0 {
                    self.error(request, ErrorReason::Index, out)
                } else {
                    Answer::default()
                };
            }
            Some(index) => (index, 1),
            None => (0, params.param_count()),
        };
        let capability = request.capability.name();
        if line_index < records {
            let idx = first + line_index;
            let record = ParamRecord {
                index: idx,
                ..params.param_record(idx)
            };
            return self.write(capability, ReplyBody::Param(record), true, out);
        }
        if line_index == records {
            return self.write(capability, ReplyBody::End, false, out);
        }
        Answer::default()
    }

    fn list_param_opts(&self, request: &Request, index: u8, line_index: u8, out: &mut [u8]) -> Answer {
        let Some(params) = self.params.as_ref() else {
            return Answer::default();
        };
        if index >= params.param_count() {
            return if line_index == 0 {
                self.error(request, ErrorReason::Index, out)
            } else {
                Answer::default()
            };
        }
        let rec = params.param_record(index);
        let capability = request.capability.name();
        if line_index < rec.opt_count {
            let opt = ParamOptionRecord {
                param_index: index,
                option_index: line_index,
                value: params.param_option(index, line_index),
            };
            return self.write(capability, ReplyBody::ParamOpt(opt), true, out);
        }
        if line_index == rec.opt_count {
            return self.write(capability, ReplyBody::End, false, out);
        }
        Answer::default()
    }

    fn param_write(&mut self, request: &Request, out: &mut [u8]) -> Answer {
        let Some(params) = self.params.as_mut() else {
            return Answer::default();
        };
        if let Some(Index::Item(index)) = request.body.index()
            && index >= params.param_count()
        {
            return self.error(request, ErrorReason::Index, out);
        }
        let result = match request.body {
            RequestBody::ParamSet { index, value } => {
                let rec = params.param_record(index);
                validate_param_value(params, index, &rec, value)
                    .and_then(|()| params.set_param(index, value))
                    .map(|()| true)
            }
            RequestBody::Save => params.save_params().map(|()| {
                self.settings_saved();
                false
            }),
            RequestBody::ParamReset { index } => params.reset_params(index).map(|()| true),
            _ => Err(ErrorReason::Unknown),
        };
        match result {
            Err(reason) => self.error(request, reason, out),
            Ok(changed) => {
                if changed {
                    self.settings_changed();
                }
                let body = ReplyBody::Ok {
                    verb: request.body.verb().name(),
                    index: echoed(request.body.index()),
                };
                self.write(request.capability.name(), body, false, out)
            }
        }
    }

    fn wifi_ap_status(&self, request: &Request, line_index: u8, out: &mut [u8]) -> Answer {
        let Some(wifi_ap) = self.wifi_ap.as_ref() else {
            return Answer::default();
        };
        let capability = request.capability.name();
        match line_index {
            0 => self.write(
                capability,
                ReplyBody::WifiApStatus(wifi_ap.wifi_ap_status()),
                true,
                out,
            ),
            1 => self.write(capability, ReplyBody::End, false, out),
            _ => Answer::default(),
        }
    }

    fn wifi_ap_write(&mut self, request: &Request, out: &mut [u8]) -> Answer {
        let Some(wifi_ap) = self.wifi_ap.as_mut() else {
            return Answer::default();
        };
        // Runtime-only: never modifies config_rev or dirty.
        let result = match request.body {
            RequestBody::On => wifi_ap.set_wifi_ap_enabled(true),
            RequestBody::Off => wifi_ap.set_wifi_ap_enabled(false),
            _ => Err(ErrorReason::Unknown),
        };
        if let Err(reason) = result {
            self.error(request, reason, out)
        } else {
            let body = ReplyBody::Ok {
                verb: request.body.verb().name(),
                index: None,
            };
            self.write(request.capability.name(), body, false, out)
        }
    }

    fn servo_write(&mut self, request: &Request, out: &mut [u8]) -> Answer {
        let Some(servos) = self.servos.as_mut() else {
            return Answer::default();
        };
        if let Some(Index::Item(index)) = request.body.index()
            && index >= servos.servo_count()
        {
            return self.error(request, ErrorReason::Index, out);
        }
        let result = match request.body {
            RequestBody::Set { index, setting } => {
                if servos.servo_record(index).flags.contains('M') {
                    return self.error(request, ErrorReason::Managed, out);
                }
                servos.set_servo(index, setting).map(|()| true)
            }
            RequestBody::Move {
                index,
                target,
                ms,
                easing,
            } => {
                let servo = servos.servo_record(index);
                if servo.flags.contains('M') {
                    return self.error(request, ErrorReason::Managed, out);
                }
                let servo_move = match target {
                    MoveTarget::Percent(percent) => ServoMove {
                        us: percent_to_us(&servo, percent),
                        percent: Some(percent),
                        ms,
                        easing,
                    },
                    // No move goes past either end.
                    MoveTarget::Microseconds(us) if (low_end(&servo)..=high_end(&servo)).contains(&us) => {
                        ServoMove {
                            us,
                            percent: None,
                            ms,
                            easing,
                        }
                    }
                    MoveTarget::Microseconds(_) => return self.error(request, ErrorReason::Range, out),
                };
                servos.move_servo(index, servo_move).map(|()| false)
            }
            RequestBody::Moves {
                mask,
                target,
                ms,
                easing,
            } => move_servos(servos, mask, target, ms, easing).map(|()| false),
            RequestBody::Home => servos.home_servos().map(|()| false),
            RequestBody::Relax { index } => servos.relax_servos(index).map(|()| false),
            RequestBody::Reset { index } => servos.reset_servos(index).map(|()| true),
            RequestBody::Save => match servos.save_servos() {
                Ok(()) => {
                    self.settings_saved();
                    Ok(false)
                }
                Err(reason) => Err(reason),
            },
            RequestBody::Who { .. }
            | RequestBody::CapsQuery
            | RequestBody::List { .. }
            | RequestBody::Stop
            | RequestBody::SysReset
            | RequestBody::Reboot
            | RequestBody::Modes { .. }
            | RequestBody::Power { .. }
            | RequestBody::Bright { .. }
            | RequestBody::Color { .. }
            | RequestBody::Mode { .. }
            | RequestBody::AxisMove { .. }
            | RequestBody::AxisRel { .. }
            | RequestBody::AxisVel { .. }
            | RequestBody::AxisHome { .. }
            | RequestBody::AxisStop { .. }
            | RequestBody::Poll { .. }
            | RequestBody::Opts { .. }
            | RequestBody::ParamSet { .. }
            | RequestBody::ParamReset { .. }
            | RequestBody::Status
            | RequestBody::On
            | RequestBody::Off => {
                unreachable!("answered before writes")
            }
        };
        match result {
            Err(reason) => self.error(request, reason, out),
            Ok(changed) => {
                if changed {
                    self.settings_changed();
                }
                let body = ReplyBody::Ok {
                    verb: request.body.verb().name(),
                    index: echoed(request.body.index()),
                };
                self.write(request.capability.name(), body, false, out)
            }
        }
    }
}

fn validate_param_value<P: ParamHandler>(
    params: &P,
    index: u8,
    rec: &ParamRecord<'_>,
    value: &str,
) -> Result<(), ErrorReason> {
    if rec.flags.contains('R') {
        return Err(ErrorReason::Readonly);
    }
    match rec.param_type {
        ParamType::Int => {
            let min = rec.min.unwrap_or(i32::MIN);
            let max = rec.max.unwrap_or(i32::MAX);
            parse_signed_decimal(value, min, max).map_err(|e| match e {
                crate::text::NumberError::Syntax => ErrorReason::Syntax,
                crate::text::NumberError::Range => ErrorReason::Range,
            })?;
            Ok(())
        }
        ParamType::Bool => {
            if value == "0" || value == "1" {
                Ok(())
            } else {
                Err(ErrorReason::Range)
            }
        }
        ParamType::Enum => {
            if rec.opt_count == 0 || (0..rec.opt_count).any(|o| params.param_option(index, o) == value) {
                Ok(())
            } else {
                Err(ErrorReason::Range)
            }
        }
        ParamType::Str => Ok(()),
        ParamType::Unknown => Err(ErrorReason::Unknown),
    }
}

fn move_servos<S: ServoHandler>(
    servos: &mut S,
    mask: u32,
    target: MoveTarget,
    ms: Option<u16>,
    easing: MoveEasing,
) -> Result<(), ErrorReason> {
    if mask == 0 {
        return Err(ErrorReason::Range);
    }
    let count = servos.servo_count();
    if count == 0 || (count < 32 && (mask >> count) != 0) {
        return Err(ErrorReason::Index);
    }
    let limit = count.min(32);
    for i in 0..limit {
        if mask & (1u32 << i) == 0 {
            continue;
        }
        if servos.servo_record(i).flags.contains('M') {
            return Err(ErrorReason::Managed);
        }
    }
    let servo_move = match target {
        MoveTarget::Percent(percent) => ServoMove {
            us: 0,
            percent: Some(percent),
            ms,
            easing,
        },
        MoveTarget::Microseconds(us) => {
            for i in 0..limit {
                if mask & (1u32 << i) == 0 {
                    continue;
                }
                let servo = servos.servo_record(i);
                if !(low_end(&servo)..=high_end(&servo)).contains(&us) {
                    return Err(ErrorReason::Range);
                }
            }
            ServoMove {
                us,
                percent: None,
                ms,
                easing,
            }
        }
    };
    servos.move_servos(mask, servo_move)
}

/// The index an OK or ERR echoes: `-` (`None`) for all of them.
fn echoed(index: Option<Index>) -> Option<u8> {
    match index {
        Some(Index::Item(index)) if index <= MAX_INDEX => Some(index),
        _ => None,
    }
}

fn low_end(servo: &ServoRecord) -> u16 {
    servo.closed_us.min(servo.open_us)
}

fn high_end(servo: &ServoRecord) -> u16 {
    servo.closed_us.max(servo.open_us)
}

/// The pulse width for `percent` (0-100) between a servo's two ends, rounded
/// to the nearest µs.
#[must_use]
pub fn percent_to_us(servo: &ServoRecord, percent: u8) -> u16 {
    let closed = i32::from(servo.closed_us);
    let span = i32::from(servo.open_us) - closed;
    let offset = span * i32::from(percent);
    let offset = (offset + if offset >= 0 { 50 } else { -50 }) / 100;
    u16::try_from(closed + offset).unwrap_or(u16::MAX)
}

/// How long a move from `from_us` to `to_us` takes at `speed_ms` for the
/// servo's full travel (`docs/model.md`: |Δus| / |`open_us` - `closed_us`| ×
/// `speed_ms`), rounded, at most 65535.
#[must_use]
pub fn move_duration_ms(servo: &ServoRecord, from_us: u16, to_us: u16, speed_ms: u16) -> u16 {
    let travel = u32::from(high_end(servo) - low_end(servo));
    if travel == 0 {
        return 0;
    }
    let delta = u32::from(from_us.abs_diff(to_us));
    let ms = (delta * u32::from(speed_ms) + travel / 2) / travel;
    u16::try_from(ms).unwrap_or(u16::MAX)
}
