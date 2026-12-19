#pragma once

// Protocol constants and the names that appear on the wire (docs/model.md,
// docs/serial.md).

#include <stddef.h>
#include <stdint.h>

#include "capabilities/text.h"

namespace capabilities {

// The protocol version this library reads and writes.
constexpr uint8_t kProtocolVersion = 1;

// Line limits, checksum included, terminator not.
constexpr size_t kMaxRequestLength = 63;
constexpr size_t kMaxReplyLength = 179;
// The longest HERE line any board can send (docs/serial.md, worst-case
// lengths), so a board can hold one back for its roll-call delay.
constexpr size_t kMaxHereLength = 108;
// Buffer sizes that hold a line at its limit plus a NUL.
constexpr size_t kRequestBufferSize = kMaxRequestLength + 1;
constexpr size_t kReplyBufferSize = kMaxReplyLength + 1;

// Field limits.
constexpr uint8_t kMaxBoardIdLength = 6;
constexpr uint8_t kMaxNonceLength = 4;
constexpr uint8_t kMaxCapabilityNameLength = 8;
constexpr uint8_t kMaxNameLength = 24;
constexpr uint8_t kMaxBoardTypeLength = 16;
constexpr uint8_t kMaxFirmwareLength = 32;
constexpr uint8_t kMaxDescriptionLength = 128;
constexpr uint8_t kMaxChannelLength = 6;
constexpr uint8_t kMaxGroupLength = 28;
constexpr uint8_t kMaxLabelLength = 24;
constexpr uint8_t kMaxCommandLength = 63;
constexpr uint8_t kMaxPrefixLength = 16;
// The most command prefixes a board declares.
constexpr uint8_t kMaxPrefixes = 16;
constexpr uint8_t kMaxKeyLength = 16;
constexpr uint8_t kMaxArgDefaultLength = 24;
constexpr uint8_t kMaxArgDetailLength = 48;
constexpr uint8_t kMaxTelemUnitLength = 8;
constexpr uint8_t kMaxTelemValueLength = 24;
constexpr uint8_t kMaxParamValueLength = 16;
constexpr uint8_t kMaxWifiApSsidLength = 32;
constexpr uint8_t kMaxWifiApIpLength = 39;
constexpr uint8_t kMaxIndex = 254;
// The index of a request that names every item (`*`).
constexpr uint8_t kAllItems = 255;

// The capability field of a line. kCaps is the roll call and discovery.
enum class Capability : uint8_t {
  kCaps,
  kServo,
  kCmd,
  kSys,
  kLight,
  kAxis,
  kTelem,
  kParam,
  kWifiAp,
  kOther
};

// Bits for the capabilities a board answers requests for.
constexpr uint8_t kServoCapability = 1 << 0;
constexpr uint8_t kCmdCapability = 1 << 1;
constexpr uint8_t kSysCapability = 1 << 2;
constexpr uint8_t kLightCapability = 1 << 3;
constexpr uint8_t kAxisCapability = 1 << 4;
constexpr uint8_t kTelemCapability = 1 << 5;
constexpr uint8_t kParamCapability = 1 << 6;
constexpr uint8_t kWifiApCapability = 1 << 7;

enum class Verb : uint8_t {
  kWho,
  kCapsQuery,
  kList,
  kSet,
  kSave,
  kReset,
  kMove,
  kMoves,
  kHome,
  kRelax,
  kStop,
  kReboot,
  kModes,
  kPower,
  kBright,
  kColor,
  kMode,
  kRel,
  kVel,
  kPoll,
  kOpts,
  kStatus,
  kOn,
  kOff
};

enum class ReplyKind : uint8_t {
  kHere,
  kHeader,
  kDescription,
  kCapability,
  kRecord,
  kOk,
  kError,
  kEnd,
  kPrefix,
  kArg,
  kMode,
  kVal,
  kOpt,
  kStat,
};

enum class ServoField : uint8_t { kClosed, kOpen, kSpeed, kAccel, kLabel, kGroup };

enum class ServoState : uint8_t { kIdle, kMoving, kHeld, kFault, kUnknown };

// State of a LIGHT zone. kUnknown is a state this library doesn't know.
enum class LightState : uint8_t { kOff, kOn, kFault, kUnknown };

// Position/move unit of an AXIS. kUnknown is a unit this library doesn't know.
enum class AxisUnit : uint8_t { kPercent, kDegrees, kMillimeters, kSteps, kUnknown };

// State of an AXIS. kUnknown is a state this library doesn't know.
enum class AxisState : uint8_t {
  kIdle,
  kMoving,
  kHoming,
  kSpinning,
  kHeld,
  kFault,
  kUnhomed,
  kUnknown
};

// Easing curve for MOVE and MOVES. kLinear is the default (0).
enum class MoveEasing : uint8_t { kLinear, kEaseIn, kEaseOut, kEaseInOut, kBounceOut };

// Parameter type for CMD,ARG. kUnknown is a type this library doesn't know.
enum class ArgType : uint8_t { kInt, kBool, kEnum, kRgb, kStr, kUnknown };

// Value type hint for TELEM,REC. kUnknown is a type this library doesn't know.
enum class TelemType : uint8_t { kInt, kDec, kBool, kStr, kUnknown };

// Parameter type for PARAM,REC. kUnknown is a type this library doesn't know.
enum class ParamType : uint8_t { kInt, kBool, kEnum, kStr, kUnknown };

// State of a board's Wi-Fi access point (WIFIAP v2).
enum class WifiApState : uint8_t { kOff, kOn, kUnknown };

// kOther is a reason this library doesn't know, read from a newer board.
enum class ErrorReason : uint8_t {
  kUnknown,
  kSyntax,
  kIndex,
  kRange,
  kManaged,
  kReadonly,
  kStorage,
  kStopped,
  kInterlock,
  kOther
};

// Names on the wire. Each *Name function returns "" for a value with no name
// (such as kOther), and each *FromName returns false for a name it doesn't know.
const char* capabilityName(Capability capability);
Capability capabilityFromName(Span name);  // kOther when unknown

const char* verbName(Verb verb);
bool verbFromName(Span name, Verb& verb);

const char* replyKindName(ReplyKind kind);
bool replyKindFromName(Span name, ReplyKind& kind);

const char* servoFieldName(ServoField field);
bool servoFieldFromName(Span name, ServoField& field);

const char* servoStateName(ServoState state);
ServoState servoStateFromName(Span name);  // kUnknown when unknown

const char* lightStateName(LightState state);
LightState lightStateFromName(Span name);  // kUnknown when unknown

const char* axisUnitName(AxisUnit unit);
AxisUnit axisUnitFromName(Span name);  // kUnknown when unknown

const char* axisStateName(AxisState state);
AxisState axisStateFromName(Span name);  // kUnknown when unknown

const char* moveEasingName(MoveEasing easing);
bool moveEasingFromName(Span name, MoveEasing& easing);

const char* argTypeName(ArgType type);
ArgType argTypeFromName(Span name);  // kUnknown when unknown

const char* telemTypeName(TelemType type);
TelemType telemTypeFromName(Span name);  // kUnknown when unknown

const char* paramTypeName(ParamType type);
ParamType paramTypeFromName(Span name);  // kUnknown when unknown

const char* wifiApStateName(WifiApState state);
WifiApState wifiApStateFromName(Span name);  // kUnknown when unknown

const char* errorReasonName(ErrorReason reason);
ErrorReason errorReasonFromName(Span name);  // kOther when unknown

}  // namespace capabilities
