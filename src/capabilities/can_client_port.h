#pragma once

// A CapiClient port on CAN (docs/serial.md#can). On CAN, every request goes
// to one node, and a reply of several lines is read one line per call. This
// class does the routing and the paging, with no CAN library in sight:
//
// - A line for `*` (a roll call), or for a board whose node isn't known yet,
//   goes to every online node in the node table, one call each. A node whose
//   board has another id answers with an empty line, which counts as silence.
// - A line for a known board goes to its node. The port learns which node
//   holds which board id from the reply lines it passes on.
// - A reply line with `more` set is followed by a call for the next index, in
//   the same slot, after the line has gone to the client.
//
// Calls wait in a queue while every slot is busy. A CanTransport makes the
// calls; pundercan/exchange.h has one built on PunderCAN.

#include <stddef.h>
#include <stdint.h>

#include "capabilities/client.h"
#include "capabilities/protocol.h"
#include "capabilities/text.h"

namespace capabilities {

// The CAN side of a CanClientPort.
class CanTransport {
 public:
  // The rows of the node table.
  virtual uint8_t nodeRows() const = 0;
  // The node ID at `row` if that node is online, else 0.
  virtual uint8_t onlineNode(uint8_t row) const = 0;
  // Sends `line` (NUL-terminated) to `node`, asking for reply line `index`.
  // The answer, or its failure, comes back through CanClientPort::answered()
  // or failed() with the same slot, exactly once. Returns false, with no
  // answer to come, if the call couldn't be sent.
  virtual bool call(uint8_t slot, uint8_t node, const char* line, uint8_t index) = 0;

 protected:
  ~CanTransport() {}
};

class CanClientPort {
 public:
  // Calls in flight at once: PunderCAN's CapiExchangeClient::kSlots.
  static constexpr uint8_t kSlots = 8;
  // Lines waiting for a slot.
  static constexpr uint8_t kQueue = 8;
  // Board ids whose node is remembered.
  static constexpr uint8_t kRoutes = 32;

  // `port` is the CAN port's number in `client`.
  CanClientPort(CapiClient& client, uint8_t port, CanTransport& transport);

  // A line the client sends on the CAN port (from its ClientLink). False if
  // it isn't a request line or the queue is full.
  bool send(const char* line, size_t size);

  // The answer to a call: one reply line, empty for no reply.
  void answered(uint8_t slot, const char* line, size_t size, bool more, uint32_t nowMs);
  // A call got no answer (timed out or cancelled).
  void failed(uint8_t slot);

  // The node that answered last for this board id, or 0.
  uint8_t nodeFor(Span id) const;
  uint8_t inFlight() const;
  uint8_t queued() const { return queued_; }

 private:
  struct Call {
    bool used;
    uint8_t node;
    uint8_t index;
    char line[kRequestBufferSize];
  };

  struct Pending {
    bool broadcast;
    uint8_t node;    // when not broadcast
    uint8_t cursor;  // the next node-table row, when broadcast
    char line[kRequestBufferSize];
  };

  struct Route {
    char id[kMaxBoardIdLength + 1];
    uint8_t node;
  };

  void pump();
  void start(uint8_t slot, uint8_t node, const char* line);
  void finish(uint8_t slot);
  void learn(uint8_t node, const char* line, size_t size);
  void pop();

  CapiClient& client_;
  uint8_t port_;
  CanTransport& transport_;
  Call calls_[kSlots];
  Pending queue_[kQueue];
  uint8_t queued_;
  Route routes_[kRoutes];
  uint8_t routeCount_;
  uint8_t nextRoute_;  // the entry to reuse when the table is full
};

}  // namespace capabilities
