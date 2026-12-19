//! Board: every request answered from a description and fake handlers, line
//! by line, as C++'s `test/test_board` checks the same behaviour.

use capabilities::{
    ArgType, AxisHandler, Board, BoardDescription, ChecksumStatus, CommandArgRecord, CommandHandler,
    CommandRecord, ErrorReason, FlagCapabilities, Index, LightHandler, LightModeTarget, LightRecord,
    LightState, MAX_REPLY_LENGTH, MoveEasing, ParamHandler, ParamRecord, ParamType, ServoHandler, ServoMove,
    ServoRecord, ServoSetting, ServoState, SystemHandler, TelemHandler, TelemRecord, TelemType,
    WifiApHandler, WifiApState, WifiApStatus, check_checksum, move_duration_ms, percent_to_us,
};

struct FakeServo {
    channel: &'static str,
    flags: &'static str,
    closed_us: u16,
    open_us: u16,
    label: String,
}

/// Three servos: a panel, a managed one, and one mounted the other way round.
struct FakeServos {
    servos: [FakeServo; 3],
    next_result: Result<(), ErrorReason>,
    calls: usize,
    last_call: String,
    last_move: Option<ServoMove>,
}

impl FakeServos {
    fn new() -> Self {
        let servo = |channel, flags, closed_us, open_us, label: &str| FakeServo {
            channel,
            flags,
            closed_us,
            open_us,
            label: label.to_string(),
        };
        FakeServos {
            servos: [
                servo("M0", "P", 1000, 2000, "Panel 1"),
                servo("M1", "M", 1500, 1500, "Holo"),
                servo("M2", "", 2100, 900, "Arm"),
            ],
            next_result: Ok(()),
            calls: 0,
            last_call: String::new(),
            last_move: None,
        }
    }

    fn record(&mut self, call: String) -> Result<(), ErrorReason> {
        self.last_call = call;
        self.calls += 1;
        self.next_result
    }
}

fn index_text(index: Index) -> String {
    match index {
        Index::All => "*".into(),
        Index::Item(index) => index.to_string(),
    }
}

impl ServoHandler for FakeServos {
    fn servo_count(&self) -> u8 {
        3
    }
    fn servo_record(&self, index: u8) -> ServoRecord<'_> {
        let s = &self.servos[usize::from(index)];
        ServoRecord {
            index: 99, // the board puts in the right index
            channel: s.channel,
            group: "Body",
            legacy_mask: 0,
            flags: s.flags,
            closed_us: s.closed_us,
            open_us: s.open_us,
            speed_ms: 500,
            accel: None,
            state: ServoState::Idle,
            label: &s.label,
        }
    }
    fn set_servo(&mut self, index: u8, setting: ServoSetting<'_>) -> Result<(), ErrorReason> {
        if let (Ok(()), ServoSetting::Label(label)) = (self.next_result, setting) {
            self.servos[usize::from(index)].label = label.to_string();
        }
        self.record(format!("set {index} {}", setting.field().name()))
    }
    fn move_servo(&mut self, index: u8, servo_move: ServoMove) -> Result<(), ErrorReason> {
        self.last_move = Some(servo_move);
        self.record(format!("move {index} {}", servo_move.us))
    }
    fn home_servos(&mut self) -> Result<(), ErrorReason> {
        self.record("home".into())
    }
    fn relax_servos(&mut self, index: Index) -> Result<(), ErrorReason> {
        self.record(format!("relax {}", index_text(index)))
    }
    fn reset_servos(&mut self, index: Index) -> Result<(), ErrorReason> {
        self.record(format!("reset {}", index_text(index)))
    }
    fn save_servos(&mut self) -> Result<(), ErrorReason> {
        self.record("save".into())
    }
}

struct FakeCommands;

impl CommandHandler for FakeCommands {
    fn command_count(&self) -> u8 {
        3
    }
    fn command_record(&self, index: u8) -> (CommandRecord<'_>, &str) {
        let commands = [":OP01", ":SE01", "@1T5"];
        let descriptions = ["Open panel 1", "", "Scream, then stop"];
        let i = usize::from(index);
        let record = CommandRecord {
            index: 99,
            duration_ms: (index == 1).then_some(2500),
            command: commands[i],
            ..CommandRecord::default()
        };
        (record, descriptions[i])
    }
}

fn description(text: &'static str) -> BoardDescription<'static> {
    BoardDescription {
        id: "BOARDA",
        name: "Board A",
        board_type: "ESP32-C3",
        firmware: "2.0.0+g3d811a2",
        firmware_date: "2026-12-01",
        description: text,
        ..BoardDescription::default()
    }
}

/// Every line of the answer to `request` from line `from`, without
/// checksums, joined by `|`. Empty lines show as `-`.
fn ask<
    S: ServoHandler,
    C: CommandHandler,
    Y: SystemHandler,
    L: LightHandler,
    A: AxisHandler,
    T: TelemHandler,
    P: ParamHandler,
    W: WifiApHandler,
>(
    board: &mut Board<'_, S, C, Y, L, A, T, P, W>,
    request: &str,
    from: u8,
) -> String {
    let mut lines = Vec::new();
    let mut out = [0u8; MAX_REPLY_LENGTH];
    for index in from.. {
        let answer = board.answer(request.as_bytes(), index, &mut out);
        if answer.length == 0 {
            lines.push("-".to_string());
        } else {
            let (status, body) = check_checksum(&out[..answer.length]);
            assert_eq!(status, ChecksumStatus::Valid, "{request}");
            lines.push(String::from_utf8(body.to_vec()).unwrap());
        }
        if !answer.more {
            break;
        }
    }
    lines.join("|")
}

#[test]
fn roll_call() {
    let mut board = Board::new(description(""), 12)
        .with_servos(FakeServos::new())
        .with_commands(FakeCommands);
    let mut out = [0u8; MAX_REPLY_LENGTH];
    let answer = board.answer(b"CAPI,*,WHO?,7", 0, &mut out);
    assert!(answer.roll_call);
    assert!(!answer.more);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,WHO?,8", 0),
        "CAPI,BOARDA,CAPS,HERE,8,1,Board A,2.0.0+g3d811a2,2026-12-01,12"
    );
    // A nonce is answered once, wherever its copies arrive.
    assert_eq!(ask(&mut board, "CAPI,BOARDA,WHO?,8", 0), "-");
    assert_eq!(ask(&mut board, "CAPI,*,WHO?,8", 0), "-");
    // Not on a later page.
    assert_eq!(ask(&mut board, "CAPI,*,WHO?,9", 1), "-");
    // A WHO? to this board without a nonce.
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,WHO?", 0),
        "CAPI,BOARDA,CAPS,ERR,WHO?,-,syntax"
    );
    assert_eq!(ask(&mut board, "CAPI,BOARDA,WHO?", 1), "-");
    // Not for this board.
    assert_eq!(ask(&mut board, "CAPI,OTHER,WHO?,3", 0), "-");
}

