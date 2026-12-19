#include "capabilities/protocol.h"

namespace capabilities {

namespace {

const char* const kCapabilityNames[] = {"CAPS", "SERVO", "CMD",   "SYS",    "LIGHT",
                                        "AXIS", "TELEM", "PARAM", "WIFIAP"};
const char* const kVerbNames[] = {"WHO?",   "CAPS?", "LIST?",  "SET",     "SAVE", "RESET", "MOVE",
                                  "MOVES",  "HOME",  "RELAX",  "STOP",    "REBOOT", "MODES?",
                                  "POWER",  "BRIGHT", "COLOR", "MODE",    "REL",  "VEL",   "POLL?",
                                  "OPTS?",  "STATUS?", "ON",   "OFF"};
const char* const kReplyKindNames[] = {"HERE", "HDR", "DESC", "CAP",    "REC", "OK",  "ERR",
                                       "END",  "PREFIX", "ARG", "MODE", "VAL", "OPT", "STAT"};
const char* const kServoFieldNames[] = {"CLOSED", "OPEN", "SPEED", "ACCEL", "LABEL", "GROUP"};
const char* const kServoStateNames[] = {"idle", "moving", "held", "fault"};
const char* const kLightStateNames[] = {"off", "on", "fault"};
const char* const kAxisUnitNames[] = {"pct", "deg", "mm", "steps"};
const char* const kAxisStateNames[] = {"idle", "moving", "homing", "spinning",
                                       "held", "fault",  "unhomed"};
const char* const kMoveEasingNames[] = {"L", "I", "O", "IO", "B"};
const char* const kArgTypeNames[] = {"int", "bool", "enum", "rgb", "str"};
const char* const kTelemTypeNames[] = {"int", "dec", "bool", "str"};
const char* const kParamTypeNames[] = {"int", "bool", "enum", "str"};
const char* const kWifiApStateNames[] = {"off", "on"};
const char* const kErrorReasonNames[] = {"unknown", "syntax",   "index",   "range",     "managed",
                                         "readonly", "storage", "stopped", "interlock"};

template <size_t N>
const char* nameAt(const char* const (&names)[N], uint8_t index) {
  return index < N ? names[index] : "";
}

// The index of `name` in `names`, or N when it isn't there.
template <size_t N>
uint8_t indexOf(const char* const (&names)[N], Span name) {
  for (uint8_t i = 0; i < N; ++i) {
    if (name.equals(names[i])) return i;
  }
  return N;
}

template <typename Enum, size_t N>
bool lookup(const char* const (&names)[N], Span name, Enum& value) {
  uint8_t index = indexOf(names, name);
  if (index == N) return false;
  value = static_cast<Enum>(index);
  return true;
}

}  // namespace

const char* capabilityName(Capability capability) {
  return nameAt(kCapabilityNames, static_cast<uint8_t>(capability));
}

Capability capabilityFromName(Span name) {
  Capability capability = Capability::kOther;
  lookup(kCapabilityNames, name, capability);
  return capability;
}

const char* verbName(Verb verb) { return nameAt(kVerbNames, static_cast<uint8_t>(verb)); }

bool verbFromName(Span name, Verb& verb) { return lookup(kVerbNames, name, verb); }

const char* replyKindName(ReplyKind kind) {
  return nameAt(kReplyKindNames, static_cast<uint8_t>(kind));
}

bool replyKindFromName(Span name, ReplyKind& kind) { return lookup(kReplyKindNames, name, kind); }

const char* servoFieldName(ServoField field) {
  return nameAt(kServoFieldNames, static_cast<uint8_t>(field));
}

bool servoFieldFromName(Span name, ServoField& field) {
  return lookup(kServoFieldNames, name, field);
}

const char* servoStateName(ServoState state) {
  return nameAt(kServoStateNames, static_cast<uint8_t>(state));
}

ServoState servoStateFromName(Span name) {
  ServoState state = ServoState::kUnknown;
  lookup(kServoStateNames, name, state);
  return state;
}

const char* lightStateName(LightState state) {
  return nameAt(kLightStateNames, static_cast<uint8_t>(state));
}

LightState lightStateFromName(Span name) {
  LightState state = LightState::kUnknown;
  lookup(kLightStateNames, name, state);
  return state;
}

const char* axisUnitName(AxisUnit unit) {
  return nameAt(kAxisUnitNames, static_cast<uint8_t>(unit));
}

AxisUnit axisUnitFromName(Span name) {
  AxisUnit unit = AxisUnit::kUnknown;
  lookup(kAxisUnitNames, name, unit);
  return unit;
}

const char* axisStateName(AxisState state) {
  return nameAt(kAxisStateNames, static_cast<uint8_t>(state));
}

AxisState axisStateFromName(Span name) {
  AxisState state = AxisState::kUnknown;
  lookup(kAxisStateNames, name, state);
  return state;
}

const char* moveEasingName(MoveEasing easing) {
  return nameAt(kMoveEasingNames, static_cast<uint8_t>(easing));
}

bool moveEasingFromName(Span name, MoveEasing& easing) {
  return lookup(kMoveEasingNames, name, easing);
}

const char* argTypeName(ArgType type) {
  return nameAt(kArgTypeNames, static_cast<uint8_t>(type));
}

ArgType argTypeFromName(Span name) {
  ArgType type = ArgType::kUnknown;
  lookup(kArgTypeNames, name, type);
  return type;
}

const char* telemTypeName(TelemType type) {
  return nameAt(kTelemTypeNames, static_cast<uint8_t>(type));
}

TelemType telemTypeFromName(Span name) {
  TelemType type = TelemType::kUnknown;
  lookup(kTelemTypeNames, name, type);
  return type;
}

const char* paramTypeName(ParamType type) {
  return nameAt(kParamTypeNames, static_cast<uint8_t>(type));
}

ParamType paramTypeFromName(Span name) {
  ParamType type = ParamType::kUnknown;
  lookup(kParamTypeNames, name, type);
  return type;
}

const char* wifiApStateName(WifiApState state) {
  return nameAt(kWifiApStateNames, static_cast<uint8_t>(state));
}

WifiApState wifiApStateFromName(Span name) {
  WifiApState state = WifiApState::kUnknown;
  lookup(kWifiApStateNames, name, state);
  return state;
}

const char* errorReasonName(ErrorReason reason) {
  return nameAt(kErrorReasonNames, static_cast<uint8_t>(reason));
}

ErrorReason errorReasonFromName(Span name) {
  ErrorReason reason = ErrorReason::kOther;
  lookup(kErrorReasonNames, name, reason);
  return reason;
}

}  // namespace capabilities
