#pragma once

// Serves a Board on an Arduino Stream (a HardwareSerial, for example). Thin:
// it reads lines, sends what Board::answer() returns, and holds a roll-call
// HERE back for a random 0-250 ms (docs/serial.md#roll-call).

#ifdef ARDUINO

#include <Arduino.h>

#include "capabilities/board.h"
#include "capabilities/line_reader.h"

namespace capabilities {

class StreamBoard {
 public:
  StreamBoard(Board& board, Stream& stream) : board_(board), stream_(stream) {}

  // Call from loop(). Reads what has arrived and answers it.
  void poll();

 private:
  void handle(const char* line, size_t size);

  Board& board_;
  Stream& stream_;
  LineReader reader_;
  char here_[kMaxHereLength + 1];  // a HERE waiting for its delay
  size_t hereLength_ = 0;
  uint32_t hereAt_ = 0;  // millis() when it was queued
  uint16_t hereDelay_ = 0;
};

}  // namespace capabilities

#endif  // ARDUINO
