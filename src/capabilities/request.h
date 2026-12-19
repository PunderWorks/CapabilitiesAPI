#pragma once

// Requests: the lines a client sends and a board reads (docs/serial.md).

#include <stddef.h>
#include <stdint.h>

#include "capabilities/protocol.h"
#include "capabilities/text.h"

namespace capabilities {

enum class MoveUnit : uint8_t { kMicroseconds, kPercent };

// One request. Spans point into the line it was parsed from.
struct Request {
  Span board;  // the board id, or "*"
  // The capability as named on the line. For WHO? and CAPS?, which have no
  // capability field, it is "CAPS": the capability their replies use.
  Span capabilityName;
  Capability capability;
  Span verbName;  // the verb as received, echoed in OK and ERR
  Verb verb;

  Span nonce;  // WHO?

  bool hasIndex;  // LIST? with an index, and every request that needs one
  uint8_t index;  // 0-254, or kAllItems for `*`

  ServoField field;  // SET
  // SET CLOSED, OPEN, SPEED and ACCEL; the MOVE target. False only for an
  // empty ACCEL, which means the board's default.
  bool hasValue;
  uint16_t value;
  Span text;  // SET LABEL and GROUP

  uint32_t mask;      // MOVES: non-zero bitmask, bit i = servo index i
  MoveUnit unit;      // MOVE, MOVES
  bool hasMs;
  uint16_t ms;
  MoveEasing easing;  // MOVE, MOVES (default kLinear)

  uint32_t color;     // LIGHT,COLOR: 0x000000..0xFFFFFF
  bool randomMode;    // LIGHT,MODE,<n>,R

  int32_t target;     // AXIS MOVE/REL target or delta; VEL speed (-100..100)
  bool hasSpeed;      // AXIS MOVE/REL optional speed
  uint8_t speed;      // AXIS MOVE/REL speed (0..100)

  ErrorReason reason;  // when parsing gives RequestStatus::kError
};

enum class RequestStatus : uint8_t {
  kIgnore,  // not for this board, or not a valid CAPI line: send nothing
  kOk,      // a request to carry out
  kError,   // addressed to this board but can't be carried out: answer ERR
};

// Reads one request line, without its terminator, as the board `boardId`
// that answers requests for the capabilities in `capabilities` (a mask of
// kServoCapability and kCmdCapability). On kError, the request's
// capabilityName, verbName, hasIndex, index and reason say what to put in the
// ERR reply. The line must outlive `request`.
RequestStatus parseRequest(const char* line, size_t size, const char* boardId,
                           uint8_t capabilities, Request& request);

// Writes `request` as a line with its checksum, NUL-terminated, into
// `buffer`. Returns its length, or 0 if a field is invalid or the line
// doesn't fit in kMaxRequestLength or the buffer.
size_t formatRequest(const Request& request, char* buffer, size_t bufferSize);

}  // namespace capabilities
