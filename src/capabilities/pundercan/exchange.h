#pragma once

// CAPI on CAN, through PunderCAN's punderworks.capi.Exchange helpers
// (docs/serial.md#can). Thin: the logic is in Board and CanClientPort.
//
// Header-only, and not included by CapabilitiesAPI.h: include it from a
// sketch that has PunderCAN in its dependencies. PunderCAN builds at C++14.

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <punder_can/capi_exchange.h>
#include <punder_can/node.h>

#include "capabilities/board.h"
#include "capabilities/can_client_port.h"
#include "capabilities/client.h"

namespace capabilities {

static_assert(punder_can::capi::kMaxRequest == kMaxRequestLength, "request limits differ");
static_assert(punder_can::capi::kMaxReply == kMaxReplyLength, "reply limits differ");
static_assert(punder_can::CapiExchangeClient::kSlots == CanClientPort::kSlots, "slot counts differ");

// Answers Exchange calls with a Board. Each call is answered at once, with no
// roll-call delay: on CAN the client asks each node in turn.
class PunderCanBoard {
 public:
  explicit PunderCanBoard(Board& board) : board_(board) {}

  // Call once at boot, before node.start(). False if the node has no room
  // for the handler.
  bool attach(punder_can::Node& node) { return server_.attach(node, &PunderCanBoard::handle, this); }

  const punder_can::CapiExchangeServer& server() const { return server_; }

 private:
  static void handle(void* ctx, uint8_t, const char* line, uint8_t index, char* reply,
                     uint8_t replyCap, uint8_t* replyLen, bool* more) {
    PunderCanBoard& self = *static_cast<PunderCanBoard*>(ctx);
    *replyLen = self.board_.answerLine(line, strlen(line), index, reply, replyCap, *more);
  }

  Board& board_;
  punder_can::CapiExchangeServer server_;
};

// A CapiClient port on CAN. Pass the lines the client sends on this port (from
// its ClientLink) to send(). Answers arrive while the node runs (onFrame and
// tick), and go to the client from there.
class PunderCanClientPort : private CanTransport {
 public:
  // `clock` gives the time in milliseconds, such as millis.
  typedef uint32_t (*Clock)();

  PunderCanClientPort(punder_can::Node& node, CapiClient& client, uint8_t port, Clock clock)
      : node_(node), clock_(clock), port_(client, port, *this) {
    for (uint8_t i = 0; i < CanClientPort::kSlots; ++i) {
      slots_[i].owner = this;
      slots_[i].slot = i;
    }
  }

  bool send(const char* line, size_t size) { return port_.send(line, size); }

  const CanClientPort& port() const { return port_; }
  const punder_can::CapiExchangeClient& exchange() const { return exchange_; }

 private:
  struct SlotContext {
    PunderCanClientPort* owner;
    uint8_t slot;
  };

  uint8_t nodeRows() const override { return node_.nodeCapacity(); }

  uint8_t onlineNode(uint8_t row) const override {
    const punder_can::NodeInfo& info = node_.nodeAt(row);
    return info.online ? info.id : 0;
  }

  bool call(uint8_t slot, uint8_t node, const char* line, uint8_t index) override {
    return exchange_.send(node_, node, line, index, CapiClient::kReplyTimeoutMs, &answered,
                          &slots_[slot]) != 0;
  }

  static void answered(void* ctx, punder_can::CallStatus status, const char* line, bool more) {
    SlotContext& context = *static_cast<SlotContext*>(ctx);
    CanClientPort& port = context.owner->port_;
    if (status == punder_can::CallStatus::kOk) {
      port.answered(context.slot, line, strlen(line), more, context.owner->clock_());
    } else {
      port.failed(context.slot);
    }
  }

  punder_can::Node& node_;
  Clock clock_;
  punder_can::CapiExchangeClient exchange_;
  SlotContext slots_[CanClientPort::kSlots];
  CanClientPort port_;
};

}  // namespace capabilities
