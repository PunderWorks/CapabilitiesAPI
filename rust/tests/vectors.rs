//! Runs every case in `vectors/serial.jsonl`, the spec's shared test vectors,
//! the same way the C++ library's `test/test_vectors` does: a line parses to
//! the expected fields, and formatting it gives the line back.

use capabilities::{
    ArgType, AxisState, AxisUnit, CapabilitySet, Index, LightModeTarget, LightState, MAX_REPLY_LENGTH,
    MAX_REQUEST_LENGTH, MoveEasing, MoveTarget, ParamType, ParsedRequest, Reply, ReplyBody, Request,
    RequestBody, RequestError, ServoSetting, ServoState, TelemType, WifiApState, check_checksum,
    format_reply, format_request, parse_reply, parse_request, write_checksum,
};
use serde_json::Value;

const BOARD_ID: &str = "BOARDA";
const CAPABILITIES: CapabilitySet = CapabilitySet {
    servo: true,
    cmd: true,
    sys: true,
    light: true,
    axis: true,
    telem: true,
    param: true,
    wifi_ap: true,
};

/// The `key=value;...` form, sorted, that the C++ test compares too: a nested
/// object's keys become `key.inner`, and JSON null is `null`.
#[derive(Default)]
struct Items(Vec<String>);

impl Items {
    fn raw(&mut self, key: &str, value: impl std::fmt::Display) {
        self.0.push(format!("{key}={value}"));
    }
    fn nullable(&mut self, key: &str, value: Option<impl std::fmt::Display>) {
        match value {
            Some(value) => self.raw(key, value),
            None => self.raw(key, "null"),
        }
    }
    fn render(mut self) -> String {
        self.0.sort();
        self.0.join(";")
    }
}

fn canonical(fields: &Value) -> String {
    let mut items = Items::default();
    for (key, value) in fields.as_object().expect("an object") {
        match value {
            Value::Object(inner) => {
                for (inner_key, inner_value) in inner {
                    items.raw(&format!("{key}.{inner_key}"), render_value(inner_value));
                }
            }
            _ => items.raw(key, render_value(value)),
        }
    }
    items.render()
}

fn render_value(value: &Value) -> String {
    match value {
        Value::String(text) => text.clone(),
        other => other.to_string(),
    }
}

fn render_request(request: &Request) -> String {
    let mut items = Items::default();
    let body = &request.body;
    items.raw("board", request.board);
    items.raw("verb", body.verb().name());
    if let Some(index) = body.index() {
        match index {
            Index::All => items.raw("n", "*"),
            Index::Item(index) => items.raw("n", index),
        }
    }
    match *body {
        RequestBody::Who { nonce } => items.raw("nonce", nonce),
        RequestBody::CapsQuery => {}
        _ => items.raw("cap", request.capability.name()),
    }
    match *body {
        RequestBody::Set { setting, .. } => {
            items.raw("field", setting.field().name());
            match setting {
                ServoSetting::Closed(us) | ServoSetting::Open(us) => items.raw("us", us),
                ServoSetting::Speed(ms) => items.raw("ms", ms),
                ServoSetting::Accel(accel) => items.nullable("accel", accel),
                ServoSetting::Label(label) => items.raw("label", label),
                ServoSetting::Group(group) => items.raw("group", group),
            }
        }
        RequestBody::Move {
            target, ms, easing, ..
        } => {
            match target {
                MoveTarget::Microseconds(us) => items.raw("target.us", us),
                MoveTarget::Percent(percent) => items.raw("target.percent", percent),
            }
            items.nullable("ms", ms);
            if easing != MoveEasing::Linear {
                items.raw("easing", easing.name());
            }
        }
        RequestBody::Moves {
            mask,
            target,
            ms,
            easing,
        } => {
            items.raw("mask", mask);
            match target {
                MoveTarget::Microseconds(us) => items.raw("target.us", us),
                MoveTarget::Percent(percent) => items.raw("target.percent", percent),
            }
            items.nullable("ms", ms);
            if easing != MoveEasing::Linear {
                items.raw("easing", easing.name());
            }
        }
        RequestBody::Power { on, .. } => items.raw("on", u8::from(on)),
        RequestBody::Bright { percent, .. } => items.raw("percent", percent),
        RequestBody::Color { rgb, .. } => items.raw("color", format!("{rgb:06X}")),
        RequestBody::Mode { mode, .. } => match mode {
            LightModeTarget::Index(m) => items.raw("mode", m),
            LightModeTarget::Random => items.raw("mode", "R"),
        },
        RequestBody::AxisMove { target, speed, .. } => {
            items.raw("target", target);
            items.nullable("speed", speed);
        }
        RequestBody::AxisRel { delta, speed, .. } => {
            items.raw("delta", delta);
            items.nullable("speed", speed);
        }
        RequestBody::AxisVel { speed, .. } => items.raw("speed", speed),
        RequestBody::ParamSet { value, .. } => items.raw("value", value),
        _ => {}
    }
    items.render()
}

