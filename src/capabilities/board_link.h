#pragma once

// Portable multi-path paced responder for Board (docs/serial.md#envelope,
// docs/serial.md#roll-call).
//
// Carries CAPI request lines from one or more transports (such as USB serial
// and a WCB mesh) to a Board, and sends reply lines back on the path each
// request arrived on:
//   - A roll call (WHO?) is accepted from any path. The Board answers each
//     nonce once, and the path whose copy arrived first becomes the active
//     path.
//   - Every other request is accepted only from the active path (or any path
//     before the first roll call), so a late copy on another path cannot undo
//     a newer write.
//   - A roll-call HERE is held back for sink.rollCallDelay() ms (clamped to
//     0-250 ms).
//   - Multi-line replies are paced by sink.canSend() and rebuilt on demand
//     with Board::answer(), keeping only the request and line 0 buffered.
//   - pathLost() clears the active path and drops any pending HERE or
//     in-flight reply on that path.

#include <stddef.h>
#include <stdint.h>

#include "capabilities/board.h"

namespace capabilities {

class BoardLinkSink {
 public:
  virtual uint32_t nowMs() = 0;
  // True when the link to `origin` can accept one more reply line now.
  virtual bool canSend(uint8_t origin) = 0;
  // Sends one reply line, without its terminator.
  virtual void send(uint8_t origin, const char* line, size_t size) = 0;
  // The roll-call delay in ms (clamped to BoardLink::kMaxRollCallDelayMs).
  virtual uint16_t rollCallDelay() = 0;
  // Maps an origin id to a non-zero path id (0 is BoardLink::kNoPath).
  // The default treats origin 0 as serial (path 1) and all others as mesh
  // (path 2).
  virtual uint8_t pathOf(uint8_t origin) const { return origin == 0 ? 1 : 2; }

 protected:
  ~BoardLinkSink() {}
};

class BoardLink {
 public:
  static constexpr uint8_t kNoPath = 0;
  static constexpr uint16_t kMaxRollCallDelayMs = 250;

  BoardLink(Board& board, BoardLinkSink& sink);

  // True for a line starting with "CAPI,".
  static bool isCapi(const char* line, size_t size);
  static bool isCapi(const char* line);

  // True if a parsed request from `origin` should be handled on the current
  // active path. WHO? is always accepted so a new roll call can switch paths.
  bool accepts(const Request& request, uint8_t origin) const;

  // Handles `line` if it starts with "CAPI,". Returns true when the line was
  // a CAPI frame (even if ignored or addressed to another board) so callers
  // skip normal command dispatch.
  bool handle(const char* line, size_t size, uint8_t origin);
  bool handle(const char* line, uint8_t origin);

  // Flushes any due roll-call HERE reply or paced multi-line reply lines.
  void poll();

  // Forgets `path` if active and cancels any pending HERE or in-flight reply
  // on that path.
  void pathLost(uint8_t path);

  uint8_t activePath() const { return activePath_; }
  bool herePending() const { return hereLength_ != 0; }
  bool replying() const { return replying_; }

 private:
  Board& board_;
  BoardLinkSink& sink_;
  uint8_t activePath_;

  char here_[kMaxHereLength + 1];
  size_t hereLength_;
  uint8_t hereOrigin_;
  uint32_t hereAt_;
  uint16_t hereDelay_;

  char request_[kRequestBufferSize];
  size_t requestLength_;
  uint8_t replyOrigin_;
  bool replying_;
  uint8_t nextLine_;
  char first_[kReplyBufferSize];
  size_t firstLength_;
  bool firstMore_;
};

}  // namespace capabilities
