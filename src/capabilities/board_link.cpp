#include "capabilities/board_link.h"

#include <string.h>

namespace capabilities {

constexpr uint8_t BoardLink::kNoPath;
constexpr uint16_t BoardLink::kMaxRollCallDelayMs;

BoardLink::BoardLink(Board& board, BoardLinkSink& sink)
    : board_(board),
      sink_(sink),
      activePath_(kNoPath),
      hereLength_(0),
      hereOrigin_(0),
      hereAt_(0),
      hereDelay_(0),
      requestLength_(0),
      replyOrigin_(0),
      replying_(false),
      nextLine_(0),
      firstLength_(0),
      firstMore_(false) {
  here_[0] = '\0';
  request_[0] = '\0';
  first_[0] = '\0';
}

bool BoardLink::isCapi(const char* line, size_t size) {
  return line != nullptr && size >= 5 && memcmp(line, "CAPI,", 5) == 0;
}

bool BoardLink::isCapi(const char* line) {
  return line != nullptr && strncmp(line, "CAPI,", 5) == 0;
}

bool BoardLink::accepts(const Request& request, uint8_t origin) const {
  // A parse error sets verbName but not verb, so check WHO? by name.
  if (request.verbName.equals("WHO?")) return true;
  if (request.board.equals("*") && request.capability == Capability::kSys &&
      request.verb == Verb::kStop) {
    return true;
  }
  return activePath_ == kNoPath || activePath_ == sink_.pathOf(origin);
}

bool BoardLink::handle(const char* line, size_t size, uint8_t origin) {
  if (!isCapi(line, size)) return false;

  Request request = Request();
  RequestStatus status = board_.parse(line, size, request);
  if (status == RequestStatus::kIgnore || !accepts(request, origin)) return true;

  char out[kReplyBufferSize];
  Answer answer = board_.answer(line, size, 0, out, sizeof(out));

  if (answer.rollCall) {
    if (answer.length == 0 || answer.length > kMaxHereLength) return true;
    memcpy(here_, out, answer.length);
    hereLength_ = answer.length;
    hereOrigin_ = origin;
    hereAt_ = sink_.nowMs();
    uint16_t delay = sink_.rollCallDelay();
    hereDelay_ = delay > kMaxRollCallDelayMs ? kMaxRollCallDelayMs : delay;
    activePath_ = sink_.pathOf(origin);
    poll();
    return true;
  }

  // Nothing to say (such as a duplicate WHO? nonce): leave any reply alone.
  if (answer.length == 0 || size > kMaxRequestLength) return true;

  memcpy(request_, line, size);
  request_[size] = '\0';
  requestLength_ = size;
  replyOrigin_ = origin;
  memcpy(first_, out, answer.length);
  firstLength_ = answer.length;
  firstMore_ = answer.more;
  nextLine_ = 0;
  replying_ = true;
  poll();
  return true;
}

bool BoardLink::handle(const char* line, uint8_t origin) {
  if (line == nullptr) return false;
  return handle(line, strlen(line), origin);
}

void BoardLink::poll() {
  if (hereLength_ != 0 && static_cast<uint32_t>(sink_.nowMs() - hereAt_) >= hereDelay_ &&
      sink_.canSend(hereOrigin_)) {
    sink_.send(hereOrigin_, here_, hereLength_);
    hereLength_ = 0;
  }

  while (replying_ && sink_.canSend(replyOrigin_)) {
    if (nextLine_ == 0) {
      if (firstLength_ != 0) sink_.send(replyOrigin_, first_, firstLength_);
      if (!firstMore_) {
        replying_ = false;
        break;
      }
      nextLine_ = 1;
      continue;
    }

    char out[kReplyBufferSize];
    Answer answer = board_.answer(request_, requestLength_, nextLine_, out, sizeof(out));
    if (answer.length != 0) sink_.send(replyOrigin_, out, answer.length);
    if (!answer.more || nextLine_ == 255) {
      replying_ = false;
      break;
    }
    ++nextLine_;
  }
}

void BoardLink::pathLost(uint8_t path) {
  if (activePath_ == path) activePath_ = kNoPath;
  if (hereLength_ != 0 && sink_.pathOf(hereOrigin_) == path) hereLength_ = 0;
  if (replying_ && sink_.pathOf(replyOrigin_) == path) replying_ = false;
}

}  // namespace capabilities
