#pragma once

// Text helpers for CAPI lines: spans into a line buffer, a field splitter,
// number parsing and the character rules of docs/model.md and docs/serial.md.

#include <stddef.h>
#include <stdint.h>

namespace capabilities {

// A run of characters inside a line buffer, not NUL-terminated. A parsed line
// points into the caller's buffer, so the buffer must outlive the spans.
struct Span {
  const char* data;
  uint8_t size;

  // A span over a NUL-terminated string. Longer than 255 characters is cut
  // to 255, which no valid field reaches.
  static Span of(const char* text);
  static Span of(const char* text, size_t size);

  bool empty() const { return size == 0; }
  bool equals(const char* text) const;
  bool equals(Span other) const;
  bool contains(char c) const;
};

// Splits a line body on commas. "a,,b," has four fields: "a", "", "b", "".
class FieldReader {
 public:
  FieldReader(const char* data, size_t size);

  // The next field, or false when there are none left.
  bool next(Span& field);

  // Everything not read yet as one field, commas included: the text of a DESC
  // line. False when there is nothing left to read.
  bool rest(Span& field);

  // Reads and counts the fields that are left.
  uint8_t skipRemaining();

 private:
  const char* pos_;
  const char* end_;
  bool done_;
};

enum class NumberStatus : uint8_t { kOk, kSyntax, kRange };

// A decimal integer as the spec writes it: digits only, no sign, no leading
// zero (except "0" itself). kRange when it is a valid number above `max`.
NumberStatus parseDecimal(Span text, uint32_t max, uint32_t& value);

// A signed 32-bit decimal integer: optional leading '-', never '+' or '-0',
// no leading zeros except "0". kRange when outside [min, max].
NumberStatus parseSignedDecimal(Span text, int32_t min, int32_t max, int32_t& value);

// 1 to 8 uppercase hex digits, as legacy_mask is written.
bool parseHex(Span text, uint32_t& value);

// Exactly 6 uppercase hex digits (RRGGBB), returning 0x000000..0xFFFFFF.
bool parseRgb(Span text, uint32_t& value);

bool isPrintable(const char* text, size_t size);

// Board id: 1-6 characters, A-Z0-9.
bool isValidBoardId(Span text);
// Roll-call nonce: 1-4 characters, A-Z0-9.
bool isValidNonce(Span text);
// Capability name: 1-8 characters, A-Z0-9.
bool isValidCapabilityName(Span text);
// Servo channel: 1-6 characters, A-Za-z0-9.
bool isValidChannel(Span text);
// Servo label: 0-24 printable characters, none of , ; = @ *.
bool isValidLabel(Span text);
// Servo group: 0-28 characters of A-Za-z0-9, space, _ and -, with single
// slashes between parts (none at either end).
bool isValidGroup(Span text);
// Free text in a field: `min`-`max` printable characters, no comma.
bool isValidText(Span text, uint8_t min, uint8_t max);
// A firmware date: YYYY-MM-DD, month 01-12, day 01-31.
bool isValidDate(Span text);
// Servo flags: letters A-Z, each at most once.
bool isValidFlags(Span text);

// A command prefix: 1-16 printable characters, no comma or space.
bool isValidPrefix(Span text);

// A key or argument name: 1-16 characters of A-Za-z0-9, _ and -.
bool isValidKey(Span text);

}  // namespace capabilities