#[test]
fn discovery() {
    let flags = FlagCapabilities {
        ota: true,
        can_firmware: true,
        wifi_ap: true,
    };
    let mut full = Board::new(
        BoardDescription {
            flags,
            ..description("Panels, on a Maestro.")
        },
        0,
    )
    .with_servos(FakeServos::new())
    .with_commands(FakeCommands);
    assert_eq!(
        ask(&mut full, "CAPI,BOARDA,CAPS?", 0),
        "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,0,0,Board A|\
         CAPI,BOARDA,CAPS,DESC,Panels, on a Maestro.|\
         CAPI,BOARDA,CAPS,CAP,SERVO,1,3|CAPI,BOARDA,CAPS,CAP,CMD,1,3|\
         CAPI,BOARDA,CAPS,CAP,OTA,1|CAPI,BOARDA,CAPS,CAP,CANFW,1|CAPI,BOARDA,CAPS,CAP,WIFIAP,1|\
         CAPI,BOARDA,CAPS,END"
    );
    // Paging from the middle, and past the end.
    assert_eq!(
        ask(&mut full, "CAPI,BOARDA,CAPS?", 6),
        "CAPI,BOARDA,CAPS,CAP,WIFIAP,1|CAPI,BOARDA,CAPS,END"
    );
    assert_eq!(ask(&mut full, "CAPI,BOARDA,CAPS?", 8), "-");

    let mut bare = Board::new(description(""), 0);
    assert_eq!(
        ask(&mut bare, "CAPI,BOARDA,CAPS?", 0),
        "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,0,0,Board A|CAPI,BOARDA,CAPS,END"
    );
    // A board without servos or commands doesn't answer for them.
    assert_eq!(
        ask(&mut bare, "CAPI,BOARDA,SERVO,LIST?", 0),
        "CAPI,BOARDA,SERVO,ERR,LIST?,-,unknown"
    );
    assert_eq!(
        ask(&mut bare, "CAPI,BOARDA,CMD,LIST?", 0),
        "CAPI,BOARDA,CMD,ERR,LIST?,-,unknown"
    );
    assert_eq!(
        ask(&mut bare, "CAPI,BOARDA,LASER,FIRE", 0),
        "CAPI,BOARDA,LASER,ERR,FIRE,-,unknown"
    );
    assert_eq!(
        ask(&mut bare, "CAPI,BOARDA,SERVO,HOME", 0),
        "CAPI,BOARDA,SERVO,ERR,HOME,-,unknown"
    );
}

#[test]
fn command_prefixes() {
    // Only the first MAX_PREFIXES (16) are reported, with optional flags.
    let prefixes = [
        "DM:", ":", "*", "@", "$", "#AP", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11",
    ];
    let flags = ["I", "", "W"];
    let mut board = Board::new(
        BoardDescription {
            command_prefixes: &prefixes,
            ..description("")
        },
        0,
    )
    .with_prefix_flags(&flags);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,CAPS?", 0),
        "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,0,0,Board A|\
         CAPI,BOARDA,CAPS,PREFIX,DM:,I|CAPI,BOARDA,CAPS,PREFIX,:|CAPI,BOARDA,CAPS,PREFIX,*,W|\
         CAPI,BOARDA,CAPS,PREFIX,@|CAPI,BOARDA,CAPS,PREFIX,$|CAPI,BOARDA,CAPS,PREFIX,#AP|\
         CAPI,BOARDA,CAPS,PREFIX,1|CAPI,BOARDA,CAPS,PREFIX,2|CAPI,BOARDA,CAPS,PREFIX,3|\
         CAPI,BOARDA,CAPS,PREFIX,4|CAPI,BOARDA,CAPS,PREFIX,5|CAPI,BOARDA,CAPS,PREFIX,6|\
         CAPI,BOARDA,CAPS,PREFIX,7|CAPI,BOARDA,CAPS,PREFIX,8|CAPI,BOARDA,CAPS,PREFIX,9|\
         CAPI,BOARDA,CAPS,PREFIX,10|CAPI,BOARDA,CAPS,END"
    );
    // One that breaks the rules is sent as nothing; the rest still go.
    let mut bad = Board::new(
        BoardDescription {
            command_prefixes: &["BD:", "TOOLONGXXXXXXXXXX"],
            ..description("")
        },
        0,
    );
    assert_eq!(
        ask(&mut bad, "CAPI,BOARDA,CAPS?", 0),
        "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,0,0,Board A|\
         CAPI,BOARDA,CAPS,PREFIX,BD:|-|CAPI,BOARDA,CAPS,END"
    );
}

struct RichCommands;
impl CommandHandler for RichCommands {
    fn command_count(&self) -> u8 {
        1
    }
    fn command_record(&self, _: u8) -> (CommandRecord<'_>, &str) {
        (
            CommandRecord {
                command: ":PP{height}",
                group: "Motion/Lifter",
                flags: "T",
                ..CommandRecord::default()
            },
            "Move lifter",
        )
    }
    fn command_arg_count(&self, _: u8) -> u8 {
        2
    }
    fn command_arg(&self, _: u8, arg_index: u8) -> CommandArgRecord<'_> {
        if arg_index == 0 {
            CommandArgRecord {
                name: "height",
                arg_type: ArgType::Int,
                min: Some(0),
                max: Some(100),
                default_value: "50",
                detail: "%",
                ..CommandArgRecord::default()
            }
        } else {
            CommandArgRecord {
                name: "mode",
                arg_type: ArgType::Enum,
                flags: "O",
                default_value: "norm",
                detail: "norm|fast",
                ..CommandArgRecord::default()
            }
        }
    }
}

struct FakeSystem {
    stops: usize,
    reboots: usize,
    next_result: Result<(), ErrorReason>,
}

