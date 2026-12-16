#include "capabilities/can_client_port.h"

#include <string.h>

#include "capabilities/reply.h"

namespace capabilities {

constexpr uint8_t CanClientPort::kSlots;
constexpr uint8_t CanClientPort::kQueue;
constexpr uint8_t CanClientPort::kRoutes;

namespace {

// The board field of a CAPI line, or false if the line doesn't have one.
bool boardField(const char* line, size_t size, Span& board) {
  FieldReader fields(line, size);
  Span prefix;
  return fields.next(prefix) && prefix.equals("CAPI") && fields.next(board) && !board.empty();
}

}  // namespace

CanClientPort::CanClientPort(CapiClient& client, uint8_t port, CanTransport& transport)
    : client_(client), port_(port), transport_(transport), queued_(0), routeCount_(0), nextRoute_(0) {
  for (uint8_t i = 0; i < kSlots; ++i) calls_[i].used = false;
}

uint8_t CanClientPort::nodeFor(Span id) const {
  for (uint8_t i = 0; i < routeCount_; ++i) {
    if (id.equals(routes_[i].id)) return routes_[i].node;
  }
  return 0;
}

uint8_t CanClientPort::inFlight() const {
  uint8_t count = 0;
  for (uint8_t i = 0; i < kSlots; ++i) count += calls_[i].used ? 1 : 0;
  return count;
}

bool CanClientPort::send(const char* line, size_t size) {
  Span board;
  if (size > kMaxRequestLength || !boardField(line, size, board)) return false;
  if (queued_ == kQueue) return false;
  Pending& pending = queue_[queued_];
  memcpy(pending.line, line, size);
  pending.line[size] = '\0';
  pending.node = board.equals("*") ? 0 : nodeFor(board);
  pending.broadcast = pending.node == 0;
  pending.cursor = 0;
  ++queued_;
  pump();
  return true;
}

void CanClientPort::pump() {
  while (queued_ > 0) {
    uint8_t slot = kSlots;
    for (uint8_t i = 0; i < kSlots; ++i) {
      if (!calls_[i].used) {
        slot = i;
        break;
      }
    }
    if (slot == kSlots) return;

    Pending& head = queue_[0];
    if (!head.broadcast) {
      start(slot, head.node, head.line);
      pop();
      continue;
    }
    uint8_t rows = transport_.nodeRows();
    uint8_t node = 0;
    while (head.cursor < rows && node == 0) node = transport_.onlineNode(head.cursor++);
    if (node != 0) start(slot, node, head.line);
    if (head.cursor >= rows) pop();
  }
}

void CanClientPort::start(uint8_t slot, uint8_t node, const char* line) {
  Call& call = calls_[slot];
  call.used = true;
  call.node = node;
  call.index = 0;
  strcpy(call.line, line);
  if (!transport_.call(slot, node, call.line, 0)) call.used = false;
}

void CanClientPort::pop() {
  for (uint8_t i = 1; i < queued_; ++i) queue_[i - 1] = queue_[i];
  --queued_;
}

void CanClientPort::finish(uint8_t slot) {
  calls_[slot].used = false;
  pump();
}

void CanClientPort::failed(uint8_t slot) {
  if (slot >= kSlots || !calls_[slot].used) return;
  finish(slot);
}

void CanClientPort::answered(uint8_t slot, const char* line, size_t size, bool more,
                             uint32_t nowMs) {
  if (slot >= kSlots || !calls_[slot].used) return;
  Call& call = calls_[slot];
  if (size == 0) {
    finish(slot);  // no reply
    return;
  }
  learn(call.node, line, size);
  // The client may send again from here: this slot stays taken until the
  // reply's last line, so the next page can't lose it.
  client_.receive(port_, line, size, nowMs);
  if (more && call.index < kAllItems - 1) {
    ++call.index;
    if (transport_.call(slot, call.node, call.line, call.index)) return;
  }
  finish(slot);
}

void CanClientPort::learn(uint8_t node, const char* line, size_t size) {
  Reply reply;
  if (!parseReply(line, size, reply) || !isValidBoardId(reply.board)) return;
  for (uint8_t i = 0; i < routeCount_; ++i) {
    if (reply.board.equals(routes_[i].id)) {
      routes_[i].node = node;
      return;
    }
  }
  uint8_t index;
  if (routeCount_ < kRoutes) {
    index = routeCount_++;
  } else {
    index = nextRoute_;
    nextRoute_ = static_cast<uint8_t>((nextRoute_ + 1) % kRoutes);
  }
  Route& route = routes_[index];
  memcpy(route.id, reply.board.data, reply.board.size);
  route.id[reply.board.size] = '\0';
  route.node = node;
}

}  // namespace capabilities