fn render_error(error: &RequestError) -> String {
    let mut items = Items::default();
    items.raw("verb", error.verb_name);
    items.nullable("n", error.index);
    items.raw("reason", error.reason.name());
    items.render()
}

fn render_light(items: &mut Items, light: &capabilities::LightRecord) {
    items.raw("n", light.index);
    items.raw("group", light.group);
    items.raw("flags", light.flags);
    items.raw("state", light.state.name().unwrap_or("unknown"));
    items.nullable("brightness", light.brightness);
    items.nullable("color", light.color.map(|c| format!("{c:06X}")));
    items.nullable("mode", light.mode);
    items.raw("mode_count", light.mode_count);
    items.raw("label", light.label);
}

fn render_axis(items: &mut Items, axis: &capabilities::AxisRecord) {
    items.raw("n", axis.index);
    items.raw("group", axis.group);
    items.raw("flags", axis.flags);
    items.raw("unit", axis.unit.name().unwrap_or("unknown"));
    items.raw("min", axis.min);
    items.raw("max", axis.max);
    items.nullable("pos", axis.pos);
    items.raw("state", axis.state.name().unwrap_or("unknown"));
    items.raw("label", axis.label);
}

fn render_telem(items: &mut Items, telem: &capabilities::TelemRecord) {
    items.raw("n", telem.index);
    items.raw("group", telem.group);
    items.raw("key", telem.key);
    items.raw("type", telem.telem_type.name().unwrap_or("unknown"));
    items.raw("unit", telem.unit);
    items.raw("flags", telem.flags);
    items.raw("value", telem.value);
    items.raw("label", telem.label);
}

fn render_param(items: &mut Items, param: &capabilities::ParamRecord) {
    items.raw("n", param.index);
    items.raw("group", param.group);
    items.raw("key", param.key);
    items.raw("type", param.param_type.name().unwrap_or("unknown"));
    items.raw("flags", param.flags);
    items.nullable("min", param.min);
    items.nullable("max", param.max);
    items.raw("opt_count", param.opt_count);
    items.raw("value", param.value);
    items.raw("label", param.label);
}

fn render_servo(items: &mut Items, servo: &capabilities::ServoRecord) {
    items.raw("n", servo.index);
    items.raw("channel", servo.channel);
    items.raw("group", servo.group);
    items.raw("legacy_mask", servo.legacy_mask);
    items.raw("flags", servo.flags);
    items.raw("closed_us", servo.closed_us);
    items.raw("open_us", servo.open_us);
    items.raw("speed_ms", servo.speed_ms);
    items.nullable("accel", servo.accel);
    items.raw("state", servo.state.name().unwrap_or("unknown"));
    items.raw("label", servo.label);
}

