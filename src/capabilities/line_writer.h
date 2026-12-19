#pragma once

// Builds one CAPI line in a caller's buffer: `CAPI`, then comma-separated
// fields, then the checksum and a NUL.

#include <stddef.h>
#include <stdint.h>

#include "capabilities/text.h"

namespace capabilities {

class LineWriter {
 public:
  // `maxLength` is the line limit, checksum included: kMaxRequestLength or
  // kMaxReplyLength. A request writer refuses `*` inside a text field.
  LineWriter(char* buffer, size_t bufferSize, size_t maxLength, bool request);

  // Appends `,` and the field. A field can't contain a comma.
  void field(Span text);
  void field(const char* text) { field(Span::of(text)); }
  // Appends `,` and free text that may contain commas: the last field of a
  // DESC line.
  void freeText(Span text);
  void number(uint32_t value);
  // A number, or an empty field when `present` is false.
  void optionalNumber(bool present, uint32_t value);
  // A signed 32-bit decimal integer (handles INT32_MIN without overflow).
  void signedNumber(int32_t value);
  void optionalSignedNumber(bool present, int32_t value);
  void hex(uint32_t value);
  // Writes ',' followed by 6 uppercase hex digits (RRGGBB); fails if > 0xFFFFFF.
  void rgb(uint32_t value);
  void optionalRgb(bool present, uint32_t value);
  // Appends characters to the current field, with no comma before them.
  void append(char c);

  // Marks the line invalid, for a caller that finds a bad value.
  void fail() { ok_ = false; }

  // Appends the checksum and a NUL. Returns the line's length, or 0 if
  // anything was invalid or didn't fit.
  size_t finish();

 private:
  void appendRaw(const char* text, size_t size);

  char* buffer_;
  size_t limit_;  // most characters before the checksum
  size_t length_;
  bool request_;
  bool ok_;
};

}  // namespace capabilities
