#include "capabilities/line_reader.h"

namespace capabilities {

bool LineReader::feed(char c) {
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
  if (length_ < kMaxRequestLength) {
    buffer_[length_++] = c;
  } else {
    overflow_ = true;
  }
  return false;
}

}  // namespace capabilities
