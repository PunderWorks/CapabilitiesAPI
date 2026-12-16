#ifdef ARDUINO

#include "capabilities/arduino/stream_board.h"

#include <string.h>

namespace capabilities {

void StreamBoard::poll() {
  if (hereLength_ != 0 && millis() - hereAt_ >= hereDelay_) {
    stream_.write(here_, hereLength_);
    stream_.write('\n');
    hereLength_ = 0;
  }
  while (stream_.available() > 0) {
    if (reader_.feed(static_cast<char>(stream_.read()))) handle(reader_.line(), reader_.size());
  }
}

void StreamBoard::handle(const char* line, size_t size) {
  char out[kReplyBufferSize];
  for (uint8_t index = 0;; ++index) {
    Answer answer = board_.answer(line, size, index, out, sizeof(out));
    if (answer.rollCall && answer.length <= kMaxHereLength) {
      memcpy(here_, out, answer.length);
      hereLength_ = answer.length;
      hereAt_ = millis();
      hereDelay_ = static_cast<uint16_t>(random(0, 251));
    } else if (answer.length != 0) {
      stream_.write(out, answer.length);
      stream_.write('\n');
    }
    if (!answer.more || index == 255) break;
  }
}

}  // namespace capabilities

#endif  // ARDUINO