impl SystemHandler for FakeSystem {
    fn stop_board(&mut self) -> Result<(), ErrorReason> {
        self.stops += 1;
        self.next_result
    }
    fn save_board(&mut self) -> Result<(), ErrorReason> {
        self.next_result
    }
    fn reset_board(&mut self) -> Result<(), ErrorReason> {
        self.next_result
    }
    fn reboot_board(&mut self) -> Result<(), ErrorReason> {
        self.reboots += 1;
        self.next_result
    }
}

#[test]
fn rich_commands_and_sys() {
    struct EmptySys;
    impl SystemHandler for EmptySys {}

    let sys = FakeSystem {
        stops: 0,
        reboots: 0,
        next_result: Ok(()),
    };
    let mut board = Board::new(description(""), 10)
        .with_commands(RichCommands)
        .with_system(sys);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,CAPS?", 0),
        "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,10,0,Board A|\
         CAPI,BOARDA,CAPS,CAP,CMD,1,1|CAPI,BOARDA,CAPS,CAP,SYS,1|CAPI,BOARDA,CAPS,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,CMD,LIST?", 0),
        "CAPI,BOARDA,CMD,REC,0,,:PP{height},Motion/Lifter,T|\
         CAPI,BOARDA,CMD,ARG,0,0,height,int,,0,100,50,%|\
         CAPI,BOARDA,CMD,ARG,0,1,mode,enum,O,,,norm,norm|fast|\
         CAPI,BOARDA,CMD,DESC,0,Move lifter|\
         CAPI,BOARDA,CMD,END"
    );
    assert_eq!(ask(&mut board, "CAPI,*,SYS,STOP", 0), "-");
    assert_eq!(board.system().unwrap().stops, 1);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SYS,STOP", 0),
        "CAPI,BOARDA,SYS,OK,STOP,-"
    );
    assert_eq!(ask(&mut board, "CAPI,BOARDA,SYS,STOP", 1), "-");
    assert_eq!(board.system().unwrap().stops, 2);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SYS,RESET", 0),
        "CAPI,BOARDA,SYS,OK,RESET,-"
    );
    assert_eq!(board.config_rev(), 11);
    assert!(board.dirty());
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SYS,SAVE", 0),
        "CAPI,BOARDA,SYS,OK,SAVE,-"
    );
    assert!(!board.dirty());
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SYS,REBOOT", 0),
        "CAPI,BOARDA,SYS,OK,REBOOT,-"
    );
    assert_eq!(board.system().unwrap().reboots, 1);
    board.system_mut().unwrap().next_result = Err(ErrorReason::Interlock);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SYS,STOP", 0),
        "CAPI,BOARDA,SYS,ERR,STOP,-,interlock"
    );
    assert_eq!(ask(&mut board, "CAPI,*,SYS,STOP", 0), "-");

    let mut empty = Board::new(description(""), 0).with_system(EmptySys);
    assert_eq!(
        ask(&mut empty, "CAPI,BOARDA,SYS,REBOOT", 0),
        "CAPI,BOARDA,SYS,ERR,REBOOT,-,unknown"
    );
}

struct FakeLights {
    power: bool,
    bright: u8,
    color: u32,
    mode: u8,
    last_random: bool,
    calls: usize,
}

impl LightHandler for FakeLights {
    fn light_count(&self) -> u8 {
        2
    }
    fn light_record(&self, index: u8) -> LightRecord<'_> {
        if index == 0 {
            LightRecord {
                group: "Body/DataPanel",
                flags: "PBCMR",
                state: if self.power {
                    LightState::On
                } else {
                    LightState::Off
                },
                brightness: Some(self.bright),
                color: Some(self.color),
                mode: Some(self.mode),
                mode_count: 3,
                label: "Data Panel",
                ..LightRecord::default()
            }
        } else {
            LightRecord {
                group: "Head/Periscope",
                flags: "PM",
                state: LightState::Off,
                mode: Some(0),
                mode_count: 2,
                label: "Light Kit",
                ..LightRecord::default()
            }
        }
    }
    fn light_mode_name(&self, _: u8, mode_index: u8) -> &str {
        ["Off", "Obi Wan", "Sith"][usize::from(mode_index)]
    }
    fn set_light_power(&mut self, _: Index, on: bool) -> Result<(), ErrorReason> {
        self.calls += 1;
        self.power = on;
        Ok(())
    }
    fn set_light_brightness(&mut self, _: Index, percent: u8) -> Result<(), ErrorReason> {
        self.calls += 1;
        self.bright = percent;
        Ok(())
    }
    fn set_light_color(&mut self, _: Index, rgb: u32) -> Result<(), ErrorReason> {
        self.calls += 1;
        self.color = rgb;
        Ok(())
    }
    fn set_light_mode(&mut self, _: u8, mode: LightModeTarget) -> Result<(), ErrorReason> {
        self.calls += 1;
        match mode {
            LightModeTarget::Random => self.last_random = true,
            LightModeTarget::Index(m) => {
                self.last_random = false;
                self.mode = m;
            }
        }
        Ok(())
    }
}

#[test]
fn lights() {
    let lights = FakeLights {
        power: false,
        bright: 50,
        color: 0x0000_FF80,
        mode: 1,
        last_random: false,
        calls: 0,
    };
    let mut board = Board::new(description(""), 5).with_lights(lights);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,CAPS?", 0),
        "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,5,0,Board A|\
         CAPI,BOARDA,CAPS,CAP,LIGHT,1,2|CAPI,BOARDA,CAPS,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,LIGHT,LIST?", 0),
        "CAPI,BOARDA,LIGHT,REC,0,Body/DataPanel,PBCMR,off,50,00FF80,1,3,Data Panel|\
         CAPI,BOARDA,LIGHT,REC,1,Head/Periscope,PM,off,,,0,2,Light Kit|\
         CAPI,BOARDA,LIGHT,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,LIGHT,MODES?,0", 0),
        "CAPI,BOARDA,LIGHT,MODE,0,0,Off|CAPI,BOARDA,LIGHT,MODE,0,1,Obi Wan|\
         CAPI,BOARDA,LIGHT,MODE,0,2,Sith|CAPI,BOARDA,LIGHT,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,LIGHT,POWER,*,1*8E", 0),
        "CAPI,BOARDA,LIGHT,OK,POWER,-"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,LIGHT,BRIGHT,0,80", 0),
        "CAPI,BOARDA,LIGHT,OK,BRIGHT,0"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,LIGHT,COLOR,0,FF00AA", 0),
        "CAPI,BOARDA,LIGHT,OK,COLOR,0"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,LIGHT,MODE,0,R", 0),
        "CAPI,BOARDA,LIGHT,OK,MODE,0"
    );
    assert!(board.lights().unwrap().last_random);
    assert_eq!(board.config_rev(), 5);
    assert!(!board.dirty());
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,LIGHT,MODE,1,R", 0),
        "CAPI,BOARDA,LIGHT,ERR,MODE,1,unknown"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,LIGHT,MODE,0,3", 0),
        "CAPI,BOARDA,LIGHT,ERR,MODE,0,range"
    );
    let calls = board.lights().unwrap().calls;
    assert_eq!(ask(&mut board, "CAPI,BOARDA,LIGHT,POWER,0,0", 1), "-");
    assert_eq!(board.lights().unwrap().calls, calls);
}

