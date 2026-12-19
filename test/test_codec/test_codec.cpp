// Requests and replies beyond the shared vectors: the worst-case lengths in
// docs/serial.md, formatting refusals, and parser edges.

#include <string.h>
#include <unity.h>

#include "capabilities/checksum.h"
#include "capabilities/reply.h"
#include "capabilities/request.h"

using namespace capabilities;

namespace {

const uint8_t kAll = kServoCapability | kCmdCapability;

Span S(const char* text) { return Span::of(text); }

// A run of `count` copies of `c`, valid for the duration of the test.
Span repeat(char c, uint8_t count) {
  static char buffers[8][256];
  static int next = 0;
  char* buffer = buffers[next++ % 8];
  memset(buffer, c, count);
  buffer[count] = '\0';
  return Span::of(buffer, count);
}

RequestStatus parse(const char* line, Request& request, uint8_t capabilities = kAll) {
  return parseRequest(line, strlen(line), "BOARDA", capabilities, request);
}

// Appends a checksum to `body`.
const char* sign(const char* body) {
  static char line[256];
  size_t length = strlen(body);
  memcpy(line, body, length);
  writeChecksum(body, length, line + length);
  line[length + 3] = '\0';
  return line;
}

Request servoRequest(Verb verb) {
  Request request = Request();
  request.board = S("BOARDA");
  request.capability = Capability::kServo;
  request.verb = verb;
  return request;
}

Reply baseReply(Capability capability, ReplyKind kind) {
  Reply reply = Reply();
  reply.board = S("BOARDA");
  reply.capability = capability;
  reply.kind = kind;
  return reply;
}

BoardInfo longestInfo() {
  BoardInfo info = BoardInfo();
  info.protocol = 255;
  info.boardType = repeat('T', kMaxBoardTypeLength);
  info.firmware = repeat('F', kMaxFirmwareLength);
  info.firmwareDate = S("2026-12-01");
  info.hasConfigRev = true;
  info.configRev = 65535;
  info.dirty = true;
  info.name = repeat('N', kMaxNameLength);
  return info;
}

// docs/serial.md "Worst-case lengths": every field at its limit, the longest
// board id, and the checksum.
void test_worst_case_lengths(void) {
  char line[kReplyBufferSize];

  Request group = servoRequest(Verb::kSet);
  group.hasIndex = true;
  group.index = 254;
  group.field = ServoField::kGroup;
  group.text = repeat('G', kMaxGroupLength);
  TEST_ASSERT_EQUAL(63, formatRequest(group, line, sizeof(line)));

  Request label = group;
  label.field = ServoField::kLabel;
  label.text = repeat('L', kMaxLabelLength);
  TEST_ASSERT_EQUAL(59, formatRequest(label, line, sizeof(line)));

  Request move = servoRequest(Verb::kMove);
  move.hasIndex = true;
  move.index = 254;
  move.hasValue = true;
  move.value = 65535;
  move.hasMs = true;
  move.ms = 65535;
  move.easing = MoveEasing::kEaseInOut;
  TEST_ASSERT_EQUAL(44, formatRequest(move, line, sizeof(line)));

  Request moves = servoRequest(Verb::kMoves);
  moves.mask = 0xFFFFFFFF;
  moves.hasValue = true;
  moves.value = 65535;
  moves.hasMs = true;
  moves.ms = 65535;
  moves.easing = MoveEasing::kEaseInOut;
  TEST_ASSERT_EQUAL(50, formatRequest(moves, line, sizeof(line)));
  moves.unit = MoveUnit::kPercent;
  moves.value = 100;
  TEST_ASSERT_EQUAL(49, formatRequest(moves, line, sizeof(line)));

  Reply here = baseReply(Capability::kCaps, ReplyKind::kHere);
  here.nonce = S("ABCD");
  here.info = longestInfo();
  TEST_ASSERT_EQUAL(kMaxHereLength, formatReply(here, line, sizeof(line)));

  Reply header = baseReply(Capability::kCaps, ReplyKind::kHeader);
  header.info = longestInfo();
  TEST_ASSERT_EQUAL(121, formatReply(header, line, sizeof(line)));

  Reply servo = baseReply(Capability::kServo, ReplyKind::kRecord);
  ServoRecord& s = servo.servo;
  s.index = 254;
  s.channel = repeat('C', kMaxChannelLength);
  s.group = repeat('G', kMaxGroupLength);
  s.legacyMask = 0xFFFFFFFF;
  s.flags = S("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
  s.closedUs = s.openUs = s.speedMs = 65535;
  s.hasAccel = true;
  s.accel = 255;
  s.state = ServoState::kMoving;
  s.label = repeat('L', kMaxLabelLength);
  TEST_ASSERT_EQUAL(154, formatReply(servo, line, sizeof(line)));

  Reply command = baseReply(Capability::kCmd, ReplyKind::kRecord);
  command.command.index = 254;
  command.command.hasDuration = true;
  command.command.durationMs = 65535;
  command.command.command = repeat('C', kMaxCommandLength);
  TEST_ASSERT_EQUAL(96, formatReply(command, line, sizeof(line)));
  command.command.group = repeat('G', kMaxGroupLength);
  command.command.flags = S("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
  TEST_ASSERT_EQUAL(152, formatReply(command, line, sizeof(line)));

  Reply arg = baseReply(Capability::kCmd, ReplyKind::kArg);
  arg.arg.commandIndex = 254;
  arg.arg.argIndex = 254;
  arg.arg.name = repeat('N', kMaxKeyLength);
  arg.arg.type = ArgType::kEnum;
  arg.arg.flags = S("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
  arg.arg.hasMin = true;
  arg.arg.min = static_cast<int32_t>(-2147483647L - 1L);
  arg.arg.hasMax = true;
  arg.arg.max = 2147483647L;
  arg.arg.defaultValue = repeat('D', kMaxArgDefaultLength);
  arg.arg.detail = repeat('E', kMaxArgDetailLength);
  TEST_ASSERT_EQUAL(176, formatReply(arg, line, sizeof(line)));

  Reply description = baseReply(Capability::kCmd, ReplyKind::kDescription);
  description.hasIndex = true;
  description.index = 254;
  description.text = repeat('D', kMaxDescriptionLength);
  TEST_ASSERT_EQUAL(156, formatReply(description, line, sizeof(line)));

  Reply prefix = baseReply(Capability::kCaps, ReplyKind::kPrefix);
  prefix.text = repeat('P', kMaxPrefixLength);
  prefix.flags = S("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
  TEST_ASSERT_EQUAL(70, formatReply(prefix, line, sizeof(line)));

  Request color = Request();
  color.board = S("BOARDA");
  color.capability = Capability::kLight;
  color.verb = Verb::kColor;
  color.hasIndex = true;
  color.index = 254;
  color.color = 0xFFFFFF;
  TEST_ASSERT_EQUAL(37, formatRequest(color, line, sizeof(line)));

  Reply light = baseReply(Capability::kLight, ReplyKind::kRecord);
  light.light.index = 254;
  light.light.group = repeat('G', kMaxGroupLength);
  light.light.flags = S("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
  light.light.state = LightState::kFault;
  light.light.hasBrightness = true;
  light.light.brightness = 100;
  light.light.hasColor = true;
  light.light.color = 0xFFFFFF;
  light.light.hasMode = true;
  light.light.mode = 254;
  light.light.modeCount = 254;
  light.light.label = repeat('L', kMaxLabelLength);
  TEST_ASSERT_EQUAL(134, formatReply(light, line, sizeof(line)));

  Reply lightMode = baseReply(Capability::kLight, ReplyKind::kMode);
  lightMode.lightMode.zoneIndex = 254;
  lightMode.lightMode.modeIndex = 254;
  lightMode.lightMode.label = repeat('M', kMaxLabelLength);
  TEST_ASSERT_EQUAL(58, formatReply(lightMode, line, sizeof(line)));

  Request axisMove = Request();
  axisMove.board = S("BOARDA");
  axisMove.capability = Capability::kAxis;
  axisMove.verb = Verb::kMove;
  axisMove.hasIndex = true;
  axisMove.index = 254;
  axisMove.target = static_cast<int32_t>(-2147483647L - 1L);
  axisMove.hasSpeed = true;
  axisMove.speed = 100;
  TEST_ASSERT_EQUAL(44, formatRequest(axisMove, line, sizeof(line)));

  Reply axis = baseReply(Capability::kAxis, ReplyKind::kRecord);
  axis.axis.index = 254;
  axis.axis.group = repeat('G', kMaxGroupLength);
  axis.axis.flags = S("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
  axis.axis.unit = AxisUnit::kSteps;
  axis.axis.min = static_cast<int32_t>(-2147483647L - 1L);
  axis.axis.max = static_cast<int32_t>(-2147483647L);
  axis.axis.hasPos = true;
  axis.axis.pos = static_cast<int32_t>(-2147483647L - 1L);
  axis.axis.state = AxisState::kSpinning;
  axis.axis.label = repeat('L', kMaxLabelLength);
  TEST_ASSERT_EQUAL(159, formatReply(axis, line, sizeof(line)));

  Reply telem = baseReply(Capability::kTelem, ReplyKind::kRecord);
  telem.telem.index = 254;
  telem.telem.group = repeat('G', kMaxGroupLength);
  telem.telem.key = repeat('K', kMaxKeyLength);
  telem.telem.type = TelemType::kBool;
  telem.telem.unit = repeat('U', kMaxTelemUnitLength);
  telem.telem.flags = S("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
  telem.telem.value = repeat('V', kMaxTelemValueLength);
  telem.telem.label = repeat('L', kMaxLabelLength);
  TEST_ASSERT_EQUAL(165, formatReply(telem, line, sizeof(line)));

  Reply telemVal = baseReply(Capability::kTelem, ReplyKind::kVal);
  telemVal.telemVal.index = 254;
  telemVal.telemVal.flags = S("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
  telemVal.telemVal.value = repeat('V', kMaxTelemValueLength);
  TEST_ASSERT_EQUAL(80, formatReply(telemVal, line, sizeof(line)));

  Request paramSet = Request();
  paramSet.board = S("BOARDA");
  paramSet.capability = Capability::kParam;
  paramSet.verb = Verb::kSet;
  paramSet.hasIndex = true;
  paramSet.index = 254;
  paramSet.text = repeat('V', kMaxParamValueLength);
  TEST_ASSERT_EQUAL(45, formatRequest(paramSet, line, sizeof(line)));

  Reply param = baseReply(Capability::kParam, ReplyKind::kRecord);
  param.param.index = 254;
  param.param.group = repeat('G', kMaxGroupLength);
  param.param.key = repeat('K', kMaxKeyLength);
  param.param.type = ParamType::kEnum;
  param.param.flags = S("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
  param.param.hasMin = true;
  param.param.min = static_cast<int32_t>(-2147483647L - 1L);
  param.param.hasMax = true;
  param.param.max = static_cast<int32_t>(-2147483647L);
  param.param.optCount = 254;
  param.param.value = repeat('V', kMaxParamValueLength);
  param.param.label = repeat('L', kMaxLabelLength);
  TEST_ASSERT_EQUAL(176, formatReply(param, line, sizeof(line)));

  Reply paramOpt = baseReply(Capability::kParam, ReplyKind::kOpt);
  paramOpt.paramOpt.paramIndex = 254;
  paramOpt.paramOpt.optionIndex = 254;
  paramOpt.paramOpt.value = repeat('V', kMaxParamValueLength);
  TEST_ASSERT_EQUAL(49, formatReply(paramOpt, line, sizeof(line)));

  Request wifiStatus = Request();
  wifiStatus.board = S("BOARDA");
  wifiStatus.capability = Capability::kWifiAp;
  wifiStatus.verb = Verb::kStatus;
  TEST_ASSERT_EQUAL(29, formatRequest(wifiStatus, line, sizeof(line)));

  Reply wifiStat = baseReply(Capability::kWifiAp, ReplyKind::kStat);
  wifiStat.wifiAp.state = WifiApState::kOff;
  wifiStat.wifiAp.ssid = repeat('S', kMaxWifiApSsidLength);
  wifiStat.wifiAp.ip = repeat('9', kMaxWifiApIpLength);
  TEST_ASSERT_EQUAL(103, formatReply(wifiStat, line, sizeof(line)));
  // Too long, with a space, lowercase flag, or not on CAPS: not written.
  prefix.flags = S("i");
  TEST_ASSERT_EQUAL(0, formatReply(prefix, line, sizeof(line)));
  prefix.flags = Span();
  prefix.text = repeat('P', kMaxPrefixLength + 1);
  TEST_ASSERT_EQUAL(0, formatReply(prefix, line, sizeof(line)));
  prefix.text = S("BD :");
  TEST_ASSERT_EQUAL(0, formatReply(prefix, line, sizeof(line)));
  Reply servoPrefix = baseReply(Capability::kServo, ReplyKind::kPrefix);
  servoPrefix.text = S("BD:");
  TEST_ASSERT_EQUAL(0, formatReply(servoPrefix, line, sizeof(line)));
}

void test_request_edges(void) {
  Request r;
  // Fields after the known ones are ignored.
  TEST_ASSERT_EQUAL(RequestStatus::kOk, parse("CAPI,BOARDA,SERVO,HOME,later", r));
  // Nothing after the board id.
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA", r));
  TEST_ASSERT_EQUAL(ErrorReason::kUnknown, r.reason);
  // A capability with no verb.
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO", r));
  TEST_ASSERT_EQUAL(ErrorReason::kSyntax, r.reason);
  // A capability this board doesn't answer.
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,LIST?", r, kCmdCapability));
  TEST_ASSERT_EQUAL(ErrorReason::kUnknown, r.reason);
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,CMD,LIST?", r, kServoCapability));
  // CMD has only LIST?, and SERVO has no CAPS? verb.
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,CMD,SET,1", r));
  TEST_ASSERT_EQUAL(ErrorReason::kUnknown, r.reason);
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,CAPS?", r));
  // An empty LIST? index means none; CMD takes one too.
  TEST_ASSERT_EQUAL(RequestStatus::kOk, parse("CAPI,BOARDA,SERVO,LIST?,", r));
  TEST_ASSERT_FALSE(r.hasIndex);
  TEST_ASSERT_EQUAL(RequestStatus::kOk, parse("CAPI,BOARDA,CMD,LIST?,4", r));
  TEST_ASSERT_EQUAL(4, r.index);
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,CMD,LIST?,*", r));
  TEST_ASSERT_EQUAL(ErrorReason::kSyntax, r.reason);
  // Missing pieces of SET, RESET and MOVE.
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,SET", r));
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,SET,1", r));
  TEST_ASSERT_EQUAL(ErrorReason::kSyntax, r.reason);
  const char* missingValue[] = {"CLOSED", "ACCEL", "LABEL", "GROUP"};
  for (const char* field : missingValue) {
    char line[64] = "CAPI,BOARDA,SERVO,SET,1,";
    strcat(line, field);
    TEST_ASSERT_EQUAL_MESSAGE(RequestStatus::kError, parse(line, r), field);
    TEST_ASSERT_EQUAL_MESSAGE(ErrorReason::kSyntax, r.reason, field);
  }
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,SET,1,ACCEL,256", r));
  TEST_ASSERT_EQUAL(ErrorReason::kRange, r.reason);
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,RESET", r));
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,MOVE,1,", r));
  TEST_ASSERT_EQUAL(ErrorReason::kSyntax, r.reason);
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,MOVE,1,%", r));
  TEST_ASSERT_EQUAL(ErrorReason::kSyntax, r.reason);
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,MOVE,1,70000", r));
  TEST_ASSERT_EQUAL(ErrorReason::kRange, r.reason);
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,MOVE,1,50%,x", r));
  TEST_ASSERT_EQUAL(ErrorReason::kSyntax, r.reason);
  // An empty ms counts as none, and empty/explicit L easing defaults to linear.
  TEST_ASSERT_EQUAL(RequestStatus::kOk, parse("CAPI,BOARDA,SERVO,MOVE,1,50%,", r));
  TEST_ASSERT_FALSE(r.hasMs);
  TEST_ASSERT_EQUAL(MoveEasing::kLinear, r.easing);
  TEST_ASSERT_EQUAL(RequestStatus::kOk, parse("CAPI,BOARDA,SERVO,MOVE,1,50%,,", r));
  TEST_ASSERT_FALSE(r.hasMs);
  TEST_ASSERT_EQUAL(MoveEasing::kLinear, r.easing);
  TEST_ASSERT_EQUAL(RequestStatus::kOk, parse("CAPI,BOARDA,SERVO,MOVE,1,50%,300,L,extra", r));
  TEST_ASSERT_EQUAL(MoveEasing::kLinear, r.easing);
  TEST_ASSERT_EQUAL(RequestStatus::kOk, parse("CAPI,BOARDA,SERVO,MOVES,0F,50%", r));
  TEST_ASSERT_EQUAL_HEX32(0x0F, r.mask);
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,MOVES", r));
  TEST_ASSERT_EQUAL(ErrorReason::kSyntax, r.reason);
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,MOVES,,50%", r));
  TEST_ASSERT_EQUAL(ErrorReason::kSyntax, r.reason);
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,SERVO,MOVES,0000,50%", r));
  TEST_ASSERT_EQUAL(ErrorReason::kRange, r.reason);
  TEST_ASSERT_EQUAL(RequestStatus::kError, parse("CAPI,BOARDA,CMD,MOVES,1,50%", r));
  TEST_ASSERT_EQUAL(ErrorReason::kUnknown, r.reason);
  // Not CAPI, empty, or unprintable.
  TEST_ASSERT_EQUAL(RequestStatus::kIgnore, parse("CAPX,BOARDA,CAPS?", r));
  TEST_ASSERT_EQUAL(RequestStatus::kIgnore, parse("CAPI", r));
  TEST_ASSERT_EQUAL(RequestStatus::kIgnore, parse("CAPI,", r));
  TEST_ASSERT_EQUAL(RequestStatus::kIgnore, parse("CAPI,BOARDA,CAPS?\t", r));
  TEST_ASSERT_EQUAL(RequestStatus::kOk, parse(sign("CAPI,BOARDA,SERVO,RELAX,*"), r));
  TEST_ASSERT_EQUAL(kAllItems, r.index);
}

void test_format_request_refusals(void) {
  char line[kRequestBufferSize];
  Request r = servoRequest(Verb::kHome);
  r.board = S("board");
  TEST_ASSERT_EQUAL(0, formatRequest(r, line, sizeof(line)));
  r.board = S("*");
  TEST_ASSERT_EQUAL(0, formatRequest(r, line, sizeof(line)));  // `*` is only for WHO?
  r.verb = Verb::kWho;
  r.nonce = S("toolong");
  TEST_ASSERT_EQUAL(0, formatRequest(r, line, sizeof(line)));
  r.nonce = S("7");
  TEST_ASSERT_EQUAL(13 + 3, formatRequest(r, line, sizeof(line)));

  Request caps = servoRequest(Verb::kCapsQuery);
  TEST_ASSERT_EQUAL(17 + 3, formatRequest(caps, line, sizeof(line)));
  Request other = servoRequest(Verb::kList);
  other.capability = Capability::kOther;
  TEST_ASSERT_EQUAL(0, formatRequest(other, line, sizeof(line)));

  Request relax = servoRequest(Verb::kRelax);
  TEST_ASSERT_EQUAL(0, formatRequest(relax, line, sizeof(line)));  // needs an index
  relax.hasIndex = true;
  relax.index = kAllItems;
  TEST_ASSERT_NOT_EQUAL(0, formatRequest(relax, line, sizeof(line)));
  Request list = servoRequest(Verb::kList);
  list.hasIndex = true;
  list.index = kAllItems;  // `*` only for RESET and RELAX
  TEST_ASSERT_EQUAL(0, formatRequest(list, line, sizeof(line)));
  list.index = kMaxIndex;
  TEST_ASSERT_NOT_EQUAL(0, formatRequest(list, line, sizeof(line)));

  Request set = servoRequest(Verb::kSet);
  set.hasIndex = true;
  set.index = 1;
  set.field = ServoField::kLabel;
  set.text = S("Door=Left");
  TEST_ASSERT_EQUAL(0, formatRequest(set, line, sizeof(line)));
  set.field = ServoField::kGroup;
  set.text = S("Body//Doors");
  TEST_ASSERT_EQUAL(0, formatRequest(set, line, sizeof(line)));
  set.field = ServoField::kAccel;
  set.hasValue = true;
  set.value = 256;
  TEST_ASSERT_EQUAL(0, formatRequest(set, line, sizeof(line)));
  set.field = ServoField::kClosed;
  set.hasValue = false;
  TEST_ASSERT_EQUAL(0, formatRequest(set, line, sizeof(line)));

  Request move = servoRequest(Verb::kMove);
  move.hasIndex = true;
  move.index = 1;
  TEST_ASSERT_EQUAL(0, formatRequest(move, line, sizeof(line)));  // no target
  move.hasValue = true;
  move.unit = MoveUnit::kPercent;
  move.value = 101;
  TEST_ASSERT_EQUAL(0, formatRequest(move, line, sizeof(line)));
  move.value = 50;
  move.easing = static_cast<MoveEasing>(99);
  TEST_ASSERT_EQUAL(0, formatRequest(move, line, sizeof(line)));

  Request moves = servoRequest(Verb::kMoves);
  moves.hasValue = true;
  moves.unit = MoveUnit::kPercent;
  moves.value = 50;
  TEST_ASSERT_EQUAL(0, formatRequest(moves, line, sizeof(line)));  // mask 0
  moves.mask = 0x5;
  moves.hasIndex = true;
  TEST_ASSERT_EQUAL(0, formatRequest(moves, line, sizeof(line)));  // index disallowed
  moves.hasIndex = false;
  moves.value = 101;
  TEST_ASSERT_EQUAL(0, formatRequest(moves, line, sizeof(line)));  // percent > 100
  moves.hasValue = false;
  TEST_ASSERT_EQUAL(0, formatRequest(moves, line, sizeof(line)));  // no target

  Request sys = Request();
  sys.board = S("*");
  sys.capability = Capability::kSys;
  sys.verb = Verb::kStop;
  TEST_ASSERT_NOT_EQUAL(0, formatRequest(sys, line, sizeof(line)));
  sys.verb = Verb::kReboot;
  TEST_ASSERT_EQUAL(0, formatRequest(sys, line, sizeof(line)));  // broadcast only for STOP
  sys.board = S("BOARDA");
  sys.hasIndex = true;
  TEST_ASSERT_EQUAL(0, formatRequest(sys, line, sizeof(line)));  // SYS takes no index
  sys.hasIndex = false;
  TEST_ASSERT_NOT_EQUAL(0, formatRequest(sys, line, sizeof(line)));
  sys.verb = Verb::kHome;
  TEST_ASSERT_EQUAL(0, formatRequest(sys, line, sizeof(line)));  // invalid SYS verb

  Request light = Request();
  light.board = S("BOARDA");
  light.capability = Capability::kLight;
  light.verb = Verb::kHome;
  TEST_ASSERT_EQUAL(0, formatRequest(light, line, sizeof(line)));  // invalid LIGHT verb
  light.verb = Verb::kBright;
  light.hasIndex = true;
  light.index = kAllItems;
  light.hasValue = true;
  light.value = 101;
  TEST_ASSERT_EQUAL(0, formatRequest(light, line, sizeof(line)));  // > 100
  light.verb = Verb::kColor;
  light.color = 0x01000000;
  TEST_ASSERT_EQUAL(0, formatRequest(light, line, sizeof(line)));  // > 0xFFFFFF
  light.verb = Verb::kPower;
  light.value = 2;
  TEST_ASSERT_EQUAL(0, formatRequest(light, line, sizeof(line)));  // > 1
  light.verb = Verb::kMode;
  light.index = 0;
  light.hasValue = false;
  TEST_ASSERT_EQUAL(0, formatRequest(light, line, sizeof(line)));  // missing mode

  Request axis = Request();
  axis.board = S("BOARDA");
  axis.capability = Capability::kAxis;
  axis.verb = Verb::kPower;
  TEST_ASSERT_EQUAL(0, formatRequest(axis, line, sizeof(line)));  // invalid AXIS verb
  axis.verb = Verb::kMove;
  axis.hasIndex = true;
  axis.index = 0;
  axis.hasSpeed = true;
  axis.speed = 101;
  TEST_ASSERT_EQUAL(0, formatRequest(axis, line, sizeof(line)));  // speed > 100
  axis.verb = Verb::kRel;
  TEST_ASSERT_EQUAL(0, formatRequest(axis, line, sizeof(line)));  // speed > 100
  axis.verb = Verb::kVel;
  axis.target = 101;
  TEST_ASSERT_EQUAL(0, formatRequest(axis, line, sizeof(line)));  // vel > 100
  axis.target = -101;
  TEST_ASSERT_EQUAL(0, formatRequest(axis, line, sizeof(line)));  // vel < -100
  axis.verb = Verb::kHome;
  axis.hasIndex = false;
  TEST_ASSERT_EQUAL(0, formatRequest(axis, line, sizeof(line)));  // AXIS,HOME needs index or *
  axis.hasIndex = true;
  axis.index = kAllItems;
  TEST_ASSERT_NOT_EQUAL(0, formatRequest(axis, line, sizeof(line)));
  axis.verb = Verb::kStop;
  TEST_ASSERT_NOT_EQUAL(0, formatRequest(axis, line, sizeof(line)));

  Request telem = Request();
  telem.board = S("BOARDA");
  telem.capability = Capability::kTelem;
  telem.verb = Verb::kSet;
  TEST_ASSERT_EQUAL(0, formatRequest(telem, line, sizeof(line)));
  telem.verb = Verb::kPoll;
  TEST_ASSERT_NOT_EQUAL(0, formatRequest(telem, line, sizeof(line)));

  Request param = Request();
  param.board = S("BOARDA");
  param.capability = Capability::kParam;
  param.verb = Verb::kPoll;
  TEST_ASSERT_EQUAL(0, formatRequest(param, line, sizeof(line)));
  param.verb = Verb::kSet;
  param.hasIndex = true;
  param.index = 0;
  param.text = S("bad*val");
  TEST_ASSERT_EQUAL(0, formatRequest(param, line, sizeof(line)));
  param.text = repeat('V', kMaxParamValueLength + 1);
  TEST_ASSERT_EQUAL(0, formatRequest(param, line, sizeof(line)));

  Request wifi = Request();
  wifi.board = S("BOARDA");
  wifi.capability = Capability::kWifiAp;
  wifi.verb = Verb::kList;
  TEST_ASSERT_EQUAL(0, formatRequest(wifi, line, sizeof(line)));
  wifi.verb = Verb::kOn;
  wifi.hasIndex = true;
  TEST_ASSERT_EQUAL(0, formatRequest(wifi, line, sizeof(line)));
  wifi.hasIndex = false;
  TEST_ASSERT_NOT_EQUAL(0, formatRequest(wifi, line, sizeof(line)));
  wifi.board = S("*");
  TEST_ASSERT_EQUAL(0, formatRequest(wifi, line, sizeof(line)));
}

bool parseLine(const char* body, Reply& reply) {
  const char* line = sign(body);
  return parseReply(line, strlen(line), reply);
}

void test_reply_edges(void) {
  Reply r;
  // HERE, HDR and CAP belong to CAPS; REC to SERVO and CMD.
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,SERVO,HERE,7,1,A,1,,", r));
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,SERVO,HDR,1,T,1,,,0,A", r));
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,CMD,CAP,SERVO,1", r));
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,CAPS,REC,0", r));
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,LASER,END", r));
  TEST_ASSERT_FALSE(parseLine("CAPI,board,CAPS,END", r));
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,CAPS", r));
  TEST_ASSERT_FALSE(parseLine("CAPX,BOARDA,CAPS,END", r));
  // Malformed fields.
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,CAPS,HDR,1,T,1,,,2,A", r));  // dirty
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,CAPS,HDR,0,T,1,,,0,A", r));  // protocol
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,CAPS,HERE,7,1,A,1,,x", r));  // config_rev
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,CAPS,CAP,SERVO,1,255", r));  // count
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,SERVO,REC,0,M0,,ff,,1,2,3,,idle,", r));  // mask
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,SERVO,REC,0,M0,,0,,1,2,3,,,", r));  // state
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,SERVO,OK,SET,x", r));
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,SERVO,OK,SET", r));
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,SERVO,ERR,SET,1,", r));
  TEST_ASSERT_FALSE(parseLine("CAPI,BOARDA,CMD,DESC,x,text", r));
  // A DESC of 129 characters is too long.
  char desc[200] = "CAPI,BOARDA,CAPS,DESC,";
  strcat(desc, repeat('D', 129).data);
  TEST_ASSERT_FALSE(parseLine(desc, r));
  // An empty board description.
  TEST_ASSERT_TRUE(parseLine("CAPI,BOARDA,CAPS,DESC", r));
  TEST_ASSERT_TRUE(r.text.empty());
  // An error reason from a newer board is kept as written.
  TEST_ASSERT_TRUE(parseLine("CAPI,BOARDA,SERVO,ERR,MOVE,-,busy", r));
  TEST_ASSERT_EQUAL(ErrorReason::kOther, r.reason);
  TEST_ASSERT_TRUE(r.reasonName.equals("busy"));
  char line[kReplyBufferSize];
  TEST_ASSERT_EQUAL_STRING_LEN("CAPI,BOARDA,SERVO,ERR,MOVE,-,busy*", line,
                               formatReply(r, line, sizeof(line)) - 2);
  // Too long, or unprintable.
  char longLine[200] = "CAPI,BOARDA,CAPS,DESC,";
  strcat(longLine, repeat('D', 160).data);
  TEST_ASSERT_FALSE(parseReply(longLine, strlen(longLine), r));
  TEST_ASSERT_FALSE(parseReply("CAPI,BOARDA,CAPS,END\x01*00", 24, r));
}

void test_format_reply_refusals(void) {
  char line[kReplyBufferSize];
  Reply r = baseReply(Capability::kCaps, ReplyKind::kEnd);
  r.board = S("");
  TEST_ASSERT_EQUAL(0, formatReply(r, line, sizeof(line)));
  r.board = S("BOARDA");
  r.capability = Capability::kOther;  // no name to write
  TEST_ASSERT_EQUAL(0, formatReply(r, line, sizeof(line)));
  r.capabilityName = S("LASER");  // a board echoing an unknown capability
  TEST_ASSERT_NOT_EQUAL(0, formatReply(r, line, sizeof(line)));

  Reply here = baseReply(Capability::kServo, ReplyKind::kHere);
  here.nonce = S("7");
  here.info = longestInfo();
  TEST_ASSERT_EQUAL(0, formatReply(here, line, sizeof(line)));  // HERE is CAPS's
  here.capability = Capability::kCaps;
  here.info.firmwareDate = S("Dec 1");
  TEST_ASSERT_EQUAL(0, formatReply(here, line, sizeof(line)));
  here.info.firmwareDate = S("");
  here.info.name = S("");
  TEST_ASSERT_EQUAL(0, formatReply(here, line, sizeof(line)));

  Reply header = baseReply(Capability::kCaps, ReplyKind::kHeader);
  header.info = longestInfo();
  header.info.protocol = 0;
  TEST_ASSERT_EQUAL(0, formatReply(header, line, sizeof(line)));

  Reply cap = baseReply(Capability::kCaps, ReplyKind::kCapability);
  cap.entry.name = S("servo");
  cap.entry.version = 1;
  TEST_ASSERT_EQUAL(0, formatReply(cap, line, sizeof(line)));
  cap.entry.name = S("SERVO");
  cap.entry.hasCount = true;
  cap.entry.count = 255;
  TEST_ASSERT_EQUAL(0, formatReply(cap, line, sizeof(line)));

  Reply desc = baseReply(Capability::kCmd, ReplyKind::kDescription);
  desc.text = S("no index");
  TEST_ASSERT_EQUAL(0, formatReply(desc, line, sizeof(line)));

  Reply servo = baseReply(Capability::kServo, ReplyKind::kRecord);
  servo.servo.channel = S("M0");
  servo.servo.state = ServoState::kUnknown;
  TEST_ASSERT_EQUAL(0, formatReply(servo, line, sizeof(line)));
  servo.servo.state = ServoState::kIdle;
  TEST_ASSERT_NOT_EQUAL(0, formatReply(servo, line, sizeof(line)));
  servo.servo.label = S("A=B");
  TEST_ASSERT_EQUAL(0, formatReply(servo, line, sizeof(line)));

  Reply rec = baseReply(Capability::kCaps, ReplyKind::kRecord);
  TEST_ASSERT_EQUAL(0, formatReply(rec, line, sizeof(line)));
  Reply command = baseReply(Capability::kCmd, ReplyKind::kRecord);
  command.command.command = S("");
  TEST_ASSERT_EQUAL(0, formatReply(command, line, sizeof(line)));
  Reply arg = baseReply(Capability::kCmd, ReplyKind::kArg);
  arg.arg.name = S("x");
  arg.arg.type = ArgType::kUnknown;
  TEST_ASSERT_EQUAL(0, formatReply(arg, line, sizeof(line)));
  arg.capability = Capability::kCaps;
  arg.arg.type = ArgType::kInt;
  TEST_ASSERT_EQUAL(0, formatReply(arg, line, sizeof(line)));
  Reply light = baseReply(Capability::kLight, ReplyKind::kRecord);
  light.light.state = LightState::kUnknown;
  TEST_ASSERT_EQUAL(0, formatReply(light, line, sizeof(line)));
  Reply mode = baseReply(Capability::kLight, ReplyKind::kMode);
  mode.lightMode.label = S("");
  TEST_ASSERT_EQUAL(0, formatReply(mode, line, sizeof(line)));
  Reply axis = baseReply(Capability::kAxis, ReplyKind::kRecord);
  axis.axis.unit = AxisUnit::kUnknown;
  axis.axis.state = AxisState::kIdle;
  TEST_ASSERT_EQUAL(0, formatReply(axis, line, sizeof(line)));
  axis.axis.unit = AxisUnit::kDegrees;
  axis.axis.min = 10;
  axis.axis.max = 0;
  TEST_ASSERT_EQUAL(0, formatReply(axis, line, sizeof(line)));
  axis.axis.min = 0;
  axis.axis.max = 10;
  axis.axis.state = AxisState::kUnknown;
  TEST_ASSERT_EQUAL(0, formatReply(axis, line, sizeof(line)));
  Reply telem = baseReply(Capability::kTelem, ReplyKind::kRecord);
  telem.telem.key = S("k");
  telem.telem.type = TelemType::kUnknown;
  TEST_ASSERT_EQUAL(0, formatReply(telem, line, sizeof(line)));
  Reply param = baseReply(Capability::kParam, ReplyKind::kRecord);
  param.param.key = S("k");
  param.param.type = ParamType::kUnknown;
  TEST_ASSERT_EQUAL(0, formatReply(param, line, sizeof(line)));
  param.param.type = ParamType::kInt;
  param.param.hasMin = true;
  param.param.min = 10;
  param.param.hasMax = true;
  param.param.max = 5;
  TEST_ASSERT_EQUAL(0, formatReply(param, line, sizeof(line)));
  Reply opt = baseReply(Capability::kParam, ReplyKind::kOpt);
  opt.paramOpt.value = S("");
  TEST_ASSERT_EQUAL(0, formatReply(opt, line, sizeof(line)));
  Reply stat = baseReply(Capability::kWifiAp, ReplyKind::kStat);
  stat.wifiAp.state = WifiApState::kUnknown;
  TEST_ASSERT_EQUAL(0, formatReply(stat, line, sizeof(line)));
  stat.wifiAp.state = WifiApState::kOn;
  stat.wifiAp.ssid = repeat('S', kMaxWifiApSsidLength + 1);
  TEST_ASSERT_EQUAL(0, formatReply(stat, line, sizeof(line)));

  Reply err = baseReply(Capability::kServo, ReplyKind::kError);
  err.verb = S("MOVE");
  err.reason = ErrorReason::kOther;  // with no reason name
  TEST_ASSERT_EQUAL(0, formatReply(err, line, sizeof(line)));
  Reply ok = baseReply(Capability::kServo, ReplyKind::kOk);
  ok.verb = S("RESET");
  ok.hasIndex = true;
  ok.index = kAllItems;  // `*` is echoed as `-`
  TEST_ASSERT_EQUAL_STRING_LEN("CAPI,BOARDA,SERVO,OK,RESET,-*", line,
                               formatReply(ok, line, sizeof(line)) - 2);
}

}  // namespace

void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_worst_case_lengths);
  RUN_TEST(test_request_edges);
  RUN_TEST(test_format_request_refusals);
  RUN_TEST(test_reply_edges);
  RUN_TEST(test_format_reply_refusals);
  return UNITY_END();
}
