#pragma once

// Collects characters from a serial link into lines.

#include <stddef.h>
#include <stdint.h>

#include "capabilities/protocol.h"

namespace capabilities {

// `MaxLength` is the longest line kept: kMaxRequestLength for a board,
// kMaxReplyLength for a client.
template <size_t MaxLength>
class BasicLineReader {
 public:
  BasicLineReader() : length_(0), overflow_(false), complete_(false) {}

  // Takes one character. Returns true when it ends a line, which line() and
  // size() then give until the next call. A line ends at `\r` or `\n`. An
  // empty line, and one over MaxLength characters, are dropped
  // (docs/serial.md: both sides ignore them).
  bool feed(char c) {
    if (complete_) {  // the line handed out last time is done with
      length_ = 0;
      complete_ = false;
    }
    if (c == '\r' || c == '\n') {
      bool keep = length_ > 0 && !overflow_;
      overflow_ = false;
      if (!keep) {
        length_ = 0;
        return false;
      }
      buffer_[length_] = '\0';
      complete_ = true;
      return true;
    }
    if (length_ < MaxLength) {
      buffer_[length_++] = c;
    } else {
      overflow_ = true;
    }
    return false;
  }

  const char* line() const { return buffer_; }
  size_t size() const { return length_; }

 private:
  char buffer_[MaxLength + 1];
  size_t length_;
  bool overflow_;
  bool complete_;  // the last feed() ended a line
};

// Request lines, as a board reads them.
typedef BasicLineReader<kMaxRequestLength> LineReader;
// Reply lines, as a client reads them.
typedef BasicLineReader<kMaxReplyLength> ReplyLineReader;

}  // namespace capabilities