struct FakeAxes {
    calls: usize,
    last_target: i32,
    last_vel: i8,
    last_index: Option<Index>,
    next_result: Result<(), ErrorReason>,
}

impl capabilities::AxisHandler for FakeAxes {
    fn axis_count(&self) -> u8 {
        3
    }
    fn axis_record(&self, index: u8) -> capabilities::AxisRecord<'_> {
        match index {
            0 => capabilities::AxisRecord {
                group: "Head/Lift",
                flags: "H",
                unit: capabilities::AxisUnit::Percent,
                min: 0,
                max: 100,
                pos: Some(25),
                state: capabilities::AxisState::Idle,
                label: "Lifter",
                ..capabilities::AxisRecord::default()
            },
            1 => capabilities::AxisRecord {
                group: "Head/Spin",
                flags: "HRVW",
                unit: capabilities::AxisUnit::Degrees,
                min: 0,
                max: 360,
                pos: None,
                state: capabilities::AxisState::Unhomed,
                label: "Rotary",
                ..capabilities::AxisRecord::default()
            },
            _ => capabilities::AxisRecord {
                group: "Head/Auto",
                flags: "MHRV",
                unit: capabilities::AxisUnit::Steps,
                min: -100,
                max: 100,
                pos: Some(0),
                state: capabilities::AxisState::Held,
                label: "Auto",
                ..capabilities::AxisRecord::default()
            },
        }
    }
    fn move_axis(&mut self, index: u8, target: i32, _speed: Option<u8>) -> Result<(), ErrorReason> {
        self.calls += 1;
        self.last_index = Some(Index::Item(index));
        self.last_target = target;
        self.next_result
    }
    fn move_axis_rel(&mut self, index: u8, delta: i32, _speed: Option<u8>) -> Result<(), ErrorReason> {
        self.calls += 1;
        self.last_index = Some(Index::Item(index));
        self.last_target = delta;
        self.next_result
    }
    fn set_axis_velocity(&mut self, index: u8, speed: i8) -> Result<(), ErrorReason> {
        self.calls += 1;
        self.last_index = Some(Index::Item(index));
        self.last_vel = speed;
        self.next_result
    }
    fn home_axis(&mut self, index: Index) -> Result<(), ErrorReason> {
        self.calls += 1;
        self.last_index = Some(index);
        self.next_result
    }
    fn stop_axis(&mut self, index: Index) -> Result<(), ErrorReason> {
        self.calls += 1;
        self.last_index = Some(index);
        self.next_result
    }
}

#[test]
fn axes() {
    let axes = FakeAxes {
        calls: 0,
        last_target: 0,
        last_vel: 0,
        last_index: None,
        next_result: Ok(()),
    };
    let mut board = Board::new(description(""), 5).with_axes(axes);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,CAPS?", 0),
        "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,5,0,Board A|\
         CAPI,BOARDA,CAPS,CAP,AXIS,1,3|CAPI,BOARDA,CAPS,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,AXIS,LIST?", 0),
        "CAPI,BOARDA,AXIS,REC,0,Head/Lift,H,pct,0,100,25,idle,Lifter|\
         CAPI,BOARDA,AXIS,REC,1,Head/Spin,HRVW,deg,0,360,,unhomed,Rotary|\
         CAPI,BOARDA,AXIS,REC,2,Head/Auto,MHRV,steps,-100,100,0,held,Auto|\
         CAPI,BOARDA,AXIS,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,AXIS,MOVE,0,80,50", 0),
        "CAPI,BOARDA,AXIS,OK,MOVE,0"
    );
    assert_eq!(board.axes().unwrap().last_target, 80);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,AXIS,MOVE,0,101", 0),
        "CAPI,BOARDA,AXIS,ERR,MOVE,0,range"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,AXIS,REL,0,10", 0),
        "CAPI,BOARDA,AXIS,ERR,REL,0,unknown"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,AXIS,VEL,0,20", 0),
        "CAPI,BOARDA,AXIS,ERR,VEL,0,unknown"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,AXIS,REL,1,-45,60", 0),
        "CAPI,BOARDA,AXIS,OK,REL,1"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,AXIS,VEL,1,-80", 0),
        "CAPI,BOARDA,AXIS,OK,VEL,1"
    );
    assert_eq!(board.axes().unwrap().last_vel, -80);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,AXIS,HOME,*", 0),
        "CAPI,BOARDA,AXIS,OK,HOME,-"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,AXIS,MOVE,2,0", 0),
        "CAPI,BOARDA,AXIS,ERR,MOVE,2,managed"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,AXIS,STOP,2", 0),
        "CAPI,BOARDA,AXIS,OK,STOP,2"
    );
    board.axes_mut().unwrap().next_result = Err(ErrorReason::Interlock);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,AXIS,MOVE,0,0", 0),
        "CAPI,BOARDA,AXIS,ERR,MOVE,0,interlock"
    );
    assert_eq!(board.config_rev(), 5);
    assert!(!board.dirty());
    let calls = board.axes().unwrap().calls;
    assert_eq!(ask(&mut board, "CAPI,BOARDA,AXIS,STOP,*", 1), "-");
    assert_eq!(board.axes().unwrap().calls, calls);
}

struct FakeTelem;

impl TelemHandler for FakeTelem {
    fn telem_count(&self) -> u8 {
        2
    }
    fn telem_record(&self, index: u8) -> TelemRecord<'_> {
        if index == 0 {
            TelemRecord {
                group: "Power",
                key: "batt_v",
                telem_type: TelemType::Dec,
                unit: "V",
                flags: "",
                value: "12.4",
                label: "Battery",
                ..TelemRecord::default()
            }
        } else {
            TelemRecord {
                group: "Head/Switches",
                key: "limit_top",
                telem_type: TelemType::Bool,
                unit: "",
                flags: "F",
                value: "1",
                label: "Top Limit",
                ..TelemRecord::default()
            }
        }
    }
}