fn render_reply(reply: &Reply) -> String {
    let mut items = Items::default();
    items.raw("board", reply.board);
    items.raw("cap", reply.capability);
    items.raw("kind", reply.body.kind().name());
    let date = |date: &str| (!date.is_empty()).then(|| date.to_string());
    match reply.body {
        ReplyBody::Here { nonce, info } => {
            items.raw("nonce", nonce);
            items.raw("protocol", info.protocol);
            items.raw("name", info.name);
            items.raw("firmware", info.firmware);
            items.nullable("firmware_date", date(info.firmware_date));
            items.nullable("config_rev", info.config_rev);
        }
        ReplyBody::Header(info) => {
            items.raw("protocol", info.protocol);
            items.raw("board_type", info.board_type);
            items.raw("firmware", info.firmware);
            items.nullable("firmware_date", date(info.firmware_date));
            items.nullable("config_rev", info.config_rev);
            items.raw("dirty", info.dirty);
            items.raw("name", info.name);
        }
        ReplyBody::Description { index, text } => {
            if let Some(index) = index {
                items.raw("n", index);
            }
            items.raw("description", text);
        }
        ReplyBody::Capability(entry) => {
            items.raw("name", entry.name);
            items.raw("version", entry.version);
            items.nullable("count", entry.count);
        }
        ReplyBody::Servo(servo) => render_servo(&mut items, &servo),
        ReplyBody::Command(command) => {
            items.raw("n", command.index);
            items.nullable("duration_ms", command.duration_ms);
            items.raw("command", command.command);
            if !command.group.is_empty() || !command.flags.is_empty() {
                items.raw("group", command.group);
            }
            if !command.flags.is_empty() {
                items.raw("flags", command.flags);
            }
        }
        ReplyBody::CommandArg(arg) => {
            items.raw("n", arg.command_index);
            items.raw("a", arg.arg_index);
            items.raw("name", arg.name);
            items.raw("type", arg.arg_type.name().unwrap_or("unknown"));
            items.raw("flags", arg.flags);
            items.nullable("min", arg.min);
            items.nullable("max", arg.max);
            items.raw("default", arg.default_value);
            items.raw("detail", arg.detail);
        }
        ReplyBody::Ok { verb, index } => {
            items.raw("verb", verb);
            items.nullable("n", index);
        }
        ReplyBody::Error { verb, index, reason } => {
            items.raw("verb", verb);
            items.nullable("n", index);
            items.raw("reason", reason);
        }
        ReplyBody::End => {}
        ReplyBody::Prefix { prefix, flags } => {
            items.raw("prefix", prefix);
            if !flags.is_empty() {
                items.raw("flags", flags);
            }
        }
        ReplyBody::Light(light) => render_light(&mut items, &light),
        ReplyBody::Axis(axis) => render_axis(&mut items, &axis),
        ReplyBody::Telem(telem) => render_telem(&mut items, &telem),
        ReplyBody::TelemVal(val) => {
            items.raw("n", val.index);
            items.raw("flags", val.flags);
            items.raw("value", val.value);
        }
        ReplyBody::Param(param) => render_param(&mut items, &param),
        ReplyBody::ParamOpt(opt) => {
            items.raw("n", opt.param_index);
            items.raw("o", opt.option_index);
            items.raw("value", opt.value);
        }
        ReplyBody::WifiApStatus(status) => {
            items.raw("state", status.state.name().unwrap_or("unknown"));
            items.raw("ssid", status.ssid);
            items.raw("ip", status.ip);
        }
        ReplyBody::LightMode(mode) => {
            items.raw("n", mode.zone_index);
            items.raw("m", mode.mode_index);
            items.raw("label", mode.label);
        }
    }
    items.render()
}

struct Case {
    where_: String,
    request: bool,
    line: String,
    json: Value,
}

fn cases() -> Vec<Case> {
    let path = concat!(env!("CARGO_MANIFEST_DIR"), "/../vectors/serial.jsonl");
    let text = std::fs::read_to_string(path).expect("vectors/serial.jsonl");
    text.lines()
        .enumerate()
        .filter(|(_, line)| !line.trim().is_empty())
        .map(|(number, line)| {
            let json: Value = serde_json::from_str(line).expect("a JSON case");
            let line_text = json["line"].as_str().expect("a line").to_string();
            Case {
                where_: format!("vectors/serial.jsonl:{}: {line_text}", number + 1),
                request: json["dir"] == "request",
                line: line_text,
                json,
            }
        })
        .collect()
}

/// The line as formatting writes it: with its checksum, even when the vector
/// leaves it off.
fn signed(line: &str) -> String {
    let (status, _) = check_checksum(line.as_bytes());
    match status {
        capabilities::ChecksumStatus::Absent => {
            format!(
                "{line}{}",
                std::str::from_utf8(&write_checksum(line.as_bytes())).unwrap()
            )
        }
        _ => line.to_string(),
    }
}

