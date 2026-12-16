#pragma once

// Collects characters from a serial link into request lines.

#include <stddef.h>
#include <stdint.h>

#include "capabilities/protocol.h"

namespace capabilities {

class LineReader {
 public:
  LineReader() : length_(0), overflow_(false), complete_(false) {}

  // Takes one character. Returns true when it ends a line, which line() and
  // size() then give until the next call. A line ends at `\r` or `\n`. An
  // empty line, and one over kMaxRequestLength characters, are dropped
  // (docs/serial.md: a board ignores both).
  bool feed(char c);

  const char* line() const { return buffer_; }
  size_t size() const { return length_; }

 private:
  char buffer_[kRequestBufferSize];
  size_t length_;
  bool overflow_;
  bool complete_;  // the last feed() ended a line
};

}  // namespace capabilities