struct FakeParams {
    calls: usize,
    last_value: String,
    last_index: Option<Index>,
}

impl ParamHandler for FakeParams {
    fn param_count(&self) -> u8 {
        4
    }
    fn param_record(&self, index: u8) -> ParamRecord<'_> {
        match index {
            0 => ParamRecord {
                group: "Motor",
                key: "safe_h",
                param_type: ParamType::Int,
                flags: "A",
                min: Some(0),
                max: Some(100),
                opt_count: 0,
                value: "75",
                label: "Safe Height",
                ..ParamRecord::default()
            },
            1 => ParamRecord {
                group: "Motor",
                key: "gear",
                param_type: ParamType::Enum,
                flags: "B",
                opt_count: 2,
                value: "19:1",
                label: "Gear Ratio",
                ..ParamRecord::default()
            },
            2 => ParamRecord {
                group: "Safety",
                key: "expert",
                param_type: ParamType::Bool,
                value: "0",
                label: "Expert",
                ..ParamRecord::default()
            },
            _ => ParamRecord {
                key: "tag",
                param_type: ParamType::Str,
                flags: "R",
                value: "BoardA",
                label: "Tag",
                ..ParamRecord::default()
            },
        }
    }
    fn param_option(&self, _: u8, opt_index: u8) -> &str {
        ["6.3:1", "19:1"][usize::from(opt_index)]
    }
    fn set_param(&mut self, index: u8, value: &str) -> Result<(), ErrorReason> {
        self.calls += 1;
        self.last_index = Some(Index::Item(index));
        self.last_value = value.to_string();
        Ok(())
    }
    fn save_params(&mut self) -> Result<(), ErrorReason> {
        self.calls += 1;
        Ok(())
    }
    fn reset_params(&mut self, index: Index) -> Result<(), ErrorReason> {
        self.calls += 1;
        self.last_index = Some(index);
        Ok(())
    }
}

#[test]
fn telem_and_params() {
    let params = FakeParams {
        calls: 0,
        last_value: String::new(),
        last_index: None,
    };
    let mut board = Board::new(description(""), 10)
        .with_telem(FakeTelem)
        .with_params(params);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,CAPS?", 0),
        "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,10,0,Board A|\
         CAPI,BOARDA,CAPS,CAP,TELEM,1,2|CAPI,BOARDA,CAPS,CAP,PARAM,1,4|CAPI,BOARDA,CAPS,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,TELEM,LIST?", 0),
        "CAPI,BOARDA,TELEM,REC,0,Power,batt_v,dec,V,,12.4,Battery|\
         CAPI,BOARDA,TELEM,REC,1,Head/Switches,limit_top,bool,,F,1,Top Limit|\
         CAPI,BOARDA,TELEM,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,TELEM,POLL?", 0),
        "CAPI,BOARDA,TELEM,VAL,0,,12.4|CAPI,BOARDA,TELEM,VAL,1,F,1|CAPI,BOARDA,TELEM,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,TELEM,POLL?,2", 0),
        "CAPI,BOARDA,TELEM,ERR,POLL?,2,index"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,LIST?", 0),
        "CAPI,BOARDA,PARAM,REC,0,Motor,safe_h,int,A,0,100,0,75,Safe Height|\
         CAPI,BOARDA,PARAM,REC,1,Motor,gear,enum,B,,,2,19:1,Gear Ratio|\
         CAPI,BOARDA,PARAM,REC,2,Safety,expert,bool,,,,0,0,Expert|\
         CAPI,BOARDA,PARAM,REC,3,,tag,str,R,,,0,BoardA,Tag|\
         CAPI,BOARDA,PARAM,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,OPTS?,1", 0),
        "CAPI,BOARDA,PARAM,OPT,1,0,6.3:1|CAPI,BOARDA,PARAM,OPT,1,1,19:1|CAPI,BOARDA,PARAM,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,SET,0,50", 0),
        "CAPI,BOARDA,PARAM,OK,SET,0"
    );
    assert_eq!(board.params().unwrap().last_value, "50");
    assert_eq!(board.config_rev(), 11);
    assert!(board.dirty());
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,SET,0,101", 0),
        "CAPI,BOARDA,PARAM,ERR,SET,0,range"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,SET,0,abc", 0),
        "CAPI,BOARDA,PARAM,ERR,SET,0,syntax"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,SET,1,6.3:1", 0),
        "CAPI,BOARDA,PARAM,OK,SET,1"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,SET,1,99:1", 0),
        "CAPI,BOARDA,PARAM,ERR,SET,1,range"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,SET,2,1", 0),
        "CAPI,BOARDA,PARAM,OK,SET,2"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,SET,2,yes", 0),
        "CAPI,BOARDA,PARAM,ERR,SET,2,range"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,SET,3,Other", 0),
        "CAPI,BOARDA,PARAM,ERR,SET,3,readonly"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,SAVE", 0),
        "CAPI,BOARDA,PARAM,OK,SAVE,-"
    );
    assert!(!board.dirty());
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,PARAM,RESET,*", 0),
        "CAPI,BOARDA,PARAM,OK,RESET,-"
    );
    assert_eq!(board.params().unwrap().last_index, Some(Index::All));
    assert!(board.dirty());
    let calls = board.params().unwrap().calls;
    assert_eq!(ask(&mut board, "CAPI,BOARDA,PARAM,RESET,*", 1), "-");
    assert_eq!(board.params().unwrap().calls, calls);
}

struct FakeWifiAp {
    enabled: bool,
    calls: usize,
}

impl WifiApHandler for FakeWifiAp {
    fn wifi_ap_status(&self) -> WifiApStatus<'_> {
        WifiApStatus {
            state: if self.enabled {
                WifiApState::On
            } else {
                WifiApState::Off
            },
            ssid: "BoardA-AP",
            ip: if self.enabled { "192.168.4.1" } else { "" },
        }
    }
    fn set_wifi_ap_enabled(&mut self, enabled: bool) -> Result<(), ErrorReason> {
        self.calls += 1;
        self.enabled = enabled;
        Ok(())
    }
}

struct ReadOnlyWifiAp;