#[test]
fn requests() {
    let mut checked = 0;
    for case in cases().iter().filter(|case| case.request) {
        let where_ = &case.where_;
        let parsed = parse_request(case.line.as_bytes(), BOARD_ID, CAPABILITIES);
        if case.json.get("ignore").is_some() {
            assert_eq!(parsed, ParsedRequest::Ignore, "{where_}");
        } else if let Some(error) = case.json.get("error") {
            let ParsedRequest::Error(found) = parsed else {
                panic!("{where_}: {parsed:?}")
            };
            assert_eq!(render_error(&found), canonical(error), "{where_}");
        } else {
            let ParsedRequest::Request(request) = parsed else {
                panic!("{where_}: {parsed:?}")
            };
            let expected = canonical(&case.json["expect"]);
            assert_eq!(render_request(&request), expected, "{where_}");
            let mut buffer = [0u8; MAX_REQUEST_LENGTH];
            let length = format_request(&request, &mut buffer).unwrap_or_else(|| panic!("{where_}"));
            let formatted = std::str::from_utf8(&buffer[..length]).unwrap();
            let ParsedRequest::Request(again) = parse_request(&buffer[..length], BOARD_ID, CAPABILITIES)
            else {
                panic!("{where_}: formatted line failed to re-parse: {formatted}");
            };
            assert_eq!(render_request(&again), expected, "{where_}");
            let signed_line = signed(&case.line);
            // Canonical formatting omits explicit default `,L`.
            if let Some(pos) = signed_line.find(",L*") {
                let prefix = &signed_line[..pos];
                let checksum = write_checksum(prefix.as_bytes());
                let canonical = format!("{prefix}{}", std::str::from_utf8(&checksum).unwrap());
                assert_eq!(formatted, canonical, "{where_}");
            } else {
                assert_eq!(formatted, signed_line, "{where_}");
            }
        }
        checked += 1;
    }
    assert!(checked > 40, "{checked} request cases");
}

#[test]
fn replies() {
    let mut checked = 0;
    for case in cases().iter().filter(|case| !case.request) {
        let where_ = &case.where_;
        let parsed = parse_reply(case.line.as_bytes());
        if case.json.get("ignore").is_some() {
            assert_eq!(parsed, None, "{where_}");
        } else {
            let reply = parsed.unwrap_or_else(|| panic!("{where_}: not read"));
            let expected = canonical(&case.json["expect"]);
            assert_eq!(render_reply(&reply), expected, "{where_}");
            // A state or arg type this crate doesn't know can't be written back.
            if matches!(reply.body, ReplyBody::Servo(servo) if servo.state == ServoState::Unknown)
                || matches!(reply.body, ReplyBody::CommandArg(arg) if arg.arg_type == ArgType::Unknown)
                || matches!(reply.body, ReplyBody::Light(light) if light.state == LightState::Unknown)
                || matches!(reply.body, ReplyBody::Axis(axis) if axis.unit == AxisUnit::Unknown || axis.state == AxisState::Unknown)
                || matches!(reply.body, ReplyBody::Telem(telem) if telem.telem_type == TelemType::Unknown)
                || matches!(reply.body, ReplyBody::Param(param) if param.param_type == ParamType::Unknown)
                || matches!(reply.body, ReplyBody::WifiApStatus(status) if status.state == WifiApState::Unknown)
            {
                let mut buffer = [0u8; MAX_REPLY_LENGTH];
                assert_eq!(format_reply(&reply, &mut buffer), None, "{where_}");
            } else {
                let mut buffer = [0u8; MAX_REPLY_LENGTH];
                let length = format_reply(&reply, &mut buffer).unwrap_or_else(|| panic!("{where_}"));
                // Formatting then parsing again reads the same.
                let again = parse_reply(&buffer[..length]).unwrap_or_else(|| panic!("{where_}"));
                assert_eq!(render_reply(&again), expected, "{where_}");
                // And gives back the same line, unless the reader dropped
                // something: fields after the known ones, or a malformed date.
                let date_dropped = match reply.body {
                    ReplyBody::Here { info, .. } | ReplyBody::Header(info) => info.firmware_date.is_empty(),
                    _ => false,
                };
                if reply.extra_fields == 0 && !date_dropped {
                    assert_eq!(
                        std::str::from_utf8(&buffer[..length]).unwrap(),
                        case.line,
                        "{where_}"
                    );
                }
            }
        }
        checked += 1;
    }
    assert!(checked > 25, "{checked} reply cases");
}
