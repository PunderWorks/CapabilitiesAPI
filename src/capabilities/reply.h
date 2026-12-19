#pragma once

// Replies: the lines a board sends and a client reads (docs/serial.md).

#include <stddef.h>
#include <stdint.h>

#include "capabilities/protocol.h"
#include "capabilities/text.h"

namespace capabilities {

// A board's description, from HERE (protocol, name, firmware, firmwareDate,
// configRev) and HDR (all of it).
struct BoardInfo {
  uint8_t protocol;
  Span boardType;
  Span firmware;
  Span firmwareDate;  // YYYY-MM-DD, or empty when the board doesn't know
  bool hasConfigRev;
  uint16_t configRev;
  bool dirty;
  Span name;
};

struct ServoRecord {
  uint8_t index;
  Span channel;
  Span group;
  uint32_t legacyMask;
  Span flags;
  uint16_t closedUs;
  uint16_t openUs;
  uint16_t speedMs;
  bool hasAccel;
  uint8_t accel;
  ServoState state;
  Span label;
};

struct CommandRecord {
  uint8_t index;
  bool hasDuration;
  uint16_t durationMs;
  Span command;
  Span group;  // optional category path, same rules as servo group
  Span flags;  // optional uppercase letters (A admin, D destructive, T template)
};

// One parameter descriptor for a template command, from a CMD,ARG line.
struct CommandArgRecord {
  uint8_t commandIndex;
  uint8_t argIndex;
  Span name;
  ArgType type;
  Span flags;  // optional uppercase letters (O optional)
  bool hasMin;
  int32_t min;
  bool hasMax;
  int32_t max;
  Span defaultValue;
  Span detail;  // '|'-separated choices for enum, unit for int
};

// One lighting zone, from a LIGHT,REC line.
struct LightRecord {
  uint8_t index;
  Span group;
  Span flags;  // P power, B brightness, C color, M modes, R random
  LightState state;
  bool hasBrightness;
  uint8_t brightness;  // 0-100
  bool hasColor;
  uint32_t color;  // 0x000000..0xFFFFFF
  bool hasMode;
  uint8_t mode;
  uint8_t modeCount;
  Span label;
};

// One named mode of a lighting zone, from a LIGHT,MODE line.
struct LightModeRecord {
  uint8_t zoneIndex;
  uint8_t modeIndex;
  Span label;
};

// One non-servo actuator axis, from an AXIS,REC line.
struct AxisRecord {
  uint8_t index;
  Span group;
  Span flags;  // H homeable, R rel, V vel, W wraps, M managed
  AxisUnit unit;
  int32_t min;
  int32_t max;
  bool hasPos;
  int32_t pos;
  AxisState state;
  Span label;
};

// One read-only live telemetry channel, from a TELEM,REC line.
struct TelemRecord {
  uint8_t index;
  Span group;
  Span key;
  TelemType type;
  Span unit;
  Span flags;  // F fault, W warning
  Span value;
  Span label;
};

// Compact live reading of a telemetry channel, from a TELEM,VAL line.
struct TelemValRecord {
  uint8_t index;
  Span flags;
  Span value;
};

// One typed remote configuration parameter, from a PARAM,REC line.
struct ParamRecord {
  uint8_t index;
  Span group;
  Span key;
  ParamType type;
  Span flags;  // R readonly, A admin/expert, B reboot required
  bool hasMin;
  int32_t min;
  bool hasMax;
  int32_t max;
  uint8_t optCount;
  Span value;
  Span label;
};

// One allowed value for an enum parameter, from a PARAM,OPT line.
struct ParamOptionRecord {
  uint8_t paramIndex;
  uint8_t optionIndex;
  Span value;
};

// Runtime Wi-Fi AP status, from a WIFIAP,STAT line.
struct WifiApStatus {
  WifiApState state;
  Span ssid;
  Span ip;
};

// One capability a board supports, from a CAP line.
struct CapabilityEntry {
  Span name;
  uint8_t version;
  bool hasCount;
  uint8_t count;
};

// One reply line. Spans point into the line it was parsed from. Which fields
// hold something depends on `kind` (and, for REC, on `capability`).
struct Reply {
  Span board;
  // The capability as named on the line. When formatting, an empty name is
  // taken from `capability`; a board sets it to echo an unknown capability in
  // an ERR.
  Span capabilityName;
  Capability capability;
  ReplyKind kind;

  Span nonce;      // HERE
  BoardInfo info;  // HERE, HDR

  CapabilityEntry entry;  // CAP

  bool hasIndex;  // DESC of an item; OK and ERR for a request that named one
  uint8_t index;
  Span text;   // DESC; PREFIX: the prefix
  Span flags;  // PREFIX: optional flags (I case-insensitive, W whole-word)

  ServoRecord servo;      // REC of SERVO
  CommandRecord command;  // REC of CMD
  CommandArgRecord arg;   // ARG of CMD
  LightRecord light;      // REC of LIGHT
  LightModeRecord lightMode;  // MODE of LIGHT
  AxisRecord axis;        // REC of AXIS
  TelemRecord telem;      // REC of TELEM
  TelemValRecord telemVal;  // VAL of TELEM
  ParamRecord param;      // REC of PARAM
  ParamOptionRecord paramOpt;  // OPT of PARAM
  WifiApStatus wifiAp;    // STAT of WIFIAP

  Span verb;           // OK, ERR: the request's verb, as it was received
  ErrorReason reason;  // ERR
  Span reasonName;     // ERR: the reason as written, for one this library doesn't know

  // Fields after the ones this protocol version defines, which a reader
  // ignores (docs/model.md#versions).
  uint8_t extraFields;
};

// Reads one reply line, without its terminator. False means the client
// ignores it: it isn't a CAPI reply, its checksum is missing or wrong, it
// names a capability or kind this library doesn't know, or a field is
// malformed. The line must outlive `reply`.
bool parseReply(const char* line, size_t size, Reply& reply);

// Writes `reply` as a line with its checksum, NUL-terminated, into `buffer`.
// Returns its length, or 0 if a field is invalid or the line doesn't fit in
// kMaxReplyLength or the buffer. `extraFields` is not written.
size_t formatReply(const Reply& reply, char* buffer, size_t bufferSize);

}  // namespace capabilities