impl WifiApHandler for ReadOnlyWifiAp {
    fn wifi_ap_status(&self) -> WifiApStatus<'_> {
        WifiApStatus {
            state: WifiApState::On,
            ssid: "ReadOnlyAP",
            ip: "192.168.4.1",
        }
    }
}

#[test]
fn wifi_ap() {
    let flag_desc = BoardDescription {
        flags: FlagCapabilities {
            wifi_ap: true,
            ..FlagCapabilities::default()
        },
        ..description("")
    };
    let mut flag_only = Board::new(flag_desc, 3);
    assert_eq!(
        ask(&mut flag_only, "CAPI,BOARDA,CAPS?", 0),
        "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,3,0,Board A|\
         CAPI,BOARDA,CAPS,CAP,WIFIAP,1|CAPI,BOARDA,CAPS,END"
    );
    assert_eq!(
        ask(&mut flag_only, "CAPI,BOARDA,WIFIAP,STATUS?", 0),
        "CAPI,BOARDA,WIFIAP,ERR,STATUS?,-,unknown"
    );

    let desc = BoardDescription {
        flags: FlagCapabilities {
            ota: true,
            wifi_ap: true,
            ..FlagCapabilities::default()
        },
        ..description("")
    };
    let mut board = Board::new(desc, 3).with_wifi_ap(FakeWifiAp {
        enabled: false,
        calls: 0,
    });
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,CAPS?", 0),
        "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,3,0,Board A|\
         CAPI,BOARDA,CAPS,CAP,WIFIAP,2|CAPI,BOARDA,CAPS,CAP,OTA,1|CAPI,BOARDA,CAPS,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,WIFIAP,STATUS?", 0),
        "CAPI,BOARDA,WIFIAP,STAT,off,BoardA-AP,|CAPI,BOARDA,WIFIAP,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,WIFIAP,ON", 0),
        "CAPI,BOARDA,WIFIAP,OK,ON,-"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,WIFIAP,STATUS?", 0),
        "CAPI,BOARDA,WIFIAP,STAT,on,BoardA-AP,192.168.4.1|CAPI,BOARDA,WIFIAP,END"
    );
    assert_eq!(board.config_rev(), 3);
    assert!(!board.dirty());
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,WIFIAP,OFF", 0),
        "CAPI,BOARDA,WIFIAP,OK,OFF,-"
    );
    assert!(!board.wifi_ap().unwrap().enabled);
    let calls = board.wifi_ap().unwrap().calls;
    assert_eq!(ask(&mut board, "CAPI,BOARDA,WIFIAP,ON", 1), "-");
    assert_eq!(board.wifi_ap().unwrap().calls, calls);

    let mut ro = Board::new(desc, 3).with_wifi_ap(ReadOnlyWifiAp);
    assert_eq!(
        ask(&mut ro, "CAPI,BOARDA,WIFIAP,OFF", 0),
        "CAPI,BOARDA,WIFIAP,ERR,OFF,-,readonly"
    );
}

#[test]
fn list_servos() {
    let mut board = Board::new(description(""), 0).with_servos(FakeServos::new());
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,LIST?", 0),
        "CAPI,BOARDA,SERVO,REC,0,M0,Body,0,P,1000,2000,500,,idle,Panel 1|\
         CAPI,BOARDA,SERVO,REC,1,M1,Body,0,M,1500,1500,500,,idle,Holo|\
         CAPI,BOARDA,SERVO,REC,2,M2,Body,0,,2100,900,500,,idle,Arm|\
         CAPI,BOARDA,SERVO,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,LIST?,2", 0),
        "CAPI,BOARDA,SERVO,REC,2,M2,Body,0,,2100,900,500,,idle,Arm|CAPI,BOARDA,SERVO,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,LIST?,3", 0),
        "CAPI,BOARDA,SERVO,ERR,LIST?,3,index"
    );
    assert_eq!(ask(&mut board, "CAPI,BOARDA,SERVO,LIST?,3", 1), "-");
    assert_eq!(ask(&mut board, "CAPI,BOARDA,SERVO,LIST?", 5), "-");
}

#[test]
fn list_commands() {
    let mut board = Board::new(description(""), 0).with_commands(FakeCommands);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,CMD,LIST?", 0),
        "CAPI,BOARDA,CMD,REC,0,,:OP01|CAPI,BOARDA,CMD,DESC,0,Open panel 1|\
         CAPI,BOARDA,CMD,REC,1,2500,:SE01|\
         CAPI,BOARDA,CMD,REC,2,,@1T5|CAPI,BOARDA,CMD,DESC,2,Scream, then stop|\
         CAPI,BOARDA,CMD,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,CMD,LIST?,2", 0),
        "CAPI,BOARDA,CMD,REC,2,,@1T5|CAPI,BOARDA,CMD,DESC,2,Scream, then stop|CAPI,BOARDA,CMD,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,CMD,LIST?,1", 0),
        "CAPI,BOARDA,CMD,REC,1,2500,:SE01|CAPI,BOARDA,CMD,END"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,CMD,LIST?,9", 0),
        "CAPI,BOARDA,CMD,ERR,LIST?,9,index"
    );
    assert_eq!(ask(&mut board, "CAPI,BOARDA,CMD,LIST?,9", 1), "-");
    assert_eq!(ask(&mut board, "CAPI,BOARDA,CMD,LIST?", 6), "-");
}

