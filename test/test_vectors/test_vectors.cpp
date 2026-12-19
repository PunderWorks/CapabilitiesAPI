// Runs every case in vectors/serial.jsonl (through the generated
// capi_vectors.h; see scripts/vector_header.py) against the parser, and checks
// that formatting what was parsed gives back the same line.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unity.h>

#include "capabilities/checksum.h"
#include "capabilities/reply.h"
#include "capabilities/request.h"
#include "capi_vectors.h"

using namespace capabilities;

namespace {

const char kBoardId[] = "BOARDA";
const uint8_t kCapabilities = kServoCapability | kCmdCapability | kSysCapability |
                              kLightCapability | kAxisCapability | kTelemCapability |
                              kParamCapability | kWifiApCapability;

// Builds the canonical `key=value;...` form vector_header.py writes.
class Items {
 public:
  void raw(const char* key, const char* value) {
    snprintf(items_[count_++], sizeof(items_[0]), "%s=%s", key, value);
  }
  void text(const char* key, Span value) {
    snprintf(items_[count_++], sizeof(items_[0]), "%s=%.*s", key, static_cast<int>(value.size),
             value.size ? value.data : "");
  }
  void number(const char* key, unsigned long value) {
    snprintf(items_[count_++], sizeof(items_[0]), "%s=%lu", key, value);
  }
  void nullable(const char* key, bool present, unsigned long value) {
    if (present) {
      number(key, value);
    } else {
      raw(key, "null");
    }
  }
  void signedNullable(const char* key, bool present, long value) {
    if (present) {
      snprintf(items_[count_++], sizeof(items_[0]), "%s=%ld", key, value);
    } else {
      raw(key, "null");
    }
  }
  void nullableText(const char* key, Span value) {
    if (value.empty()) {
      raw(key, "null");
    } else {
      text(key, value);
    }
  }
  void rgb(const char* key, uint32_t value) {
    snprintf(items_[count_++], sizeof(items_[0]), "%s=%06lX", key,
             static_cast<unsigned long>(value));
  }
  void nullableRgb(const char* key, bool present, uint32_t value) {
    if (present) {
      rgb(key, value);
    } else {
      raw(key, "null");
    }
  }
  void flag(const char* key, bool value) { raw(key, value ? "true" : "false"); }

  const char* render() {
    qsort(items_, static_cast<size_t>(count_), sizeof(items_[0]), compare);
    out_[0] = '\0';
    for (int i = 0; i < count_; ++i) {
      if (i) strcat(out_, ";");
      strcat(out_, items_[i]);
    }
    return out_;
  }

 private:
  static int compare(const void* a, const void* b) {
    return strcmp(static_cast<const char*>(a), static_cast<const char*>(b));
  }

