#include "capabilities/board.h"

#include <string.h>

namespace capabilities {

namespace {

const uint8_t kCapabilityVersion = 1;

// The flag capabilities, in the order discovery lists them.
struct FlagCapability {
  uint8_t flag;
  const char* name;
};
const FlagCapability kFlagCapabilities[] = {
    {kOtaFlag, "OTA"}, {kCanFirmwareFlag, "CANFW"}, {kWifiApFlag, "WIFIAP"}};

Answer nothing() { return Answer{0, false, false}; }

uint16_t lowEnd(const ServoRecord& servo) {
  return servo.closedUs < servo.openUs ? servo.closedUs : servo.openUs;
}

uint16_t highEnd(const ServoRecord& servo) {
  return servo.closedUs < servo.openUs ? servo.openUs : servo.closedUs;
}

bool isWrite(Verb verb) {
  return verb == Verb::kSet || verb == Verb::kSave || verb == Verb::kReset ||
         verb == Verb::kMove || verb == Verb::kMoves || verb == Verb::kHome ||
         verb == Verb::kRelax || verb == Verb::kStop || verb == Verb::kReboot ||
         verb == Verb::kPower || verb == Verb::kBright || verb == Verb::kColor ||
         verb == Verb::kMode || verb == Verb::kRel || verb == Verb::kVel ||
         verb == Verb::kOn || verb == Verb::kOff;
}

Span tokenAt(const char* text, uint8_t index) {
  if (!text) return Span();
  for (;;) {
    while (*text == ' ') ++text;
    if (*text == '\0') return Span();
    const char* end = text;
    while (*end != '\0' && *end != ' ') ++end;
    if (index-- == 0) return Span::of(text, static_cast<size_t>(end - text));
    text = end;
  }
}

}  // namespace

Result ServoHandler::moveServos(uint32_t mask, const ServoMove& move) {
  for (uint8_t i = 0; i < 32; ++i) {
    if ((mask & (static_cast<uint32_t>(1) << i)) == 0) continue;
    ServoMove single = move;
    if (move.percent) {
      ServoRecord servo = ServoRecord();
      servoRecord(i, servo);
      single.us = percentToUs(servo, move.percentValue);
    }
    Result r = moveServo(i, single);
    if (!r.ok) return r;
  }
  return Result::success();
}

uint16_t percentToUs(const ServoRecord& servo, uint8_t percent) {
  int32_t closed = servo.closedUs;
  int32_t span = static_cast<int32_t>(servo.openUs) - closed;
  // Rounds to the nearest µs, either way round.
  int32_t offset = span * percent;
  offset = (offset + (offset >= 0 ? 50 : -50)) / 100;
  return static_cast<uint16_t>(closed + offset);
}

uint16_t moveDurationMs(const ServoRecord& servo, uint16_t fromUs, uint16_t toUs, uint16_t speedMs) {
  uint32_t travel = highEnd(servo) - lowEnd(servo);
  if (travel == 0) return 0;
  uint32_t delta = fromUs > toUs ? fromUs - toUs : toUs - fromUs;
  uint32_t ms = (delta * speedMs + travel / 2) / travel;
  return static_cast<uint16_t>(ms > 65535 ? 65535 : ms);
}

Board::Board(const BoardDescription& description, ServoHandler* servos, CommandHandler* commands,
             uint16_t configRev)
    : description_(description),
      servos_(servos),
      commands_(commands),
      system_(nullptr),
      lights_(nullptr),
      axes_(nullptr),
      telem_(nullptr),
      params_(nullptr),
      wifiAp_(nullptr),
      commandPrefixFlags_(nullptr),
      configRev_(configRev),
      dirty_(false) {
  lastNonce_[0] = '\0';
}

void Board::settingsChanged() {
  ++configRev_;  // wraps from 65535 to 0
  dirty_ = true;
}

uint8_t Board::capabilityMask() const {
  return static_cast<uint8_t>((servos_ ? kServoCapability : 0) |
                              (commands_ ? kCmdCapability : 0) |
                              (system_ ? kSysCapability : 0) |
                              (lights_ ? kLightCapability : 0) |
                              (axes_ ? kAxisCapability : 0) |
                              (telem_ ? kTelemCapability : 0) |
                              (params_ ? kParamCapability : 0) |
                              (wifiAp_ ? kWifiApCapability : 0));
}

BoardInfo Board::info() const {
  BoardInfo info = BoardInfo();
  info.protocol = kProtocolVersion;
  info.boardType = Span::of(description_.boardType);
  info.firmware = Span::of(description_.firmware);
  info.firmwareDate = Span::of(description_.firmwareDate);
  info.hasConfigRev = true;
  info.configRev = configRev_;
  info.dirty = dirty_;
  info.name = Span::of(description_.name);
  return info;
}

Reply Board::baseReply(const Request& request, ReplyKind kind) const {
  Reply reply = Reply();
  reply.board = Span::of(description_.id);
  reply.capabilityName = request.capabilityName;
  reply.capability = request.capability;
  reply.kind = kind;
  return reply;
}

Answer Board::write(const Reply& reply, bool more, char* out, size_t outSize) const {
  // A line that can't be written (a handler gave a field over its limit) is
  // sent as nothing.
  return Answer{formatReply(reply, out, outSize), more, false};
}

Answer Board::error(const Request& request, ErrorReason reason, char* out, size_t outSize) const {
  Reply reply = baseReply(request, ReplyKind::kError);
  reply.verb = request.verbName;
  reply.hasIndex = request.hasIndex;
  reply.index = request.index;
  reply.reason = reason;
  return write(reply, false, out, outSize);
}

RequestStatus Board::parse(const char* line, size_t size, Request& request) const {
  return parseRequest(line, size, description_.id, capabilityMask(), request);
}

Answer Board::answer(const char* line, size_t size, uint8_t lineIndex, char* out, size_t outSize) {
  Request request;
  RequestStatus status = parse(line, size, request);
  if (status == RequestStatus::kIgnore) return nothing();
  if (status == RequestStatus::kError) {
    return lineIndex == 0 ? error(request, request.reason, out, outSize) : nothing();
  }

  switch (request.verb) {
    case Verb::kWho:
      return rollCall(request, lineIndex, out, outSize);
    case Verb::kCapsQuery:
      return discovery(request, lineIndex, out, outSize);
    case Verb::kList:
      if (request.capability == Capability::kServo) return listServos(request, lineIndex, out, outSize);
      if (request.capability == Capability::kLight) return listLights(request, lineIndex, out, outSize);
      if (request.capability == Capability::kAxis) return listAxes(request, lineIndex, out, outSize);
      if (request.capability == Capability::kTelem) return listTelem(request, lineIndex, out, outSize);
      if (request.capability == Capability::kParam) return listParams(request, lineIndex, out, outSize);
      return listCommands(request, lineIndex, out, outSize);
    case Verb::kModes:
      return listLightModes(request, lineIndex, out, outSize);
    case Verb::kPoll:
      return pollTelem(request, lineIndex, out, outSize);
    case Verb::kOpts:
      return listParamOpts(request, lineIndex, out, outSize);
    case Verb::kStatus:
      return wifiApStatus(request, lineIndex, out, outSize);
    default:
      break;
  }
  // A write has a one-line reply, and is carried out only at line 0, so a
  // later page never runs it again.
  if (!isWrite(request.verb) || lineIndex != 0) return nothing();
  if (request.capability == Capability::kSys) return systemWrite(request, out, outSize);
  if (request.capability == Capability::kLight) return lightWrite(request, out, outSize);
  if (request.capability == Capability::kAxis) return axisWrite(request, out, outSize);
  if (request.capability == Capability::kParam) return paramWrite(request, out, outSize);
  if (request.capability == Capability::kWifiAp) return wifiApWrite(request, out, outSize);
  return servoWrite(request, out, outSize);
}

uint8_t Board::answerLine(const char* line, size_t size, uint8_t lineIndex, char* out,
                          uint8_t capacity, bool& more) {
  char buffer[kReplyBufferSize];
  Answer reply = answer(line, size, lineIndex, buffer, sizeof(buffer));
  if (reply.length == 0 || reply.length > capacity) {
    more = false;
    return 0;
  }
  memcpy(out, buffer, reply.length);
  more = reply.more;
  return static_cast<uint8_t>(reply.length);
}

Answer Board::rollCall(const Request& request, uint8_t lineIndex, char* out, size_t outSize) {
  if (lineIndex != 0) return nothing();
  // Each nonce is answered once, on the path it arrived on first.
  if (request.nonce.equals(lastNonce_)) return nothing();
  memcpy(lastNonce_, request.nonce.data, request.nonce.size);
  lastNonce_[request.nonce.size] = '\0';

  Reply reply = baseReply(request, ReplyKind::kHere);
  reply.nonce = request.nonce;
  reply.info = info();
  Answer answer = write(reply, false, out, outSize);
  answer.rollCall = true;
  return answer;
}

// HDR, DESC if there is a description, a CAP line per capability, END.
Answer Board::discovery(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const {
  bool hasDescription = description_.description && description_.description[0] != '\0';
  uint8_t line = 0;
  if (lineIndex == line++) {
    Reply reply = baseReply(request, ReplyKind::kHeader);
    reply.info = info();
    return write(reply, true, out, outSize);
  }
  if (hasDescription && lineIndex == line++) {
    Reply reply = baseReply(request, ReplyKind::kDescription);
    reply.text = Span::of(description_.description);
    return write(reply, true, out, outSize);
  }

  Reply cap = baseReply(request, ReplyKind::kCapability);
  cap.entry.version = kCapabilityVersion;
  if (servos_ && lineIndex == line++) {
    cap.entry.name = Span::of(capabilityName(Capability::kServo));
    cap.entry.hasCount = true;
    cap.entry.count = servos_->servoCount();
    return write(cap, true, out, outSize);
  }
  if (commands_ && lineIndex == line++) {
    cap.entry.name = Span::of(capabilityName(Capability::kCmd));
    cap.entry.hasCount = true;
    cap.entry.count = commands_->commandCount();
    return write(cap, true, out, outSize);
  }
  if (system_ && lineIndex == line++) {
    cap.entry.name = Span::of(capabilityName(Capability::kSys));
    cap.entry.hasCount = false;
    cap.entry.count = 0;
    return write(cap, true, out, outSize);
  }
  if (lights_ && lineIndex == line++) {
    cap.entry.name = Span::of(capabilityName(Capability::kLight));
    cap.entry.hasCount = true;
    cap.entry.count = lights_->lightCount();
    return write(cap, true, out, outSize);
  }
  if (axes_ && lineIndex == line++) {
    cap.entry.name = Span::of(capabilityName(Capability::kAxis));
    cap.entry.hasCount = true;
    cap.entry.count = axes_->axisCount();
    return write(cap, true, out, outSize);
  }
  if (telem_ && lineIndex == line++) {
    cap.entry.name = Span::of(capabilityName(Capability::kTelem));
    cap.entry.hasCount = true;
    cap.entry.count = telem_->telemCount();
    return write(cap, true, out, outSize);
  }
  if (params_ && lineIndex == line++) {
    cap.entry.name = Span::of(capabilityName(Capability::kParam));
    cap.entry.hasCount = true;
    cap.entry.count = params_->paramCount();
    return write(cap, true, out, outSize);
  }
  if (wifiAp_ && lineIndex == line++) {
    cap.entry.name = Span::of(capabilityName(Capability::kWifiAp));
    cap.entry.version = 2;
    cap.entry.hasCount = false;
    cap.entry.count = 0;
    return write(cap, true, out, outSize);
  }
  for (const FlagCapability& flag : kFlagCapabilities) {
    if (flag.flag == kWifiApFlag && wifiAp_) continue;  // superseded by WIFIAP v2
    if ((description_.flags & flag.flag) && lineIndex == line++) {
      cap.entry.name = Span::of(flag.name);
      return write(cap, true, out, outSize);
    }
  }
  for (uint8_t i = 0; i < kMaxPrefixes; ++i) {
    Span prefix = commandPrefix(i);
    if (prefix.empty()) break;
    if (lineIndex == line++) {
      Reply reply = baseReply(request, ReplyKind::kPrefix);
      reply.text = prefix;
      reply.flags = commandPrefixFlag(i);
      return write(reply, true, out, outSize);
    }
  }
  if (lineIndex == line) return write(baseReply(request, ReplyKind::kEnd), false, out, outSize);
  return nothing();
}

Span Board::commandPrefix(uint8_t index) const { return tokenAt(description_.commandPrefixes, index); }

Span Board::commandPrefixFlag(uint8_t index) const {
  Span flags = tokenAt(commandPrefixFlags_, index);
  return flags.equals("-") ? Span() : flags;
}

// A REC line per servo (or for servo n), then END.
Answer Board::listServos(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const {
  uint8_t count = servos_->servoCount();
  uint8_t first = 0;
  uint8_t records = count;
  if (request.hasIndex) {
    if (request.index >= count) {
      return lineIndex == 0 ? error(request, ErrorReason::kIndex, out, outSize) : nothing();
    }
    first = request.index;
    records = 1;
  }
  if (lineIndex < records) {
    Reply reply = baseReply(request, ReplyKind::kRecord);
    reply.servo = ServoRecord();
    servos_->servoRecord(static_cast<uint8_t>(first + lineIndex), reply.servo);
    reply.servo.index = static_cast<uint8_t>(first + lineIndex);
    return write(reply, true, out, outSize);
  }
  if (lineIndex == records) return write(baseReply(request, ReplyKind::kEnd), false, out, outSize);
  return nothing();
}

// For each command (or command n), a REC line and, if it has a description,
// a DESC line. Then END.
Answer Board::listCommands(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const {
  uint8_t count = commands_->commandCount();
  uint8_t first = 0;
  uint8_t last = count;  // one past
  if (request.hasIndex) {
    if (request.index >= count) {
      return lineIndex == 0 ? error(request, ErrorReason::kIndex, out, outSize) : nothing();
    }
    first = request.index;
    last = static_cast<uint8_t>(first + 1);
  }
  // Walks the commands to find which one line `lineIndex` belongs to, since a
  // command takes REC + 0..args ARG + optional DESC lines.
  uint16_t line = 0;
  for (uint8_t index = first; index < last; ++index) {
    Reply reply = baseReply(request, ReplyKind::kRecord);
    Span description = Span();
    commands_->commandRecord(index, reply.command, description);
    reply.command.index = index;
    if (lineIndex == line++) return write(reply, true, out, outSize);
    uint8_t argCount = commands_->commandArgCount(index);
    if (lineIndex >= line && lineIndex < static_cast<uint16_t>(line + argCount)) {
      Reply argReply = baseReply(request, ReplyKind::kArg);
      argReply.arg = CommandArgRecord();
      commands_->commandArg(index, static_cast<uint8_t>(lineIndex - line), argReply.arg);
      argReply.arg.commandIndex = index;
      argReply.arg.argIndex = static_cast<uint8_t>(lineIndex - line);
      return write(argReply, true, out, outSize);
    }
    line = static_cast<uint16_t>(line + argCount);
    if (!description.empty() && lineIndex == line++) {
      Reply desc = baseReply(request, ReplyKind::kDescription);
      desc.hasIndex = true;
      desc.index = index;
      desc.text = description;
      return write(desc, true, out, outSize);
    }
  }
  if (lineIndex == line) return write(baseReply(request, ReplyKind::kEnd), false, out, outSize);
  return nothing();
}

Answer Board::systemWrite(const Request& request, char* out, size_t outSize) {
  Result result = Result::failure(ErrorReason::kUnknown);
  switch (request.verb) {
    case Verb::kStop:
      result = system_->stopBoard();
      if (request.board.equals("*")) return nothing();  // silent broadcast
      break;
    case Verb::kSave:
      result = system_->saveBoard();
      if (result.ok) settingsSaved();
      break;
    case Verb::kReset:
      result = system_->resetBoard();
      if (result.ok) settingsChanged();
      break;
    case Verb::kReboot:
      result = system_->rebootBoard();
      break;
    default:
      break;
  }
  if (!result.ok) return error(request, result.reason, out, outSize);

  Reply reply = baseReply(request, ReplyKind::kOk);
  reply.verb = request.verbName;
  return write(reply, false, out, outSize);
}

Answer Board::listLights(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const {
  uint8_t count = lights_->lightCount();
  uint8_t first = 0;
  uint8_t records = count;
  if (request.hasIndex) {
    if (request.index >= count) {
      return lineIndex == 0 ? error(request, ErrorReason::kIndex, out, outSize) : nothing();
    }
    first = request.index;
    records = 1;
  }
  if (lineIndex < records) {
    Reply reply = baseReply(request, ReplyKind::kRecord);
    reply.light = LightRecord();
    lights_->lightRecord(static_cast<uint8_t>(first + lineIndex), reply.light);
    reply.light.index = static_cast<uint8_t>(first + lineIndex);
    return write(reply, true, out, outSize);
  }
  if (lineIndex == records) return write(baseReply(request, ReplyKind::kEnd), false, out, outSize);
  return nothing();
}

Answer Board::listLightModes(const Request& request, uint8_t lineIndex, char* out,
                             size_t outSize) const {
  if (request.index >= lights_->lightCount()) {
    return lineIndex == 0 ? error(request, ErrorReason::kIndex, out, outSize) : nothing();
  }
  LightRecord rec = LightRecord();
  lights_->lightRecord(request.index, rec);
  if (lineIndex < rec.modeCount) {
    Reply reply = baseReply(request, ReplyKind::kMode);
    reply.lightMode.zoneIndex = request.index;
    reply.lightMode.modeIndex = lineIndex;
    reply.lightMode.label = lights_->lightModeName(request.index, lineIndex);
    return write(reply, true, out, outSize);
  }
  if (lineIndex == rec.modeCount) {
    return write(baseReply(request, ReplyKind::kEnd), false, out, outSize);
  }
  return nothing();
}

Answer Board::lightWrite(const Request& request, char* out, size_t outSize) {
  bool oneZone = request.hasIndex && request.index != kAllItems;
  if (oneZone && request.index >= lights_->lightCount()) {
    return error(request, ErrorReason::kIndex, out, outSize);
  }
  Result result = Result::failure(ErrorReason::kUnknown);
  switch (request.verb) {
    case Verb::kPower:
      result = lights_->setLightPower(request.index, request.value != 0);
      break;
    case Verb::kBright:
      result = lights_->setLightBrightness(request.index, static_cast<uint8_t>(request.value));
      break;
    case Verb::kColor:
      result = lights_->setLightColor(request.index, request.color);
      break;
    case Verb::kMode: {
      LightRecord rec = LightRecord();
      lights_->lightRecord(request.index, rec);
      if (request.randomMode && !rec.flags.contains('R')) {
        return error(request, ErrorReason::kUnknown, out, outSize);
      }
      if (!request.randomMode && request.value >= rec.modeCount) {
        return error(request, ErrorReason::kRange, out, outSize);
      }
      result = lights_->setLightMode(request.index, static_cast<uint8_t>(request.value),
                                     request.randomMode);
      break;
    }
    default:
      break;
  }
  if (!result.ok) return error(request, result.reason, out, outSize);
  Reply reply = baseReply(request, ReplyKind::kOk);
  reply.verb = request.verbName;
  reply.hasIndex = request.hasIndex;
  reply.index = request.index;
  return write(reply, false, out, outSize);
}

Answer Board::listAxes(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const {
  uint8_t count = axes_->axisCount();
  uint8_t first = 0;
  uint8_t records = count;
  if (request.hasIndex) {
    if (request.index >= count) {
      return lineIndex == 0 ? error(request, ErrorReason::kIndex, out, outSize) : nothing();
    }
    first = request.index;
    records = 1;
  }
  if (lineIndex < records) {
    Reply reply = baseReply(request, ReplyKind::kRecord);
    reply.axis = AxisRecord();
    axes_->axisRecord(static_cast<uint8_t>(first + lineIndex), reply.axis);
    reply.axis.index = static_cast<uint8_t>(first + lineIndex);
    return write(reply, true, out, outSize);
  }
  if (lineIndex == records) return write(baseReply(request, ReplyKind::kEnd), false, out, outSize);
  return nothing();
}

Answer Board::axisWrite(const Request& request, char* out, size_t outSize) {
  bool oneAxis = request.hasIndex && request.index != kAllItems;
  if (oneAxis && request.index >= axes_->axisCount()) {
    return error(request, ErrorReason::kIndex, out, outSize);
  }
  Result result = Result::failure(ErrorReason::kUnknown);
  if (request.verb == Verb::kStop) {
    result = axes_->stopAxis(request.index);
  } else if (!oneAxis) {
    // Only HOME takes `*` besides STOP.
    result = axes_->homeAxis(request.index);
  } else {
    AxisRecord axis = AxisRecord();
    axes_->axisRecord(request.index, axis);
    if (axis.flags.contains('M')) return error(request, ErrorReason::kManaged, out, outSize);
    switch (request.verb) {
      case Verb::kMove:
        if (request.target < axis.min || request.target > axis.max) {
          return error(request, ErrorReason::kRange, out, outSize);
        }
        result = axes_->moveAxis(request.index, request.target, request.hasSpeed, request.speed);
        break;
      case Verb::kRel:
        if (!axis.flags.contains('R')) return error(request, ErrorReason::kUnknown, out, outSize);
        result = axes_->moveAxisRel(request.index, request.target, request.hasSpeed, request.speed);
        break;
      case Verb::kVel:
        if (!axis.flags.contains('V')) return error(request, ErrorReason::kUnknown, out, outSize);
        result = axes_->setAxisVelocity(request.index, static_cast<int8_t>(request.target));
        break;
      case Verb::kHome:
        if (!axis.flags.contains('H')) return error(request, ErrorReason::kUnknown, out, outSize);
        result = axes_->homeAxis(request.index);
        break;
      default:
        break;
    }
  }
  if (!result.ok) return error(request, result.reason, out, outSize);
  Reply reply = baseReply(request, ReplyKind::kOk);
  reply.verb = request.verbName;
  reply.hasIndex = request.hasIndex;
  reply.index = request.index;
  return write(reply, false, out, outSize);
}

Answer Board::listTelem(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const {
  uint8_t count = telem_->telemCount();
  uint8_t first = 0;
  uint8_t records = count;
  if (request.hasIndex) {
    if (request.index >= count) {
      return lineIndex == 0 ? error(request, ErrorReason::kIndex, out, outSize) : nothing();
    }
    first = request.index;
    records = 1;
  }
  if (lineIndex < records) {
    Reply reply = baseReply(request, ReplyKind::kRecord);
    reply.telem = TelemRecord();
    telem_->telemRecord(static_cast<uint8_t>(first + lineIndex), reply.telem);
    reply.telem.index = static_cast<uint8_t>(first + lineIndex);
    return write(reply, true, out, outSize);
  }
  if (lineIndex == records) return write(baseReply(request, ReplyKind::kEnd), false, out, outSize);
  return nothing();
}

Answer Board::pollTelem(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const {
  uint8_t count = telem_->telemCount();
  uint8_t first = 0;
  uint8_t records = count;
  if (request.hasIndex) {
    if (request.index >= count) {
      return lineIndex == 0 ? error(request, ErrorReason::kIndex, out, outSize) : nothing();
    }
    first = request.index;
    records = 1;
  }
  if (lineIndex < records) {
    uint8_t idx = static_cast<uint8_t>(first + lineIndex);
    TelemRecord rec = TelemRecord();
    telem_->telemRecord(idx, rec);
    Reply reply = baseReply(request, ReplyKind::kVal);
    reply.telemVal.index = idx;
    reply.telemVal.flags = rec.flags;
    reply.telemVal.value = rec.value;
    return write(reply, true, out, outSize);
  }
  if (lineIndex == records) return write(baseReply(request, ReplyKind::kEnd), false, out, outSize);
  return nothing();
}

Answer Board::listParams(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const {
  uint8_t count = params_->paramCount();
  uint8_t first = 0;
  uint8_t records = count;
  if (request.hasIndex) {
    if (request.index >= count) {
      return lineIndex == 0 ? error(request, ErrorReason::kIndex, out, outSize) : nothing();
    }
    first = request.index;
    records = 1;
  }
  if (lineIndex < records) {
    Reply reply = baseReply(request, ReplyKind::kRecord);
    reply.param = ParamRecord();
    params_->paramRecord(static_cast<uint8_t>(first + lineIndex), reply.param);
    reply.param.index = static_cast<uint8_t>(first + lineIndex);
    return write(reply, true, out, outSize);
  }
  if (lineIndex == records) return write(baseReply(request, ReplyKind::kEnd), false, out, outSize);
  return nothing();
}

Answer Board::listParamOpts(const Request& request, uint8_t lineIndex, char* out,
                            size_t outSize) const {
  if (request.index >= params_->paramCount()) {
    return lineIndex == 0 ? error(request, ErrorReason::kIndex, out, outSize) : nothing();
  }
  ParamRecord rec = ParamRecord();
  params_->paramRecord(request.index, rec);
  if (lineIndex < rec.optCount) {
    Reply reply = baseReply(request, ReplyKind::kOpt);
    reply.paramOpt.paramIndex = request.index;
    reply.paramOpt.optionIndex = lineIndex;
    reply.paramOpt.value = params_->paramOption(request.index, lineIndex);
    return write(reply, true, out, outSize);
  }
  if (lineIndex == rec.optCount) {
    return write(baseReply(request, ReplyKind::kEnd), false, out, outSize);
  }
  return nothing();
}

Answer Board::paramWrite(const Request& request, char* out, size_t outSize) {
  static constexpr int32_t kInt32Min = static_cast<int32_t>(-2147483647L - 1L);
  static constexpr int32_t kInt32Max = static_cast<int32_t>(2147483647L);
  bool oneParam = request.hasIndex && request.index != kAllItems;
  if (oneParam && request.index >= params_->paramCount()) {
    return error(request, ErrorReason::kIndex, out, outSize);
  }
  Result result = Result::failure(ErrorReason::kUnknown);
  switch (request.verb) {
    case Verb::kSet: {
      ParamRecord rec = ParamRecord();
      params_->paramRecord(request.index, rec);
      if (rec.flags.contains('R')) return error(request, ErrorReason::kReadonly, out, outSize);
      switch (rec.type) {
        case ParamType::kInt: {
          int32_t parsed = 0;
          NumberStatus status = parseSignedDecimal(
              request.text, rec.hasMin ? rec.min : kInt32Min, rec.hasMax ? rec.max : kInt32Max,
              parsed);
          if (status != NumberStatus::kOk) {
            return error(request,
                         status == NumberStatus::kRange ? ErrorReason::kRange : ErrorReason::kSyntax,
                         out, outSize);
          }
          break;
        }
        case ParamType::kBool:
          if (!request.text.equals("0") && !request.text.equals("1")) {
            return error(request, ErrorReason::kRange, out, outSize);
          }
          break;
        case ParamType::kEnum:
          if (rec.optCount > 0) {
            bool matched = false;
            for (uint8_t o = 0; o < rec.optCount; ++o) {
              if (params_->paramOption(request.index, o).equals(request.text)) {
                matched = true;
                break;
              }
            }
            if (!matched) return error(request, ErrorReason::kRange, out, outSize);
          }
          break;
        case ParamType::kStr:
          break;
        case ParamType::kUnknown:
          return error(request, ErrorReason::kUnknown, out, outSize);
      }
      result = params_->setParam(request.index, request.text);
      if (result.ok) settingsChanged();
      break;
    }
    case Verb::kSave:
      result = params_->saveParams();
      if (result.ok) settingsSaved();
      break;
    case Verb::kReset:
      result = params_->resetParams(request.index);
      if (result.ok) settingsChanged();
      break;
    default:
      break;
  }
  if (!result.ok) return error(request, result.reason, out, outSize);
  Reply reply = baseReply(request, ReplyKind::kOk);
  reply.verb = request.verbName;
  reply.hasIndex = request.hasIndex;
  reply.index = request.index;
  return write(reply, false, out, outSize);
}

Answer Board::wifiApStatus(const Request& request, uint8_t lineIndex, char* out,
                           size_t outSize) const {
  if (lineIndex == 0) {
    Reply reply = baseReply(request, ReplyKind::kStat);
    reply.wifiAp = WifiApStatus();
    wifiAp_->wifiApStatus(reply.wifiAp);
    return write(reply, true, out, outSize);
  }
  if (lineIndex == 1) return write(baseReply(request, ReplyKind::kEnd), false, out, outSize);
  return nothing();
}

Answer Board::wifiApWrite(const Request& request, char* out, size_t outSize) {
  // Runtime-only: never modifies configRev_ or dirty_.
  Result result = wifiAp_->setWifiApEnabled(request.verb == Verb::kOn);
  if (!result.ok) return error(request, result.reason, out, outSize);
  Reply reply = baseReply(request, ReplyKind::kOk);
  reply.verb = request.verbName;
  return write(reply, false, out, outSize);
}

Answer Board::servoWrite(const Request& request, char* out, size_t outSize) {
  bool needsServo = request.verb == Verb::kSet || request.verb == Verb::kMove;
  bool oneServo = request.hasIndex && request.index != kAllItems;
  if (oneServo && request.index >= servos_->servoCount()) {
    return error(request, ErrorReason::kIndex, out, outSize);
  }

  Result result = Result::success();
  if (needsServo) {
    ServoRecord servo = ServoRecord();
    servos_->servoRecord(request.index, servo);
    if (servo.flags.contains('M')) return error(request, ErrorReason::kManaged, out, outSize);
  }
  switch (request.verb) {
    case Verb::kSet:
      result = servos_->setServo(request.index, request);
      if (result.ok) settingsChanged();
      break;
    case Verb::kMove:
      result = moveServo(request);
      break;
    case Verb::kMoves:
      result = moveServos(request);
      break;
    case Verb::kHome:
      result = servos_->homeServos();
      break;
    case Verb::kRelax:
      result = servos_->relaxServos(request.index);
      break;
    case Verb::kReset:
      result = servos_->resetServos(request.index);
      if (result.ok) settingsChanged();
      break;
    default:  // kSave
      result = servos_->saveServos();
      if (result.ok) settingsSaved();
      break;
  }
  if (!result.ok) return error(request, result.reason, out, outSize);

  Reply reply = baseReply(request, ReplyKind::kOk);
  reply.verb = request.verbName;
  reply.hasIndex = request.hasIndex;
  reply.index = request.index;
  return write(reply, false, out, outSize);
}

Result Board::moveServo(const Request& request) {
  ServoRecord servo = ServoRecord();
  servos_->servoRecord(request.index, servo);
  ServoMove move = ServoMove();
  move.hasMs = request.hasMs;
  move.ms = request.ms;
  move.easing = request.easing;
  if (request.unit == MoveUnit::kPercent) {
    move.percent = true;
    move.percentValue = static_cast<uint8_t>(request.value);
    move.us = percentToUs(servo, move.percentValue);
  } else {
    // No move goes past either end.
    if (request.value < lowEnd(servo) || request.value > highEnd(servo)) {
      return Result::failure(ErrorReason::kRange);
    }
    move.us = request.value;
  }
  return servos_->moveServo(request.index, move);
}

Result Board::moveServos(const Request& request) {
  if (request.mask == 0) return Result::failure(ErrorReason::kRange);
  uint8_t count = servos_->servoCount();
  if (count == 0 || (count < 32 && (request.mask >> count) != 0)) {
    return Result::failure(ErrorReason::kIndex);
  }
  for (uint8_t i = 0; i < count && i < 32; ++i) {
    if ((request.mask & (static_cast<uint32_t>(1) << i)) == 0) continue;
    ServoRecord servo = ServoRecord();
    servos_->servoRecord(i, servo);
    if (servo.flags.contains('M')) return Result::failure(ErrorReason::kManaged);
  }
  if (request.unit == MoveUnit::kMicroseconds) {
    for (uint8_t i = 0; i < count && i < 32; ++i) {
      if ((request.mask & (static_cast<uint32_t>(1) << i)) == 0) continue;
      ServoRecord servo = ServoRecord();
      servos_->servoRecord(i, servo);
      if (request.value < lowEnd(servo) || request.value > highEnd(servo)) {
        return Result::failure(ErrorReason::kRange);
      }
    }
  }
  ServoMove move = ServoMove();
  move.hasMs = request.hasMs;
  move.ms = request.ms;
  move.easing = request.easing;
  if (request.unit == MoveUnit::kPercent) {
    move.percent = true;
    move.percentValue = static_cast<uint8_t>(request.value);
    move.us = 0;
  } else {
    move.us = request.value;
  }
  return servos_->moveServos(request.mask, move);
}

}  // namespace capabilities