#[test]
fn writes() {
    let mut board = Board::new(description(""), 65535).with_servos(FakeServos::new());
    let fake = |board: &Board<'_, FakeServos>| board.servos().unwrap().last_call.clone();

    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,SET,0,LABEL,Door", 0),
        "CAPI,BOARDA,SERVO,OK,SET,0"
    );
    assert_eq!(fake(&board), "set 0 LABEL");
    assert_eq!(board.servos().unwrap().servos[0].label, "Door");
    // SET changes config_rev, which wraps, and sets dirty; SAVE clears dirty.
    assert_eq!(board.config_rev(), 0);
    assert!(board.dirty());
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,SAVE", 0),
        "CAPI,BOARDA,SERVO,OK,SAVE,-"
    );
    assert!(!board.dirty());
    assert_eq!(board.config_rev(), 0);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,RESET,*", 0),
        "CAPI,BOARDA,SERVO,OK,RESET,-"
    );
    assert_eq!(fake(&board), "reset *");
    assert_eq!(board.config_rev(), 1);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,RELAX,2", 0),
        "CAPI,BOARDA,SERVO,OK,RELAX,2"
    );
    assert_eq!(fake(&board), "relax 2");
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,HOME", 0),
        "CAPI,BOARDA,SERVO,OK,HOME,-"
    );
    assert_eq!(fake(&board), "home");
    assert_eq!(board.config_rev(), 1); // MOVE, HOME and RELAX change no setting

    // A write runs only at line 0, so a later page never repeats it.
    let calls = board.servos().unwrap().calls;
    assert_eq!(ask(&mut board, "CAPI,BOARDA,SERVO,HOME", 1), "-");
    assert_eq!(board.servos().unwrap().calls, calls);

    // Checks the board makes before calling the handler.
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,SET,3,OPEN,1", 0),
        "CAPI,BOARDA,SERVO,ERR,SET,3,index"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,1,50%", 0),
        "CAPI,BOARDA,SERVO,ERR,MOVE,1,managed"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,SET,1,SPEED,5", 0),
        "CAPI,BOARDA,SERVO,ERR,SET,1,managed"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,RELAX,5", 0),
        "CAPI,BOARDA,SERVO,ERR,RELAX,5,index"
    );
    assert_eq!(board.servos().unwrap().calls, calls);
    // A malformed request: ERR at line 0, nothing after.
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,0,101%", 0),
        "CAPI,BOARDA,SERVO,ERR,MOVE,0,range"
    );
    assert_eq!(ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,0,101%", 1), "-");

    // The handler's own refusal.
    board.servos_mut().unwrap().next_result = Err(ErrorReason::Readonly);
    let rev = board.config_rev();
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,SET,0,GROUP,Head", 0),
        "CAPI,BOARDA,SERVO,ERR,SET,0,readonly"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,RESET,0", 0),
        "CAPI,BOARDA,SERVO,ERR,RESET,0,readonly"
    );
    assert_eq!(board.config_rev(), rev);
    board.servos_mut().unwrap().next_result = Err(ErrorReason::Storage);
    board.settings_changed();
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,SAVE", 0),
        "CAPI,BOARDA,SERVO,ERR,SAVE,-,storage"
    );
    assert!(board.dirty());
}

#[test]
fn moves() {
    let mut board = Board::new(description(""), 0).with_servos(FakeServos::new());
    let last = |board: &Board<'_, FakeServos>| board.servos().unwrap().last_move.unwrap();
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,0,25%,300", 0),
        "CAPI,BOARDA,SERVO,OK,MOVE,0"
    );
    assert_eq!(
        last(&board),
        ServoMove {
            us: 1250,
            percent: Some(25),
            ms: Some(300),
            easing: MoveEasing::Linear,
        }
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,0,50%,,O", 0),
        "CAPI,BOARDA,SERVO,OK,MOVE,0"
    );
    assert_eq!(last(&board).ms, None);
    assert_eq!(last(&board).easing, MoveEasing::EaseOut);
    // Servo 2 is mounted the other way round: closed 2100, open 900.
    ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,2,100%", 0);
    assert_eq!(last(&board).us, 900);
    ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,2,0%", 0);
    assert_eq!(last(&board).us, 2100);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,2,900", 0),
        "CAPI,BOARDA,SERVO,OK,MOVE,2"
    );
    assert_eq!(last(&board).percent, None);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,2,899", 0),
        "CAPI,BOARDA,SERVO,ERR,MOVE,2,range"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,2,2101", 0),
        "CAPI,BOARDA,SERVO,ERR,MOVE,2,range"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,2,2100", 0),
        "CAPI,BOARDA,SERVO,OK,MOVE,2"
    );
    // The board's own stop holds motion: MOVE and HOME are refused, RELAX still works.
    board.servos_mut().unwrap().next_result = Err(ErrorReason::Stopped);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVE,2,50%", 0),
        "CAPI,BOARDA,SERVO,ERR,MOVE,2,stopped"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,HOME", 0),
        "CAPI,BOARDA,SERVO,ERR,HOME,-,stopped"
    );
    board.servos_mut().unwrap().next_result = Ok(());
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,RELAX,*", 0),
        "CAPI,BOARDA,SERVO,OK,RELAX,-"
    );
}

struct RecordingServos {
    inner: FakeServos,
    seen_us: [u16; 3],
}

impl ServoHandler for RecordingServos {
    fn servo_count(&self) -> u8 {
        self.inner.servo_count()
    }
    fn servo_record(&self, index: u8) -> ServoRecord<'_> {
        self.inner.servo_record(index)
    }
    fn set_servo(&mut self, index: u8, setting: ServoSetting<'_>) -> Result<(), ErrorReason> {
        self.inner.set_servo(index, setting)
    }
    fn move_servo(&mut self, index: u8, servo_move: ServoMove) -> Result<(), ErrorReason> {
        self.seen_us[usize::from(index)] = servo_move.us;
        self.inner.move_servo(index, servo_move)
    }
    fn home_servos(&mut self) -> Result<(), ErrorReason> {
        self.inner.home_servos()
    }
    fn relax_servos(&mut self, index: Index) -> Result<(), ErrorReason> {
        self.inner.relax_servos(index)
    }
    fn reset_servos(&mut self, index: Index) -> Result<(), ErrorReason> {
        self.inner.reset_servos(index)
    }
    fn save_servos(&mut self) -> Result<(), ErrorReason> {
        self.inner.save_servos()
    }
}

struct BatchServos {
    inner: FakeServos,
    last_mask: u32,
    batch_calls: usize,
    last_batch_move: Option<ServoMove>,
}

impl ServoHandler for BatchServos {
    fn servo_count(&self) -> u8 {
        self.inner.servo_count()
    }
    fn servo_record(&self, index: u8) -> ServoRecord<'_> {
        self.inner.servo_record(index)
    }
    fn set_servo(&mut self, index: u8, setting: ServoSetting<'_>) -> Result<(), ErrorReason> {
        self.inner.set_servo(index, setting)
    }
    fn move_servo(&mut self, index: u8, servo_move: ServoMove) -> Result<(), ErrorReason> {
        self.inner.move_servo(index, servo_move)
    }
    fn move_servos(&mut self, mask: u32, servo_move: ServoMove) -> Result<(), ErrorReason> {
        self.last_mask = mask;
        self.last_batch_move = Some(servo_move);
        self.batch_calls += 1;
        self.inner.next_result
    }
    fn home_servos(&mut self) -> Result<(), ErrorReason> {
        self.inner.home_servos()
    }
    fn relax_servos(&mut self, index: Index) -> Result<(), ErrorReason> {
        self.inner.relax_servos(index)
    }
    fn reset_servos(&mut self, index: Index) -> Result<(), ErrorReason> {
        self.inner.reset_servos(index)
    }
    fn save_servos(&mut self) -> Result<(), ErrorReason> {
        self.inner.save_servos()
    }
}

