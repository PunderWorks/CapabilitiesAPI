#include "capabilities/request.h"

#include <string.h>

#include "capabilities/checksum.h"
#include "capabilities/line_writer.h"

namespace capabilities {

namespace {

const char kPrefix[] = "CAPI,";
const size_t kPrefixLength = 5;

RequestStatus fail(Request& request, ErrorReason reason) {
  request.reason = reason;
  return RequestStatus::kError;
}

RequestStatus failNumber(Request& request, NumberStatus status) {
  return fail(request, status == NumberStatus::kRange ? ErrorReason::kRange : ErrorReason::kSyntax);
}

// Reads the index field. `all` allows `*`. A number that isn't one is
// `syntax`; one above 254 is `index`. Either way the index stays unset.
RequestStatus readIndex(FieldReader& fields, bool all, Request& request) {
  Span text;
  if (!fields.next(text)) return fail(request, ErrorReason::kSyntax);
  if (all && text.equals("*")) {
    request.hasIndex = true;
    request.index = kAllItems;
    return RequestStatus::kOk;
  }
  uint32_t value = 0;
  NumberStatus status = parseDecimal(text, kMaxIndex, value);
  if (status != NumberStatus::kOk) {
    return fail(request, status == NumberStatus::kRange ? ErrorReason::kIndex : ErrorReason::kSyntax);
  }
  request.hasIndex = true;
  request.index = static_cast<uint8_t>(value);
  return RequestStatus::kOk;
}

// LIST? with an optional index. An empty index field counts as none.
RequestStatus readList(FieldReader& fields, Request& request) {
  Span text;
  if (!fields.next(text) || text.empty()) return RequestStatus::kOk;
  FieldReader again(text.data, text.size);
  return readIndex(again, false, request);
}

RequestStatus readNumber(FieldReader& fields, uint32_t max, Request& request) {
  Span text;
  if (!fields.next(text)) return fail(request, ErrorReason::kSyntax);
  uint32_t value = 0;
  NumberStatus status = parseDecimal(text, max, value);
  if (status != NumberStatus::kOk) return failNumber(request, status);
  request.hasValue = true;
  request.value = static_cast<uint16_t>(value);
  return RequestStatus::kOk;
}

RequestStatus readSet(FieldReader& fields, Request& request) {
  RequestStatus status = readIndex(fields, false, request);
  if (status != RequestStatus::kOk) return status;
  Span name;
  if (!fields.next(name)) return fail(request, ErrorReason::kSyntax);
  if (!servoFieldFromName(name, request.field)) return fail(request, ErrorReason::kUnknown);

  switch (request.field) {
    case ServoField::kClosed:
    case ServoField::kOpen:
    case ServoField::kSpeed:
      return readNumber(fields, 65535, request);
    case ServoField::kAccel: {
      Span text;
      if (!fields.next(text)) return fail(request, ErrorReason::kSyntax);
      if (text.empty()) return RequestStatus::kOk;  // the board's default
      FieldReader again(text.data, text.size);
      return readNumber(again, 255, request);
    }
    case ServoField::kLabel:
    case ServoField::kGroup: {
      Span text;
      if (!fields.next(text)) return fail(request, ErrorReason::kSyntax);
      bool valid = request.field == ServoField::kLabel ? isValidLabel(text) : isValidGroup(text);
      if (!valid) return fail(request, ErrorReason::kRange);
      request.text = text;
      return RequestStatus::kOk;
    }
  }
  return fail(request, ErrorReason::kUnknown);
}

RequestStatus readMoveParams(FieldReader& fields, Request& request) {
  Span target;
  if (!fields.next(target) || target.empty()) return fail(request, ErrorReason::kSyntax);

  uint32_t value = 0;
  NumberStatus number;
  if (target.data[target.size - 1] == '%') {
    request.unit = MoveUnit::kPercent;
    number = parseDecimal(Span::of(target.data, target.size - 1u), 100, value);
  } else {
    request.unit = MoveUnit::kMicroseconds;
    number = parseDecimal(target, 65535, value);
  }
  if (number != NumberStatus::kOk) return failNumber(request, number);
  request.hasValue = true;
  request.value = static_cast<uint16_t>(value);

  Span ms;
  if (fields.next(ms) && !ms.empty()) {
    number = parseDecimal(ms, 65535, value);
    if (number != NumberStatus::kOk) return failNumber(request, number);
    request.hasMs = true;
    request.ms = static_cast<uint16_t>(value);
  }

  Span ease;
  if (fields.next(ease) && !ease.empty()) {
    if (!moveEasingFromName(ease, request.easing)) return fail(request, ErrorReason::kSyntax);
  }
  return RequestStatus::kOk;
}

RequestStatus readMove(FieldReader& fields, Request& request) {
  RequestStatus status = readIndex(fields, false, request);
  if (status != RequestStatus::kOk) return status;
  return readMoveParams(fields, request);
}

RequestStatus readMoves(FieldReader& fields, Request& request) {
  Span maskText;
  if (!fields.next(maskText) || !parseHex(maskText, request.mask)) {
    return fail(request, ErrorReason::kSyntax);
  }
  if (request.mask == 0) return fail(request, ErrorReason::kRange);
  return readMoveParams(fields, request);
}

bool writeMoveParams(LineWriter& line, const Request& request) {
  if (!request.hasValue) return false;
  if (request.unit == MoveUnit::kPercent && request.value > 100) return false;
  const char* easeName = moveEasingName(request.easing);
  if (easeName[0] == '\0') return false;
  line.number(request.value);
  if (request.unit == MoveUnit::kPercent) line.append('%');
  if (request.easing != MoveEasing::kLinear) {
    line.optionalNumber(request.hasMs, request.ms);
    line.field(easeName);
  } else if (request.hasMs) {
    line.number(request.ms);
  }
  return true;
}

RequestStatus readServo(FieldReader& fields, Request& request) {
  switch (request.verb) {
    case Verb::kList:
      return readList(fields, request);
    case Verb::kSet:
      return readSet(fields, request);
    case Verb::kSave:
    case Verb::kHome:
      return RequestStatus::kOk;
    case Verb::kReset:
    case Verb::kRelax:
      return readIndex(fields, true, request);
    case Verb::kMove:
      return readMove(fields, request);
    case Verb::kMoves:
      return readMoves(fields, request);
    default:
      return fail(request, ErrorReason::kUnknown);
  }
}

bool supports(Capability capability, uint8_t capabilities) {
  switch (capability) {
    case Capability::kServo:
      return (capabilities & kServoCapability) != 0;
    case Capability::kCmd:
      return (capabilities & kCmdCapability) != 0;
    case Capability::kSys:
      return (capabilities & kSysCapability) != 0;
    case Capability::kLight:
      return (capabilities & kLightCapability) != 0;
    case Capability::kAxis:
      return (capabilities & kAxisCapability) != 0;
    case Capability::kTelem:
      return (capabilities & kTelemCapability) != 0;
    case Capability::kParam:
      return (capabilities & kParamCapability) != 0;
    case Capability::kWifiAp:
      return (capabilities & kWifiApCapability) != 0;
    default:
      return false;
  }
}

bool isWifiApVerb(Verb verb) {
  return verb == Verb::kStatus || verb == Verb::kOn || verb == Verb::kOff;
}

RequestStatus readTelem(FieldReader& fields, Request& request) {
  if (request.verb == Verb::kList || request.verb == Verb::kPoll) return readList(fields, request);
  return fail(request, ErrorReason::kUnknown);
}

RequestStatus readParam(FieldReader& fields, Request& request) {
  switch (request.verb) {
    case Verb::kList:
      return readList(fields, request);
    case Verb::kOpts:
      return readIndex(fields, false, request);
    case Verb::kSet: {
      RequestStatus status = readIndex(fields, false, request);
      if (status != RequestStatus::kOk) return status;
      Span text;
      if (!fields.next(text)) return fail(request, ErrorReason::kSyntax);
      if (!isValidText(text, 0, kMaxParamValueLength) || text.contains('*')) {
        return fail(request, ErrorReason::kRange);
      }
      request.text = text;
      return RequestStatus::kOk;
    }
    case Verb::kSave:
      return RequestStatus::kOk;
    case Verb::kReset:
      return readIndex(fields, true, request);
    default:
      return fail(request, ErrorReason::kUnknown);
  }
}

RequestStatus readSigned(FieldReader& fields, int32_t min, int32_t max, int32_t& out,
                         Request& request) {
  Span text;
  if (!fields.next(text)) return fail(request, ErrorReason::kSyntax);
  NumberStatus status = parseSignedDecimal(text, min, max, out);
  if (status != NumberStatus::kOk) return failNumber(request, status);
  return RequestStatus::kOk;
}

RequestStatus readOptionalSpeed(FieldReader& fields, Request& request) {
  Span text;
  if (!fields.next(text) || text.empty()) return RequestStatus::kOk;
  uint32_t value = 0;
  NumberStatus status = parseDecimal(text, 100, value);
  if (status != NumberStatus::kOk) return failNumber(request, status);
  request.hasSpeed = true;
  request.speed = static_cast<uint8_t>(value);
  return RequestStatus::kOk;
}

RequestStatus readAxis(FieldReader& fields, Request& request) {
  static constexpr int32_t kInt32Min = static_cast<int32_t>(-2147483647L - 1L);
  static constexpr int32_t kInt32Max = static_cast<int32_t>(2147483647L);
  switch (request.verb) {
    case Verb::kList:
      return readList(fields, request);
    case Verb::kMove:
    case Verb::kRel: {
      RequestStatus status = readIndex(fields, false, request);
      if (status != RequestStatus::kOk) return status;
      status = readSigned(fields, kInt32Min, kInt32Max, request.target, request);
      return status == RequestStatus::kOk ? readOptionalSpeed(fields, request) : status;
    }
    case Verb::kVel: {
      RequestStatus status = readIndex(fields, false, request);
      return status == RequestStatus::kOk
                 ? readSigned(fields, -100, 100, request.target, request)
                 : status;
    }
    case Verb::kHome:
    case Verb::kStop:
      return readIndex(fields, true, request);
    default:
      return fail(request, ErrorReason::kUnknown);
  }
}

RequestStatus readLight(FieldReader& fields, Request& request) {
  switch (request.verb) {
    case Verb::kList:
      return readList(fields, request);
    case Verb::kModes:
      return readIndex(fields, false, request);
    case Verb::kPower: {
      RequestStatus status = readIndex(fields, true, request);
      return status == RequestStatus::kOk ? readNumber(fields, 1, request) : status;
    }
    case Verb::kBright: {
      RequestStatus status = readIndex(fields, true, request);
      return status == RequestStatus::kOk ? readNumber(fields, 100, request) : status;
    }
    case Verb::kColor: {
      RequestStatus status = readIndex(fields, true, request);
      if (status != RequestStatus::kOk) return status;
      Span text;
      if (!fields.next(text) || !parseRgb(text, request.color)) {
        return fail(request, ErrorReason::kSyntax);
      }
      return RequestStatus::kOk;
    }
    case Verb::kMode: {
      RequestStatus status = readIndex(fields, false, request);
      if (status != RequestStatus::kOk) return status;
      Span text;
      if (!fields.next(text) || text.empty()) return fail(request, ErrorReason::kSyntax);
      if (text.equals("R")) {
        request.randomMode = true;
        return RequestStatus::kOk;
      }
      uint32_t value = 0;
      NumberStatus number = parseDecimal(text, kMaxIndex, value);
      if (number != NumberStatus::kOk) return failNumber(request, number);
      request.hasValue = true;
      request.value = static_cast<uint16_t>(value);
      return RequestStatus::kOk;
    }
    default:
      return fail(request, ErrorReason::kUnknown);
  }
}

bool isSysVerb(Verb verb) {
  return verb == Verb::kStop || verb == Verb::kSave || verb == Verb::kReset ||
         verb == Verb::kReboot;
}

}  // namespace

RequestStatus parseRequest(const char* line, size_t size, const char* boardId,
                           uint8_t capabilities, Request& request) {
  request = Request();
  if (size > kMaxRequestLength || !isPrintable(line, size)) return RequestStatus::kIgnore;
  size_t bodySize = 0;
  if (checkChecksum(line, size, bodySize) == ChecksumStatus::kInvalid) {
    return RequestStatus::kIgnore;
  }
  if (bodySize < kPrefixLength || memcmp(line, kPrefix, kPrefixLength) != 0) {
    return RequestStatus::kIgnore;
  }

  FieldReader fields(line + kPrefixLength, bodySize - kPrefixLength);
  fields.next(request.board);
  bool everyBoard = request.board.equals("*");
  if (!everyBoard && !request.board.equals(boardId)) return RequestStatus::kIgnore;

  Span word = Span();  // stays empty when the line ends after the board id
  fields.next(word);
  request.capabilityName = Span::of(capabilityName(Capability::kCaps));
  request.capability = Capability::kCaps;
  request.verbName = word;

  if (word.equals(verbName(Verb::kWho))) {
    request.verb = Verb::kWho;
    if (!fields.next(request.nonce) || !isValidNonce(request.nonce)) {
      request.nonce = Span();
      return everyBoard ? RequestStatus::kIgnore : fail(request, ErrorReason::kSyntax);
    }
    return RequestStatus::kOk;
  }
  if (everyBoard) {
    Span verb = Span();
    if (word.equals(capabilityName(Capability::kSys)) && fields.next(verb) &&
        verb.equals(verbName(Verb::kStop)) && supports(Capability::kSys, capabilities)) {
      request.capabilityName = word;
      request.capability = Capability::kSys;
      request.verbName = verb;
      request.verb = Verb::kStop;
      return RequestStatus::kOk;
    }
    return RequestStatus::kIgnore;
  }
  if (word.equals(verbName(Verb::kCapsQuery))) {
    request.verb = Verb::kCapsQuery;
    return RequestStatus::kOk;
  }

  // A capability, then its verb.
  request.capabilityName = word;
  request.capability = capabilityFromName(word);
  Span verb = Span();
  fields.next(verb);
  request.verbName = verb;
  if (!supports(request.capability, capabilities)) return fail(request, ErrorReason::kUnknown);
  if (verb.empty()) return fail(request, ErrorReason::kSyntax);
  if (!verbFromName(verb, request.verb)) return fail(request, ErrorReason::kUnknown);

  if (request.capability == Capability::kServo) return readServo(fields, request);
  if (request.capability == Capability::kLight) return readLight(fields, request);
  if (request.capability == Capability::kAxis) return readAxis(fields, request);
  if (request.capability == Capability::kTelem) return readTelem(fields, request);
  if (request.capability == Capability::kParam) return readParam(fields, request);
  if (request.capability == Capability::kWifiAp) {
    return isWifiApVerb(request.verb) ? RequestStatus::kOk : fail(request, ErrorReason::kUnknown);
  }
  if (request.capability == Capability::kSys) {
    return isSysVerb(request.verb) ? RequestStatus::kOk : fail(request, ErrorReason::kUnknown);
  }
  if (request.verb == Verb::kList) return readList(fields, request);
  return fail(request, ErrorReason::kUnknown);
}

size_t formatRequest(const Request& request, char* buffer, size_t bufferSize) {
  LineWriter line(buffer, bufferSize, kMaxRequestLength, true);
  bool everyBoard = request.board.equals("*");
  if (!everyBoard && !isValidBoardId(request.board)) line.fail();
  line.field(request.board);

  if (request.verb == Verb::kWho) {
    if (!isValidNonce(request.nonce)) line.fail();
    line.field(verbName(Verb::kWho));
    line.field(request.nonce);
    return line.finish();
  }
  bool broadcastStop = request.capability == Capability::kSys && request.verb == Verb::kStop;
  if (everyBoard && !broadcastStop) return 0;
  if (request.verb == Verb::kCapsQuery) {
    line.field(verbName(Verb::kCapsQuery));
    return line.finish();
  }

  if (request.capability == Capability::kSys) {
    if (!isSysVerb(request.verb) || request.hasIndex) return 0;
    line.field(capabilityName(request.capability));
    line.field(verbName(request.verb));
    return line.finish();
  }
  if (request.capability == Capability::kWifiAp) {
    if (!isWifiApVerb(request.verb) || request.hasIndex) return 0;
    line.field(capabilityName(request.capability));
    line.field(verbName(request.verb));
    return line.finish();
  }

  if (request.capability != Capability::kServo && request.capability != Capability::kCmd &&
      request.capability != Capability::kLight && request.capability != Capability::kAxis &&
      request.capability != Capability::kTelem && request.capability != Capability::kParam) {
    return 0;
  }
  if (request.capability == Capability::kLight && request.verb != Verb::kList &&
      request.verb != Verb::kModes && request.verb != Verb::kPower &&
      request.verb != Verb::kBright && request.verb != Verb::kColor &&
      request.verb != Verb::kMode) {
    return 0;
  }
  if (request.capability == Capability::kAxis && request.verb != Verb::kList &&
      request.verb != Verb::kMove && request.verb != Verb::kRel && request.verb != Verb::kVel &&
      request.verb != Verb::kHome && request.verb != Verb::kStop) {
    return 0;
  }
  if (request.capability == Capability::kTelem && request.verb != Verb::kList &&
      request.verb != Verb::kPoll) {
    return 0;
  }
  if (request.capability == Capability::kParam && request.verb != Verb::kList &&
      request.verb != Verb::kOpts && request.verb != Verb::kSet &&
      request.verb != Verb::kSave && request.verb != Verb::kReset) {
    return 0;
  }
  line.field(capabilityName(request.capability));
  line.field(verbName(request.verb));
  bool needsIndex = request.verb != Verb::kList && request.verb != Verb::kPoll &&
                    request.verb != Verb::kSave &&
                    !(request.capability == Capability::kServo && request.verb == Verb::kHome) &&
                    request.verb != Verb::kMoves;
  if (needsIndex && !request.hasIndex) return 0;
  if (request.verb == Verb::kMoves && request.hasIndex) return 0;
  if (request.hasIndex) {
    bool all = request.index == kAllItems;
    bool allAllowed = request.verb == Verb::kReset || request.verb == Verb::kRelax ||
                      request.verb == Verb::kPower || request.verb == Verb::kBright ||
                      request.verb == Verb::kColor ||
                      (request.capability == Capability::kAxis &&
                       (request.verb == Verb::kHome || request.verb == Verb::kStop));
    if (all && !allAllowed) return 0;
    if (all) {
      line.field("*");
    } else if (request.index > kMaxIndex) {
      return 0;
    } else {
      line.number(request.index);
    }
  }

  switch (request.verb) {
    case Verb::kSet:
      if (request.capability == Capability::kParam) {
        if (!isValidText(request.text, 0, kMaxParamValueLength) || request.text.contains('*')) {
          return 0;
        }
        line.field(request.text);
        break;
      }
      line.field(servoFieldName(request.field));
      switch (request.field) {
        case ServoField::kLabel:
          if (!isValidLabel(request.text)) return 0;
          line.field(request.text);
          break;
        case ServoField::kGroup:
          if (!isValidGroup(request.text)) return 0;
          line.field(request.text);
          break;
        case ServoField::kAccel:
          if (request.hasValue && request.value > 255) return 0;
          line.optionalNumber(request.hasValue, request.value);
          break;
        default:
          if (!request.hasValue) return 0;
          line.number(request.value);
          break;
      }
      break;
    case Verb::kMove:
      if (request.capability == Capability::kAxis) {
        if (request.hasSpeed && request.speed > 100) return 0;
        line.signedNumber(request.target);
        if (request.hasSpeed) line.number(request.speed);
      } else if (!writeMoveParams(line, request)) {
        return 0;
      }
      break;
    case Verb::kRel:
      if (request.hasSpeed && request.speed > 100) return 0;
      line.signedNumber(request.target);
      if (request.hasSpeed) line.number(request.speed);
      break;
    case Verb::kVel:
      if (request.target < -100 || request.target > 100) return 0;
      line.signedNumber(request.target);
      break;
    case Verb::kMoves:
      if (request.mask == 0) return 0;
      line.hex(request.mask);
      if (!writeMoveParams(line, request)) return 0;
      break;
    case Verb::kPower:
      if (!request.hasValue || request.value > 1) return 0;
      line.number(request.value);
      break;
    case Verb::kBright:
      if (!request.hasValue || request.value > 100) return 0;
      line.number(request.value);
      break;
    case Verb::kColor:
      if (request.color > 0xFFFFFFUL) return 0;
      line.rgb(request.color);
      break;
    case Verb::kMode:
      if (request.randomMode) {
        line.field("R");
      } else if (request.hasValue && request.value <= kMaxIndex) {
        line.number(request.value);
      } else {
        return 0;
      }
      break;
    default:
      break;
  }
  return line.finish();
}

}  // namespace capabilities
