#include "capabilities/reply.h"

#include <string.h>

#include "capabilities/checksum.h"
#include "capabilities/line_writer.h"

namespace capabilities {

namespace {

const char kPrefix[] = "CAPI,";
const size_t kPrefixLength = 5;

// Field readers for replies. Each returns false when the field is missing or
// malformed, which makes the client ignore the line.

bool readText(FieldReader& fields, uint8_t min, uint8_t max, Span& out) {
  return fields.next(out) && isValidText(out, min, max);
}

bool readNumber(FieldReader& fields, uint32_t min, uint32_t max, uint32_t& out) {
  Span text;
  return fields.next(text) && parseDecimal(text, max, out) == NumberStatus::kOk && out >= min;
}

template <typename T>
bool readNumber(FieldReader& fields, uint32_t min, uint32_t max, T& out) {
  uint32_t value = 0;
  if (!readNumber(fields, min, max, value)) return false;
  out = static_cast<T>(value);
  return true;
}

// A number that may be left empty. A missing field counts as empty.
template <typename T>
bool readOptional(FieldReader& fields, uint32_t max, bool& present, T& out) {
  Span text;
  present = false;
  if (!fields.next(text) || text.empty()) return true;
  uint32_t value = 0;
  if (parseDecimal(text, max, value) != NumberStatus::kOk) return false;
  present = true;
  out = static_cast<T>(value);
  return true;
}

// `-` for no index, as OK and ERR write it.
bool readEchoedIndex(FieldReader& fields, Reply& reply) {
  Span text;
  if (!fields.next(text)) return false;
  if (text.equals("-")) return true;
  uint32_t value = 0;
  if (parseDecimal(text, kMaxIndex, value) != NumberStatus::kOk) return false;
  reply.hasIndex = true;
  reply.index = static_cast<uint8_t>(value);
  return true;
}

// firmware_date: a reader treats anything but YYYY-MM-DD as empty.
bool readDate(FieldReader& fields, Span& out) {
  if (!fields.next(out)) return false;
  if (!isValidDate(out)) out = Span::of(out.data, 0);
  return true;
}

bool readHere(FieldReader& fields, Reply& reply) {
  BoardInfo& info = reply.info;
  return fields.next(reply.nonce) && isValidNonce(reply.nonce) &&
         readNumber(fields, 1, 255, info.protocol) &&
         readText(fields, 1, kMaxNameLength, info.name) &&
         readText(fields, 1, kMaxFirmwareLength, info.firmware) && readDate(fields, info.firmwareDate) &&
         readOptional(fields, 65535, info.hasConfigRev, info.configRev);
}

bool readHeader(FieldReader& fields, Reply& reply) {
  BoardInfo& info = reply.info;
  Span dirty;
  if (!(readNumber(fields, 1, 255, info.protocol) &&
        readText(fields, 1, kMaxBoardTypeLength, info.boardType) &&
        readText(fields, 1, kMaxFirmwareLength, info.firmware) && readDate(fields, info.firmwareDate) &&
        readOptional(fields, 65535, info.hasConfigRev, info.configRev) && fields.next(dirty))) {
    return false;
  }
  if (!dirty.equals("0") && !dirty.equals("1")) return false;
  info.dirty = dirty.equals("1");
  return readText(fields, 1, kMaxNameLength, info.name);
}

bool readDescription(FieldReader& fields, Reply& reply) {
  if (reply.capability != Capability::kCaps) {
    if (!readNumber(fields, 0, kMaxIndex, reply.index)) return false;
    reply.hasIndex = true;
  }
  if (!fields.rest(reply.text)) reply.text = Span();
  return reply.text.size <= kMaxDescriptionLength;
}

bool readCapability(FieldReader& fields, Reply& reply) {
  CapabilityEntry& entry = reply.entry;
  return fields.next(entry.name) && isValidCapabilityName(entry.name) &&
         readNumber(fields, 1, 255, entry.version) &&
         readOptional(fields, kMaxIndex, entry.hasCount, entry.count);
}

bool readServo(FieldReader& fields, ServoRecord& servo) {
  Span mask;
  if (!(readNumber(fields, 0, kMaxIndex, servo.index) && fields.next(servo.channel) &&
        isValidChannel(servo.channel) && fields.next(servo.group) && isValidGroup(servo.group) &&
        fields.next(mask) && parseHex(mask, servo.legacyMask) && fields.next(servo.flags) &&
        isValidFlags(servo.flags) && readNumber(fields, 0, 65535, servo.closedUs) &&
        readNumber(fields, 0, 65535, servo.openUs) && readNumber(fields, 0, 65535, servo.speedMs) &&
        readOptional(fields, 255, servo.hasAccel, servo.accel))) {
    return false;
  }
  Span state;
  if (!fields.next(state) || state.empty()) return false;
  servo.state = servoStateFromName(state);  // a state this library doesn't know reads as unknown
  return fields.next(servo.label) && isValidLabel(servo.label);
}

bool readCommand(FieldReader& fields, CommandRecord& command) {
  if (!(readNumber(fields, 0, kMaxIndex, command.index) &&
        readOptional(fields, 65535, command.hasDuration, command.durationMs) &&
        readText(fields, 1, kMaxCommandLength, command.command))) {
    return false;
  }
  if (fields.next(command.group) && !isValidGroup(command.group)) return false;
  if (fields.next(command.flags) && !isValidFlags(command.flags)) return false;
  return true;
}

bool readOptionalSigned(FieldReader& fields, bool& present, int32_t& out) {
  Span text;
  present = false;
  if (!fields.next(text) || text.empty()) return true;
  if (parseSignedDecimal(text, static_cast<int32_t>(-2147483647L - 1L), 2147483647L, out) !=
      NumberStatus::kOk) {
    return false;
  }
  present = true;
  return true;
}

bool readCommandArg(FieldReader& fields, CommandArgRecord& arg) {
  Span type;
  if (!(readNumber(fields, 0, kMaxIndex, arg.commandIndex) &&
        readNumber(fields, 0, kMaxIndex, arg.argIndex) && fields.next(arg.name) &&
        isValidKey(arg.name) && fields.next(type) && !type.empty())) {
    return false;
  }
  arg.type = argTypeFromName(type);  // unknown reads as ArgType::kUnknown
  return fields.next(arg.flags) && isValidFlags(arg.flags) &&
         readOptionalSigned(fields, arg.hasMin, arg.min) &&
         readOptionalSigned(fields, arg.hasMax, arg.max) &&
         readText(fields, 0, kMaxArgDefaultLength, arg.defaultValue) &&
         readText(fields, 0, kMaxArgDetailLength, arg.detail);
}

bool readOptionalRgb(FieldReader& fields, bool& present, uint32_t& out) {
  Span text;
  present = false;
  if (!fields.next(text) || text.empty()) return true;
  if (!parseRgb(text, out)) return false;
  present = true;
  return true;
}

bool readLight(FieldReader& fields, LightRecord& light) {
  Span state;
  if (!(readNumber(fields, 0, kMaxIndex, light.index) && fields.next(light.group) &&
        isValidGroup(light.group) && fields.next(light.flags) && isValidFlags(light.flags) &&
        fields.next(state) && !state.empty())) {
    return false;
  }
  light.state = lightStateFromName(state);
  return readOptional(fields, 100, light.hasBrightness, light.brightness) &&
         readOptionalRgb(fields, light.hasColor, light.color) &&
         readOptional(fields, kMaxIndex, light.hasMode, light.mode) &&
         readNumber(fields, 0, kMaxIndex, light.modeCount) && fields.next(light.label) &&
         isValidLabel(light.label);
}

bool readLightMode(FieldReader& fields, LightModeRecord& mode) {
  return readNumber(fields, 0, kMaxIndex, mode.zoneIndex) &&
         readNumber(fields, 0, kMaxIndex, mode.modeIndex) && fields.next(mode.label) &&
         !mode.label.empty() && isValidLabel(mode.label);
}

bool readSigned(FieldReader& fields, int32_t& out) {
  Span text;
  return fields.next(text) &&
         parseSignedDecimal(text, static_cast<int32_t>(-2147483647L - 1L), 2147483647L, out) ==
             NumberStatus::kOk;
}

bool readAxis(FieldReader& fields, AxisRecord& axis) {
  Span unit;
  Span state;
  if (!(readNumber(fields, 0, kMaxIndex, axis.index) && fields.next(axis.group) &&
        isValidGroup(axis.group) && fields.next(axis.flags) && isValidFlags(axis.flags) &&
        fields.next(unit) && !unit.empty() && readSigned(fields, axis.min) &&
        readSigned(fields, axis.max) && axis.min <= axis.max &&
        readOptionalSigned(fields, axis.hasPos, axis.pos) && fields.next(state) &&
        !state.empty() && fields.next(axis.label) && isValidLabel(axis.label))) {
    return false;
  }
  axis.unit = axisUnitFromName(unit);
  axis.state = axisStateFromName(state);
  return true;
}

bool readTelem(FieldReader& fields, TelemRecord& telem) {
  Span type;
  if (!(readNumber(fields, 0, kMaxIndex, telem.index) && fields.next(telem.group) &&
        isValidGroup(telem.group) && fields.next(telem.key) && isValidKey(telem.key) &&
        fields.next(type) && !type.empty() && readText(fields, 0, kMaxTelemUnitLength, telem.unit) &&
        fields.next(telem.flags) && isValidFlags(telem.flags) &&
        readText(fields, 0, kMaxTelemValueLength, telem.value) && fields.next(telem.label) &&
        isValidLabel(telem.label))) {
    return false;
  }
  telem.type = telemTypeFromName(type);
  return true;
}

bool readTelemVal(FieldReader& fields, TelemValRecord& val) {
  return readNumber(fields, 0, kMaxIndex, val.index) && fields.next(val.flags) &&
         isValidFlags(val.flags) && readText(fields, 0, kMaxTelemValueLength, val.value);
}

bool readParam(FieldReader& fields, ParamRecord& param) {
  Span type;
  if (!(readNumber(fields, 0, kMaxIndex, param.index) && fields.next(param.group) &&
        isValidGroup(param.group) && fields.next(param.key) && isValidKey(param.key) &&
        fields.next(type) && !type.empty() && fields.next(param.flags) &&
        isValidFlags(param.flags) && readOptionalSigned(fields, param.hasMin, param.min) &&
        readOptionalSigned(fields, param.hasMax, param.max))) {
    return false;
  }
  if (param.hasMin && param.hasMax && param.min > param.max) return false;
  param.type = paramTypeFromName(type);
  return readNumber(fields, 0, kMaxIndex, param.optCount) &&
         readText(fields, 0, kMaxParamValueLength, param.value) && fields.next(param.label) &&
         isValidLabel(param.label);
}

bool readParamOpt(FieldReader& fields, ParamOptionRecord& opt) {
  return readNumber(fields, 0, kMaxIndex, opt.paramIndex) &&
         readNumber(fields, 0, kMaxIndex, opt.optionIndex) &&
         readText(fields, 1, kMaxParamValueLength, opt.value);
}

bool readWifiApStat(FieldReader& fields, WifiApStatus& wifiAp) {
  Span state;
  if (!(fields.next(state) && !state.empty() &&
        readText(fields, 0, kMaxWifiApSsidLength, wifiAp.ssid) &&
        readText(fields, 0, kMaxWifiApIpLength, wifiAp.ip))) {
    return false;
  }
  wifiAp.state = wifiApStateFromName(state);
  return true;
}

bool readBody(FieldReader& fields, Reply& reply) {
  bool caps = reply.capability == Capability::kCaps;
  switch (reply.kind) {
    case ReplyKind::kHere:
      return caps && readHere(fields, reply);
    case ReplyKind::kHeader:
      return caps && readHeader(fields, reply);
    case ReplyKind::kCapability:
      return caps && readCapability(fields, reply);
    case ReplyKind::kDescription:
      return readDescription(fields, reply);
    case ReplyKind::kRecord:
      if (reply.capability == Capability::kServo) return readServo(fields, reply.servo);
      if (reply.capability == Capability::kCmd) return readCommand(fields, reply.command);
      if (reply.capability == Capability::kLight) return readLight(fields, reply.light);
      if (reply.capability == Capability::kAxis) return readAxis(fields, reply.axis);
      if (reply.capability == Capability::kTelem) return readTelem(fields, reply.telem);
      if (reply.capability == Capability::kParam) return readParam(fields, reply.param);
      return false;
    case ReplyKind::kOk:
      return fields.next(reply.verb) && readEchoedIndex(fields, reply);
    case ReplyKind::kError:
      if (!(fields.next(reply.verb) && readEchoedIndex(fields, reply) &&
            fields.next(reply.reasonName) && !reply.reasonName.empty())) {
        return false;
      }
      reply.reason = errorReasonFromName(reply.reasonName);
      return true;
    case ReplyKind::kEnd:
      return true;
    case ReplyKind::kPrefix:
      if (!(caps && fields.next(reply.text) && isValidPrefix(reply.text))) return false;
      if (fields.next(reply.flags) && !isValidFlags(reply.flags)) return false;
      return true;
    case ReplyKind::kArg:
      return reply.capability == Capability::kCmd && readCommandArg(fields, reply.arg);
    case ReplyKind::kMode:
      return reply.capability == Capability::kLight && readLightMode(fields, reply.lightMode);
    case ReplyKind::kVal:
      return reply.capability == Capability::kTelem && readTelemVal(fields, reply.telemVal);
    case ReplyKind::kOpt:
      return reply.capability == Capability::kParam && readParamOpt(fields, reply.paramOpt);
    case ReplyKind::kStat:
      return reply.capability == Capability::kWifiAp && readWifiApStat(fields, reply.wifiAp);
  }
  return false;
}

// Formatting.

void writeDate(LineWriter& line, Span date) {
  if (!date.empty() && !isValidDate(date)) line.fail();
  line.field(date);
}

void writeText(LineWriter& line, Span text, uint8_t min, uint8_t max) {
  if (!isValidText(text, min, max)) line.fail();
  line.field(text);
}

void writeEchoedIndex(LineWriter& line, const Reply& reply) {
  if (reply.hasIndex && reply.index <= kMaxIndex) {
    line.number(reply.index);
  } else {
    line.field("-");
  }
}

void writeServo(LineWriter& line, const ServoRecord& servo) {
  if (servo.index > kMaxIndex || !isValidChannel(servo.channel) || !isValidGroup(servo.group) ||
      !isValidFlags(servo.flags) || !isValidLabel(servo.label) ||
      servo.state == ServoState::kUnknown) {
    line.fail();
  }
  line.number(servo.index);
  line.field(servo.channel);
  line.field(servo.group);
  line.hex(servo.legacyMask);
  line.field(servo.flags);
  line.number(servo.closedUs);
  line.number(servo.openUs);
  line.number(servo.speedMs);
  line.optionalNumber(servo.hasAccel, servo.accel);
  line.field(servoStateName(servo.state));
  line.field(servo.label);
}

void writeBody(LineWriter& line, const Reply& reply) {
  const BoardInfo& info = reply.info;
  bool caps = reply.capability == Capability::kCaps;
  switch (reply.kind) {
    case ReplyKind::kHere:
      if (!caps || !isValidNonce(reply.nonce) || info.protocol == 0) line.fail();
      line.field(reply.nonce);
      line.number(info.protocol);
      writeText(line, info.name, 1, kMaxNameLength);
      writeText(line, info.firmware, 1, kMaxFirmwareLength);
      writeDate(line, info.firmwareDate);
      line.optionalNumber(info.hasConfigRev, info.configRev);
      return;
    case ReplyKind::kHeader:
      if (!caps || info.protocol == 0) line.fail();
      line.number(info.protocol);
      writeText(line, info.boardType, 1, kMaxBoardTypeLength);
      writeText(line, info.firmware, 1, kMaxFirmwareLength);
      writeDate(line, info.firmwareDate);
      line.optionalNumber(info.hasConfigRev, info.configRev);
      line.number(info.dirty ? 1 : 0);
      writeText(line, info.name, 1, kMaxNameLength);
      return;
    case ReplyKind::kCapability:
      if (!caps || !isValidCapabilityName(reply.entry.name) || reply.entry.version == 0 ||
          (reply.entry.hasCount && reply.entry.count > kMaxIndex)) {
        line.fail();
      }
      line.field(reply.entry.name);
      line.number(reply.entry.version);
      if (reply.entry.hasCount) line.number(reply.entry.count);
      return;
    case ReplyKind::kDescription:
      if (reply.text.size > kMaxDescriptionLength) line.fail();
      if (!caps) {
        if (!reply.hasIndex || reply.index > kMaxIndex) line.fail();
        line.number(reply.index);
      }
      line.freeText(reply.text);
      return;
    case ReplyKind::kRecord:
      if (reply.capability == Capability::kServo) {
        writeServo(line, reply.servo);
      } else if (reply.capability == Capability::kCmd) {
        const CommandRecord& command = reply.command;
        if (command.index > kMaxIndex || !isValidGroup(command.group) ||
            !isValidFlags(command.flags)) {
          line.fail();
        }
        line.number(command.index);
        line.optionalNumber(command.hasDuration, command.durationMs);
        writeText(line, command.command, 1, kMaxCommandLength);
        if (!command.flags.empty()) {
          line.field(command.group);
          line.field(command.flags);
        } else if (!command.group.empty()) {
          line.field(command.group);
        }
      } else if (reply.capability == Capability::kLight) {
        const LightRecord& light = reply.light;
        if (light.index > kMaxIndex || !isValidGroup(light.group) || !isValidFlags(light.flags) ||
            light.state == LightState::kUnknown ||
            (light.hasBrightness && light.brightness > 100) ||
            (light.hasMode && light.mode > kMaxIndex) || light.modeCount > kMaxIndex ||
            !isValidLabel(light.label)) {
          line.fail();
        }
        line.number(light.index);
        line.field(light.group);
        line.field(light.flags);
        line.field(lightStateName(light.state));
        line.optionalNumber(light.hasBrightness, light.brightness);
        line.optionalRgb(light.hasColor, light.color);
        line.optionalNumber(light.hasMode, light.mode);
        line.number(light.modeCount);
        line.field(light.label);
      } else if (reply.capability == Capability::kAxis) {
        const AxisRecord& axis = reply.axis;
        if (axis.index > kMaxIndex || !isValidGroup(axis.group) || !isValidFlags(axis.flags) ||
            axis.unit == AxisUnit::kUnknown || axis.min > axis.max ||
            axis.state == AxisState::kUnknown || !isValidLabel(axis.label)) {
          line.fail();
        }
        line.number(axis.index);
        line.field(axis.group);
        line.field(axis.flags);
        line.field(axisUnitName(axis.unit));
        line.signedNumber(axis.min);
        line.signedNumber(axis.max);
        line.optionalSignedNumber(axis.hasPos, axis.pos);
        line.field(axisStateName(axis.state));
        line.field(axis.label);
      } else if (reply.capability == Capability::kTelem) {
        const TelemRecord& telem = reply.telem;
        if (telem.index > kMaxIndex || !isValidGroup(telem.group) || !isValidKey(telem.key) ||
            telem.type == TelemType::kUnknown || !isValidFlags(telem.flags) ||
            !isValidLabel(telem.label)) {
          line.fail();
        }
        line.number(telem.index);
        line.field(telem.group);
        line.field(telem.key);
        line.field(telemTypeName(telem.type));
        writeText(line, telem.unit, 0, kMaxTelemUnitLength);
        line.field(telem.flags);
        writeText(line, telem.value, 0, kMaxTelemValueLength);
        line.field(telem.label);
      } else if (reply.capability == Capability::kParam) {
        const ParamRecord& param = reply.param;
        if (param.index > kMaxIndex || !isValidGroup(param.group) || !isValidKey(param.key) ||
            param.type == ParamType::kUnknown || !isValidFlags(param.flags) ||
            (param.hasMin && param.hasMax && param.min > param.max) ||
            param.optCount > kMaxIndex || !isValidLabel(param.label)) {
          line.fail();
        }
        line.number(param.index);
        line.field(param.group);
        line.field(param.key);
        line.field(paramTypeName(param.type));
        line.field(param.flags);
        line.optionalSignedNumber(param.hasMin, param.min);
        line.optionalSignedNumber(param.hasMax, param.max);
        line.number(param.optCount);
        writeText(line, param.value, 0, kMaxParamValueLength);
        line.field(param.label);
      } else {
        line.fail();
      }
      return;
    case ReplyKind::kArg: {
      const CommandArgRecord& arg = reply.arg;
      if (reply.capability != Capability::kCmd || arg.commandIndex > kMaxIndex ||
          arg.argIndex > kMaxIndex || !isValidKey(arg.name) || arg.type == ArgType::kUnknown ||
          !isValidFlags(arg.flags)) {
        line.fail();
      }
      line.number(arg.commandIndex);
      line.number(arg.argIndex);
      line.field(arg.name);
      line.field(argTypeName(arg.type));
      line.field(arg.flags);
      line.optionalSignedNumber(arg.hasMin, arg.min);
      line.optionalSignedNumber(arg.hasMax, arg.max);
      writeText(line, arg.defaultValue, 0, kMaxArgDefaultLength);
      writeText(line, arg.detail, 0, kMaxArgDetailLength);
      return;
    }
    case ReplyKind::kOk:
    case ReplyKind::kError:
      line.field(reply.verb);
      writeEchoedIndex(line, reply);
      if (reply.kind == ReplyKind::kError) {
        Span reason = reply.reason == ErrorReason::kOther ? reply.reasonName
                                                          : Span::of(errorReasonName(reply.reason));
        if (reason.empty()) line.fail();
        line.field(reason);
      }
      return;
    case ReplyKind::kEnd:
      return;
    case ReplyKind::kPrefix:
      if (!caps || !isValidPrefix(reply.text) || !isValidFlags(reply.flags)) line.fail();
      line.field(reply.text);
      if (!reply.flags.empty()) line.field(reply.flags);
      return;
    case ReplyKind::kMode: {
      const LightModeRecord& mode = reply.lightMode;
      if (reply.capability != Capability::kLight || mode.zoneIndex > kMaxIndex ||
          mode.modeIndex > kMaxIndex || mode.label.empty() || !isValidLabel(mode.label)) {
        line.fail();
      }
      line.number(mode.zoneIndex);
      line.number(mode.modeIndex);
      line.field(mode.label);
      return;
    }
    case ReplyKind::kVal: {
      const TelemValRecord& val = reply.telemVal;
      if (reply.capability != Capability::kTelem || val.index > kMaxIndex ||
          !isValidFlags(val.flags)) {
        line.fail();
      }
      line.number(val.index);
      line.field(val.flags);
      writeText(line, val.value, 0, kMaxTelemValueLength);
      return;
    }
    case ReplyKind::kOpt: {
      const ParamOptionRecord& opt = reply.paramOpt;
      if (reply.capability != Capability::kParam || opt.paramIndex > kMaxIndex ||
          opt.optionIndex > kMaxIndex) {
        line.fail();
      }
      line.number(opt.paramIndex);
      line.number(opt.optionIndex);
      writeText(line, opt.value, 1, kMaxParamValueLength);
      return;
    }
    case ReplyKind::kStat: {
      const WifiApStatus& wifiAp = reply.wifiAp;
      if (reply.capability != Capability::kWifiAp || wifiAp.state == WifiApState::kUnknown) {
        line.fail();
      }
      line.field(wifiApStateName(wifiAp.state));
      writeText(line, wifiAp.ssid, 0, kMaxWifiApSsidLength);
      writeText(line, wifiAp.ip, 0, kMaxWifiApIpLength);
      return;
    }
  }
  line.fail();
}

}  // namespace

bool parseReply(const char* line, size_t size, Reply& reply) {
  reply = Reply();
  if (size > kMaxReplyLength || !isPrintable(line, size)) return false;
  size_t bodySize = 0;
  if (checkChecksum(line, size, bodySize) != ChecksumStatus::kValid) return false;
  if (bodySize < kPrefixLength || memcmp(line, kPrefix, kPrefixLength) != 0) return false;

  FieldReader fields(line + kPrefixLength, bodySize - kPrefixLength);
  Span kind;
  if (!(fields.next(reply.board) && isValidBoardId(reply.board) &&
        fields.next(reply.capabilityName) && fields.next(kind))) {
    return false;
  }
  reply.capability = capabilityFromName(reply.capabilityName);
  if (reply.capability == Capability::kOther) return false;
  if (!replyKindFromName(kind, reply.kind)) return false;
  if (!readBody(fields, reply)) return false;
  reply.extraFields = fields.skipRemaining();
  return true;
}

size_t formatReply(const Reply& reply, char* buffer, size_t bufferSize) {
  LineWriter line(buffer, bufferSize, kMaxReplyLength, false);
  if (!isValidBoardId(reply.board)) line.fail();
  line.field(reply.board);
  Span capability = reply.capabilityName.empty() ? Span::of(capabilityName(reply.capability))
                                                 : reply.capabilityName;
  if (capability.empty()) line.fail();
  line.field(capability);
  line.field(replyKindName(reply.kind));
  writeBody(line, reply);
  return line.finish();
}

}  // namespace capabilities