#[test]
fn moves_batch() {
    // Default move_servos fallback converts % per servo.
    let mut board = Board::new(description(""), 0).with_servos(RecordingServos {
        inner: FakeServos::new(),
        seen_us: [0; 3],
    });
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVES,5,100%,,IO", 0),
        "CAPI,BOARDA,SERVO,OK,MOVES,-"
    );
    assert_eq!(board.servos().unwrap().inner.calls, 2);
    assert_eq!(board.servos().unwrap().seen_us, [2000, 0, 900]);
    assert_eq!(
        board.servos().unwrap().inner.last_move.unwrap().easing,
        MoveEasing::EaseInOut
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVES,5,1500,200,I", 0),
        "CAPI,BOARDA,SERVO,OK,MOVES,-"
    );
    assert_eq!(board.servos().unwrap().seen_us, [1500, 0, 1500]);
    let calls = board.servos().unwrap().inner.calls;
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVES,A,50%", 0),
        "CAPI,BOARDA,SERVO,ERR,MOVES,-,index"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVES,6,899", 0),
        "CAPI,BOARDA,SERVO,ERR,MOVES,-,managed"
    );
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVES,5,950", 0),
        "CAPI,BOARDA,SERVO,ERR,MOVES,-,range"
    );
    assert_eq!(board.servos().unwrap().inner.calls, calls);
    board.servos_mut().unwrap().inner.next_result = Err(ErrorReason::Stopped);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVES,5,50%", 0),
        "CAPI,BOARDA,SERVO,ERR,MOVES,-,stopped"
    );
    assert_eq!(board.servos().unwrap().inner.calls, calls + 1);

    // Custom override through a borrowed &mut handler.
    let mut batch = BatchServos {
        inner: FakeServos::new(),
        last_mask: 0,
        batch_calls: 0,
        last_batch_move: None,
    };
    let mut board = Board::new(description(""), 0).with_servos(&mut batch);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,MOVES,5,75%,130,B", 0),
        "CAPI,BOARDA,SERVO,OK,MOVES,-"
    );
    assert_eq!(ask(&mut board, "CAPI,BOARDA,SERVO,MOVES,5,50%", 1), "-");
    assert_eq!(board.servos().unwrap().batch_calls, 1);
    assert_eq!(board.servos().unwrap().last_mask, 5);
    assert_eq!(
        board.servos().unwrap().last_batch_move,
        Some(ServoMove {
            us: 0,
            percent: Some(75),
            ms: Some(130),
            easing: MoveEasing::BounceOut,
        })
    );
}

#[test]
fn servo_math() {
    let servos = FakeServos::new();
    let mut servo = servos.servo_record(2);
    assert_eq!((servo.closed_us, servo.open_us), (2100, 900));
    assert_eq!(percent_to_us(&servo, 0), 2100);
    assert_eq!(percent_to_us(&servo, 50), 1500);
    assert_eq!(percent_to_us(&servo, 51), 1488); // 2100 - 612
    assert_eq!(percent_to_us(&servo, 100), 900);
    servo.closed_us = 1000;
    servo.open_us = 1003;
    assert_eq!(percent_to_us(&servo, 50), 1002); // 1.5 rounds up
    // |Δus| / |open - closed| × speed_ms
    servo.open_us = 2000;
    assert_eq!(move_duration_ms(&servo, 1500, 1250, 1000), 250);
    assert_eq!(move_duration_ms(&servo, 1000, 2000, 1000), 1000);
    assert_eq!(move_duration_ms(&servo, 0, 65535, 65535), 65535);
    servo.open_us = 1000;
    assert_eq!(move_duration_ms(&servo, 1000, 2000, 1000), 0);
}

#[test]
fn unwritable_line() {
    // A handler that gives a field over its limit: that line is sent as nothing.
    let mut servos = FakeServos::new();
    servos.servos[0].label = "Label=bad".into();
    let mut board = Board::new(description(""), 0).with_servos(servos);
    assert_eq!(
        ask(&mut board, "CAPI,BOARDA,SERVO,LIST?,0", 0),
        "-|CAPI,BOARDA,SERVO,END"
    );
}

#[test]
fn exchange_form() {
    // On CAN an empty line ends the reply, so `more` goes with a line only.
    let mut servos = FakeServos::new();
    servos.servos[0].label = "Label=bad".into();
    let mut board = Board::new(description(""), 0).with_servos(&mut servos);
    let mut out = [0u8; MAX_REPLY_LENGTH];
    assert_eq!(
        board.answer_exchange(b"CAPI,BOARDA,SERVO,LIST?,0", 0, &mut out),
        (0, false)
    );
    let (length, more) = board.answer_exchange(b"CAPI,BOARDA,SERVO,LIST?,0", 1, &mut out);
    assert!(length > 0 && !more);
    // A borrowed handler works too, and the board can hand it back.
    assert_eq!(board.servos().unwrap().servo_count(), 3);
    assert!(board.commands().is_none());
    assert!(board.commands_mut().is_none());
    assert_eq!(board.description().id, "BOARDA");

    // Every write goes through a borrowed handler as through an owned one.
    let mut servos = FakeServos::new();
    let commands = FakeCommands;
    let mut board = Board::new(description(""), 0)
        .with_servos(&mut servos)
        .with_commands(&commands);
    for (request, call) in [
        ("CAPI,BOARDA,SERVO,SET,0,OPEN,1900", "set 0 OPEN"),
        ("CAPI,BOARDA,SERVO,MOVE,0,1500", "move 0 1500"),
        ("CAPI,BOARDA,SERVO,HOME", "home"),
        ("CAPI,BOARDA,SERVO,RELAX,0", "relax 0"),
        ("CAPI,BOARDA,SERVO,RESET,0", "reset 0"),
        ("CAPI,BOARDA,SERVO,SAVE", "save"),
    ] {
        assert!(ask(&mut board, request, 0).contains(",OK,"), "{request}");
        assert_eq!(board.servos().unwrap().last_call, call);
    }
    assert!(ask(&mut board, "CAPI,BOARDA,CMD,LIST?,1", 0).starts_with("CAPI,BOARDA,CMD,REC,1,2500,:SE01"));
}