  char items_[24][200];
  int count_ = 0;
  char out_[24 * 200];
};

void renderRequest(const Request& r, Items& items) {
  items.text("board", r.board);
  items.text("verb", r.verbName);
  if (r.verb == Verb::kWho) items.text("nonce", r.nonce);
  if (r.verb != Verb::kWho && r.verb != Verb::kCapsQuery) items.text("cap", r.capabilityName);
  if (r.hasIndex) {
    if (r.index == kAllItems) {
      items.raw("n", "*");
    } else {
      items.number("n", r.index);
    }
  }
  if (r.verb == Verb::kSet) {
    if (r.capability == Capability::kParam) {
      items.text("value", r.text);
    } else {
      items.raw("field", servoFieldName(r.field));
      switch (r.field) {
        case ServoField::kClosed:
        case ServoField::kOpen:
          items.number("us", r.value);
          break;
        case ServoField::kSpeed:
          items.number("ms", r.value);
          break;
        case ServoField::kAccel:
          items.nullable("accel", r.hasValue, r.value);
          break;
        case ServoField::kLabel:
          items.text("label", r.text);
          break;
        case ServoField::kGroup:
          items.text("group", r.text);
          break;
      }
    }
  }
  if (r.verb == Verb::kMoves) {
    items.number("mask", r.mask);
  }
  if (r.capability == Capability::kAxis && r.verb == Verb::kMove) {
    items.signedNullable("target", true, r.target);
    items.nullable("speed", r.hasSpeed, r.speed);
  } else if (r.verb == Verb::kMove || r.verb == Verb::kMoves) {
    items.number(r.unit == MoveUnit::kPercent ? "target.percent" : "target.us", r.value);
    items.nullable("ms", r.hasMs, r.ms);
    if (r.easing != MoveEasing::kLinear) items.raw("easing", moveEasingName(r.easing));
  }
  if (r.verb == Verb::kPower) items.number("on", r.value);
  if (r.verb == Verb::kBright) items.number("percent", r.value);
  if (r.verb == Verb::kColor) items.rgb("color", r.color);
  if (r.verb == Verb::kMode) {
    if (r.randomMode) {
      items.raw("mode", "R");
    } else {
      items.number("mode", r.value);
    }
  }
  if (r.verb == Verb::kRel) {
    items.signedNullable("delta", true, r.target);
    items.nullable("speed", r.hasSpeed, r.speed);
  }
  if (r.verb == Verb::kVel) {
    items.signedNullable("speed", true, r.target);
  }
}

void renderError(const Request& r, Items& items) {
  items.text("verb", r.verbName);
  items.nullable("n", r.hasIndex, r.index);
  items.raw("reason", errorReasonName(r.reason));
}

void renderReply(const Reply& r, Items& items) {
  const BoardInfo& info = r.info;
  items.text("board", r.board);
  items.text("cap", r.capabilityName);
  items.raw("kind", replyKindName(r.kind));
  switch (r.kind) {
    case ReplyKind::kHere:
      items.text("nonce", r.nonce);
      items.number("protocol", info.protocol);
      items.text("name", info.name);
      items.text("firmware", info.firmware);
      items.nullableText("firmware_date", info.firmwareDate);
      items.nullable("config_rev", info.hasConfigRev, info.configRev);
      break;
    case ReplyKind::kHeader:
      items.number("protocol", info.protocol);
      items.text("board_type", info.boardType);
      items.text("firmware", info.firmware);
      items.nullableText("firmware_date", info.firmwareDate);
      items.nullable("config_rev", info.hasConfigRev, info.configRev);
      items.flag("dirty", info.dirty);
      items.text("name", info.name);
      break;
    case ReplyKind::kDescription:
      if (r.hasIndex) items.number("n", r.index);
      items.text("description", r.text);
      break;
    case ReplyKind::kCapability:
      items.text("name", r.entry.name);
      items.number("version", r.entry.version);
      items.nullable("count", r.entry.hasCount, r.entry.count);
      break;
    case ReplyKind::kRecord:
      if (r.capability == Capability::kServo) {
        const ServoRecord& s = r.servo;
        items.number("n", s.index);
        items.text("channel", s.channel);
        items.text("group", s.group);
        items.number("legacy_mask", s.legacyMask);
        items.text("flags", s.flags);
        items.number("closed_us", s.closedUs);
        items.number("open_us", s.openUs);
        items.number("speed_ms", s.speedMs);
        items.nullable("accel", s.hasAccel, s.accel);
        items.raw("state", s.state == ServoState::kUnknown ? "unknown" : servoStateName(s.state));
        items.text("label", s.label);
      } else if (r.capability == Capability::kLight) {
        const LightRecord& l = r.light;
        items.number("n", l.index);
        items.text("group", l.group);
        items.text("flags", l.flags);
        items.raw("state", l.state == LightState::kUnknown ? "unknown" : lightStateName(l.state));
        items.nullable("brightness", l.hasBrightness, l.brightness);
        items.nullableRgb("color", l.hasColor, l.color);
        items.nullable("mode", l.hasMode, l.mode);
        items.number("mode_count", l.modeCount);
        items.text("label", l.label);
      } else if (r.capability == Capability::kAxis) {
        const AxisRecord& a = r.axis;
        items.number("n", a.index);
        items.text("group", a.group);
        items.text("flags", a.flags);
        items.raw("unit", a.unit == AxisUnit::kUnknown ? "unknown" : axisUnitName(a.unit));
        items.signedNullable("min", true, a.min);
        items.signedNullable("max", true, a.max);
        items.signedNullable("pos", a.hasPos, a.pos);
        items.raw("state", a.state == AxisState::kUnknown ? "unknown" : axisStateName(a.state));
        items.text("label", a.label);
      } else if (r.capability == Capability::kTelem) {
        const TelemRecord& t = r.telem;
        items.number("n", t.index);
        items.text("group", t.group);
        items.text("key", t.key);
        items.raw("type", t.type == TelemType::kUnknown ? "unknown" : telemTypeName(t.type));
        items.text("unit", t.unit);
        items.text("flags", t.flags);
        items.text("value", t.value);
        items.text("label", t.label);
      } else if (r.capability == Capability::kParam) {
        const ParamRecord& p = r.param;
        items.number("n", p.index);
        items.text("group", p.group);
        items.text("key", p.key);
        items.raw("type", p.type == ParamType::kUnknown ? "unknown" : paramTypeName(p.type));
        items.text("flags", p.flags);
        items.signedNullable("min", p.hasMin, p.min);
        items.signedNullable("max", p.hasMax, p.max);
        items.number("opt_count", p.optCount);
        items.text("value", p.value);
        items.text("label", p.label);
      } else {
        const CommandRecord& c = r.command;
        items.number("n", c.index);
        items.nullable("duration_ms", c.hasDuration, c.durationMs);
        items.text("command", c.command);
        if (!c.group.empty() || !c.flags.empty()) items.text("group", c.group);
        if (!c.flags.empty()) items.text("flags", c.flags);
      }
      break;
    case ReplyKind::kArg: {
      const CommandArgRecord& a = r.arg;
      items.number("n", a.commandIndex);
      items.number("a", a.argIndex);
      items.text("name", a.name);
      items.raw("type", a.type == ArgType::kUnknown ? "unknown" : argTypeName(a.type));
      items.text("flags", a.flags);
      items.signedNullable("min", a.hasMin, a.min);
      items.signedNullable("max", a.hasMax, a.max);
      items.text("default", a.defaultValue);
      items.text("detail", a.detail);
      break;
    }
    case ReplyKind::kOk:
    case ReplyKind::kError:
      items.text("verb", r.verb);
      items.nullable("n", r.hasIndex, r.index);
      if (r.kind == ReplyKind::kError) items.text("reason", r.reasonName);
      break;
    case ReplyKind::kEnd:
      break;
    case ReplyKind::kPrefix:
      items.text("prefix", r.text);
      if (!r.flags.empty()) items.text("flags", r.flags);
      break;
    case ReplyKind::kMode:
      items.number("n", r.lightMode.zoneIndex);
      items.number("m", r.lightMode.modeIndex);
      items.text("label", r.lightMode.label);
      break;
    case ReplyKind::kVal:
      items.number("n", r.telemVal.index);
      items.text("flags", r.telemVal.flags);
      items.text("value", r.telemVal.value);
      break;
    case ReplyKind::kOpt:
      items.number("n", r.paramOpt.paramIndex);
      items.number("o", r.paramOpt.optionIndex);
      items.text("value", r.paramOpt.value);
      break;
    case ReplyKind::kStat:
      items.raw("state", r.wifiAp.state == WifiApState::kUnknown ? "unknown"
                                                                 : wifiApStateName(r.wifiAp.state));
      items.text("ssid", r.wifiAp.ssid);
      items.text("ip", r.wifiAp.ip);
      break;
  }
}

void message(char* out, size_t size, const VectorCase& c) {
  snprintf(out, size, "vectors/serial.jsonl:%d: %s", c.lineNumber, c.line);
}

// The line as formatting writes it: with its checksum, even when the vector
// leaves it off.
void signedLine(const char* line, char* out, size_t size) {
  size_t length = strlen(line);
  size_t body = 0;
  snprintf(out, size, "%s", line);
  if (checkChecksum(line, length, body) == ChecksumStatus::kAbsent && length + 4 <= size) {
    writeChecksum(line, length, out + length);
    out[length + 3] = '\0';
  }
}

void test_requests(void) {
  int checked = 0;
  for (const VectorCase& c : kVectorCases) {
    if (!c.request) continue;
    char where[300];
    message(where, sizeof(where), c);
    Request request;
    RequestStatus status = parseRequest(c.line, strlen(c.line), kBoardId, kCapabilities, request);
    Items items;
    switch (c.outcome) {
      case 'i':
        TEST_ASSERT_EQUAL_MESSAGE(RequestStatus::kIgnore, status, where);
        break;
      case 'x':
        TEST_ASSERT_EQUAL_MESSAGE(RequestStatus::kError, status, where);
        renderError(request, items);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(c.expected, items.render(), where);
        break;
      default: {
        TEST_ASSERT_EQUAL_MESSAGE(RequestStatus::kOk, status, where);
        renderRequest(request, items);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(c.expected, items.render(), where);
        char expected[kRequestBufferSize + 3];
        signedLine(c.line, expected, sizeof(expected));
        char formatted[kRequestBufferSize];
        size_t formattedLen = formatRequest(request, formatted, sizeof(formatted));
        TEST_ASSERT_NOT_EQUAL_MESSAGE(0, formattedLen, where);
        Request again;
        TEST_ASSERT_EQUAL_MESSAGE(
            RequestStatus::kOk, parseRequest(formatted, formattedLen, kBoardId, kCapabilities, again),
            where);
        Items reread;
        renderRequest(again, reread);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(c.expected, reread.render(), where);
        // Canonical formatting omits explicit default `,L`.
        const char* explicitLinear = strstr(expected, ",L*");
        if (explicitLinear != nullptr) {
          char canonical[kRequestBufferSize + 3];
          size_t prefixLen = static_cast<size_t>(explicitLinear - expected);
          memcpy(canonical, expected, prefixLen);
          writeChecksum(canonical, prefixLen, canonical + prefixLen);
          canonical[prefixLen + 3] = '\0';
          TEST_ASSERT_EQUAL_STRING_MESSAGE(canonical, formatted, where);
        } else {
          TEST_ASSERT_EQUAL_STRING_MESSAGE(expected, formatted, where);
        }
        break;
      }
    }
    ++checked;
  }
  TEST_ASSERT_GREATER_THAN(40, checked);
}

void test_replies(void) {
  int checked = 0;
  for (const VectorCase& c : kVectorCases) {
    if (c.request) continue;
    char where[300];
    message(where, sizeof(where), c);
    Reply reply;
    bool read = parseReply(c.line, strlen(c.line), reply);
    if (c.outcome == 'i') {
      TEST_ASSERT_FALSE_MESSAGE(read, where);
    } else {
      TEST_ASSERT_TRUE_MESSAGE(read, where);
      Items items;
      renderReply(reply, items);
      TEST_ASSERT_EQUAL_STRING_MESSAGE(c.expected, items.render(), where);
      // A state or arg type this library doesn't know can't be written back.
      bool unknownState = reply.kind == ReplyKind::kRecord &&
                          reply.capability == Capability::kServo &&
                          reply.servo.state == ServoState::kUnknown;
      bool unknownArgType = reply.kind == ReplyKind::kArg &&
                            reply.arg.type == ArgType::kUnknown;
      bool unknownLightState = reply.kind == ReplyKind::kRecord &&
                               reply.capability == Capability::kLight &&
                               reply.light.state == LightState::kUnknown;
      bool unknownAxis = reply.kind == ReplyKind::kRecord &&
                         reply.capability == Capability::kAxis &&
                         (reply.axis.unit == AxisUnit::kUnknown ||
                          reply.axis.state == AxisState::kUnknown);
      bool unknownTelem = reply.kind == ReplyKind::kRecord &&
                          reply.capability == Capability::kTelem &&
                          reply.telem.type == TelemType::kUnknown;
      bool unknownParam = reply.kind == ReplyKind::kRecord &&
                          reply.capability == Capability::kParam &&
                          reply.param.type == ParamType::kUnknown;
      bool unknownWifiAp = reply.kind == ReplyKind::kStat &&
                           reply.wifiAp.state == WifiApState::kUnknown;
      if (!unknownState && !unknownArgType && !unknownLightState && !unknownAxis &&
          !unknownTelem && !unknownParam && !unknownWifiAp) {
        char formatted[kReplyBufferSize];
        TEST_ASSERT_NOT_EQUAL_MESSAGE(0, formatReply(reply, formatted, sizeof(formatted)), where);
        // Formatting then parsing again reads the same.
        Reply again;
        TEST_ASSERT_TRUE_MESSAGE(parseReply(formatted, strlen(formatted), again), where);
        Items reread;
        renderReply(again, reread);
        TEST_ASSERT_EQUAL_STRING_MESSAGE(c.expected, reread.render(), where);
        // And gives back the same line, unless the reader dropped something:
        // fields after the known ones, or a malformed date read as empty.
        bool hasDate = reply.kind == ReplyKind::kHere || reply.kind == ReplyKind::kHeader;
        bool dateDropped = hasDate && reply.info.firmwareDate.empty();
        if (reply.extraFields == 0 && !dateDropped) {
          TEST_ASSERT_EQUAL_STRING_MESSAGE(c.line, formatted, where);
        }
      }
    }
    ++checked;
  }
  TEST_ASSERT_GREATER_THAN(25, checked);
}

}  // namespace

void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_requests);
  RUN_TEST(test_replies);
  return UNITY_END();
}
