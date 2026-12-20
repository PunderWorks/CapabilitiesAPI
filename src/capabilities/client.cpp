#include "capabilities/client.h"

#include <string.h>

namespace capabilities {

namespace {

const uint32_t kNonceValues = 36UL * 36 * 36 * 36;  // 1-4 characters of A-Z0-9

// Copies `text` into `out`, which holds `capacity` characters plus a NUL.
// Text that doesn't fit is cut.
void copyText(char* out, size_t capacity, Span text) {
  size_t size = text.size < capacity ? text.size : capacity;
  if (size) memcpy(out, text.data, size);
  out[size] = '\0';
}

template <size_t N>
void copyText(char (&out)[N], Span text) {
  copyText(out, N - 1, text);
}

bool isLastLine(ReplyKind kind) {
  return kind == ReplyKind::kEnd || kind == ReplyKind::kOk || kind == ReplyKind::kError;
}

}  // namespace

constexpr uint32_t CapiClient::kReplyTimeoutMs;
constexpr uint32_t CapiClient::kRoundMs;
constexpr uint8_t CapiClient::kRounds;

CapiClient::CapiClient(KnownBoard* boards, uint8_t capacity, uint8_t portCount, ClientLink& link,
               ClientListener& listener, uint32_t nonceSeed)
    : boards_(boards),
      capacity_(capacity),
      count_(0),
      portCount_(portCount),
      link_(link),
      listener_(listener),
      nonceCounter_(nonceSeed % kNonceValues),
      rollCallRound_(0),
      roundStartMs_(0) {
  rollCallNonce_[0] = '\0';
}

int CapiClient::find(Span id) const {
  for (uint8_t i = 0; i < count_; ++i) {
    if (id.equals(boards_[i].id)) return i;
  }
  return -1;
}

int CapiClient::add(Span id) {
  if (count_ == capacity_) return -1;
  KnownBoard& board = boards_[count_];
  board = KnownBoard();
  copyText(board.id, id);
  board.status = BoardStatus::kUnknown;
  return count_++;
}

int CapiClient::remember(const char* id, const char* name, const char* firmware,
                     const char* firmwareDate, bool hasConfigRev, uint16_t configRev) {
  Span idSpan = Span::of(id);
  if (!isValidBoardId(idSpan)) return -1;
  int index = find(idSpan);
  if (index < 0) index = add(idSpan);
  if (index < 0) return -1;
  KnownBoard& board = boards_[index];
  copyText(board.name, Span::of(name));
  copyText(board.firmware, Span::of(firmware));
  Span date = Span::of(firmwareDate);
  copyText(board.firmwareDate, isValidDate(date) ? date : Span());
  board.hasConfigRev = hasConfigRev;
  board.configRev = configRev;
  return index;
}

bool CapiClient::restorePort(uint8_t index, uint8_t port) {
  if (index >= count_ || port >= portCount_) return false;
  KnownBoard& board = boards_[index];
  if (board.status == BoardStatus::kDuplicate) return false;
  board.port = port;
  board.portKnown = true;
  return true;
}

// The next nonce: 1-4 characters of A-Z0-9, different from the one before.
void CapiClient::nextNonce(char* out) {
  static const char kDigits[] = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ";
  nonceCounter_ = (nonceCounter_ + 1) % kNonceValues;
  char digits[kMaxNonceLength];
  uint8_t count = 0;
  uint32_t value = nonceCounter_;
  do {
    digits[count++] = kDigits[value % 36];
    value /= 36;
  } while (value != 0);
  for (uint8_t i = 0; i < count; ++i) out[i] = digits[count - 1 - i];
  out[count] = '\0';
}

void CapiClient::sendWho(const char* target, const char* nonce, bool allPorts, uint8_t port) {
  Request who = Request();
  who.board = Span::of(target);
  who.verb = Verb::kWho;
  who.nonce = Span::of(nonce);
  char line[kRequestBufferSize];
  size_t size = formatRequest(who, line, sizeof(line));
  if (size == 0) return;
  // The same nonce on every port, so a board that hears it twice answers once.
  for (uint8_t p = 0; p < portCount_; ++p) {
    if (allPorts || p == port) link_.send(p, line, size);
  }
}

void CapiClient::startRollCall(uint32_t nowMs) {
  for (uint8_t i = 0; i < count_; ++i) {
    KnownBoard& board = boards_[i];
    board.seenInRollCall = false;
    board.rollCallNonce[0] = '\0';
    if (board.status == BoardStatus::kDuplicate) board.status = BoardStatus::kUnknown;
  }
  rollCallRound_ = 1;
  beginRound(nowMs);
}

void CapiClient::beginRound(uint32_t nowMs) {
  nextNonce(rollCallNonce_);
  roundStartMs_ = nowMs;
  sendWho("*", rollCallNonce_, true, 0);
}

void CapiClient::endRollCall() {
  rollCallRound_ = 0;
  rollCallNonce_[0] = '\0';
  for (uint8_t i = 0; i < count_; ++i) {
    KnownBoard& board = boards_[i];
    if (!board.seenInRollCall && board.status != BoardStatus::kDuplicate &&
        board.status != BoardStatus::kNotReporting) {
      lost(i);
    }
  }
  listener_.rollCallDone();
}

bool CapiClient::ping(uint8_t index, uint32_t nowMs) {
  if (index >= count_) return false;
  KnownBoard& board = boards_[index];
  if (board.busy || board.status == BoardStatus::kDuplicate) return false;
  nextNonce(board.pingNonce);
  board.busy = true;
  board.pinging = true;
  board.lastHeardMs = nowMs;
  sendWho(board.id, board.pingNonce, !board.portKnown, board.port);
  return true;
}

bool CapiClient::send(uint8_t index, const Request& request, uint32_t nowMs) {
  if (index >= count_) return false;
  KnownBoard& board = boards_[index];
  if (board.busy || board.status == BoardStatus::kDuplicate || !board.portKnown) return false;
  if (request.verb == Verb::kWho) return false;  // use ping()
  Request addressed = request;
  addressed.board = Span::of(board.id);
  char line[kRequestBufferSize];
  size_t size = formatRequest(addressed, line, sizeof(line));
  if (size == 0) return false;
  board.busy = true;
  board.pinging = false;
  board.lastHeardMs = nowMs;
  link_.send(board.port, line, size);
  return true;
}

void CapiClient::receive(uint8_t port, const char* line, size_t size, uint32_t nowMs) {
  Reply reply;
  if (!parseReply(line, size, reply)) return;
  if (reply.kind == ReplyKind::kHere) {
    hereArrived(port, reply, nowMs);
    return;
  }
  int index = find(reply.board);
  if (index < 0) return;
  KnownBoard& board = boards_[index];
  // Only the answer to this board's request, from the port it was sent on.
  if (!board.busy || board.pinging || board.port != port) return;
  board.lastHeardMs = nowMs;
  if (reply.kind == ReplyKind::kHeader) update(board, reply.info);
  listener_.replyLine(static_cast<uint8_t>(index), reply);
  if (isLastLine(reply.kind)) {
    board.busy = false;
    if (board.status == BoardStatus::kNotReporting || board.status == BoardStatus::kUnknown) {
      board.status = BoardStatus::kReporting;
    }
    listener_.requestDone(static_cast<uint8_t>(index), RequestOutcome::kComplete);
  }
}

void CapiClient::hereArrived(uint8_t port, const Reply& reply, uint32_t nowMs) {
  int index = find(reply.board);
  bool forRollCall = rollCallRound_ != 0 && reply.nonce.equals(rollCallNonce_);
  bool forPing = index >= 0 && boards_[index].pinging && reply.nonce.equals(boards_[index].pingNonce);
  if (!forRollCall && !forPing) return;  // an old round's, or not asked for

  bool isNew = false;
  if (forRollCall) {
    if (index >= 0) {
      KnownBoard& known = boards_[index];
      // A board answers a nonce once, so the same id twice is two boards.
      if (known.seenInRollCall && reply.nonce.equals(known.rollCallNonce)) {
        known.status = BoardStatus::kDuplicate;
        listener_.duplicateId(static_cast<uint8_t>(index));
        return;
      }
      if (known.status == BoardStatus::kDuplicate) return;
    } else {
      index = add(reply.board);
      if (index < 0) {
        listener_.tableFull();
        return;
      }
      isNew = true;
    }
    copyText(boards_[index].rollCallNonce, reply.nonce);
    boards_[index].seenInRollCall = true;
  }

  KnownBoard& board = boards_[index];
  board.port = port;
  board.portKnown = true;
  board.lastHeardMs = nowMs;
  if (forPing) {
    board.busy = false;
    board.pinging = false;
  }
  if (reply.info.protocol != kProtocolVersion) {
    board.status = BoardStatus::kNotReporting;
    listener_.notReporting(static_cast<uint8_t>(index));
    return;
  }
  copyText(board.name, reply.info.name);
  BoardChange change = update(board, reply.info);
  board.status = BoardStatus::kReporting;
  listener_.boardSeen(static_cast<uint8_t>(index), isNew ? BoardChange::kNew : change);
}

BoardChange CapiClient::update(KnownBoard& board, const BoardInfo& info) {
  BoardChange change = BoardChange::kNone;
  if (!info.firmware.equals(board.firmware) || !info.firmwareDate.equals(board.firmwareDate)) {
    change = BoardChange::kReflashed;
  } else if (info.hasConfigRev != board.hasConfigRev ||
             (info.hasConfigRev && info.configRev != board.configRev)) {
    change = BoardChange::kSettings;
  }
  copyText(board.firmware, info.firmware);
  copyText(board.firmwareDate, info.firmwareDate);
  board.hasConfigRev = info.hasConfigRev;
  board.configRev = info.configRev;
  return change;
}

void CapiClient::lost(uint8_t index) {
  boards_[index].status = BoardStatus::kNotReporting;
  listener_.notReporting(index);
}

void CapiClient::tick(uint32_t nowMs) {
  if (rollCallRound_ != 0 && nowMs - roundStartMs_ >= kRoundMs) {
    if (rollCallRound_ < kRounds) {
      ++rollCallRound_;
      beginRound(nowMs);
    } else {
      endRollCall();
    }
  }
  for (uint8_t i = 0; i < count_; ++i) {
    KnownBoard& board = boards_[i];
    if (!board.busy || nowMs - board.lastHeardMs < kReplyTimeoutMs) continue;
    bool wasPing = board.pinging;
    board.busy = false;
    board.pinging = false;
    lost(i);
    if (!wasPing) listener_.requestDone(i, RequestOutcome::kTimeout);
  }
}

}  // namespace capabilities
