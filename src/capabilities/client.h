#pragma once

// The client side of CAPI: finds the boards on a controller's ports with the
// roll call, pings known boards, keeps one request outstanding per board,
// and reports what changed (docs/serial.md, docs/boards.md).
//
// CapiClient is link-independent. A port is a number from 0 to portCount - 1; a
// ClientLink sends lines on them, and the caller passes every line that
// arrives to receive(), with the port it came from. Time is passed in, in
// milliseconds, so the client runs the same on any platform and in tests.

#include <stddef.h>
#include <stdint.h>

#include "capabilities/protocol.h"
#include "capabilities/reply.h"
#include "capabilities/request.h"

namespace capabilities {

// Sends a line, without a terminator, on one port.
class ClientLink {
 public:
  virtual void send(uint8_t port, const char* line, size_t size) = 0;

 protected:
  ~ClientLink() {}
};

enum class BoardStatus : uint8_t {
  kUnknown,       // stored, not heard from since the client started
  kReporting,     // answered its latest roll call or ping
  kNotReporting,  // didn't answer, or speaks a protocol version this client doesn't
  kDuplicate,     // two boards answered with this id: no requests until it's fixed
};

// What a HERE told the client about a board, against what it had stored.
enum class BoardChange : uint8_t {
  kNone,       // same firmware, firmware date and config_rev
  kNew,        // the client didn't know this board
  kReflashed,  // firmware or firmware_date changed: read the board again (CAPS? and lists)
  kSettings,   // only config_rev changed: read the lists again
};

// How a request ended.
enum class RequestOutcome : uint8_t {
  kComplete,  // its last line (END, OK or ERR) arrived
  kTimeout,   // 500 ms passed with no line from the board
};

// One board the client knows: found by the roll call, or restored by the
// caller from what it stored (see CapiClient::remember).
struct KnownBoard {
  char id[kMaxBoardIdLength + 1];
  char name[kMaxNameLength + 1];
  char firmware[kMaxFirmwareLength + 1];
  char firmwareDate[11];  // "YYYY-MM-DD", or "" if the board doesn't say
  bool hasConfigRev;
  uint16_t configRev;
  BoardStatus status;
  bool portKnown;  // the client has heard from it, so knows its port
  uint8_t port;    // the port of its latest HERE: every request but WHO? goes there

  // Bookkeeping for the request in flight and the roll call.
  bool busy;
  bool pinging;
  char pingNonce[kMaxNonceLength + 1];
  uint32_t lastHeardMs;
  char rollCallNonce[kMaxNonceLength + 1];  // the nonce of its HERE in this roll call round
  bool seenInRollCall;
};

// What the client reports. Override what you need.
class ClientListener {
 public:
  // A board answered a roll call or a ping.
  virtual void boardSeen(uint8_t board, BoardChange change) { (void)board, (void)change; }
  // Two boards answered one roll call with the same id.
  virtual void duplicateId(uint8_t board) { (void)board; }
  // A board didn't answer a roll call, a ping or a request.
  virtual void notReporting(uint8_t board) { (void)board; }
  // One line of the reply to a request sent with CapiClient::send().
  virtual void replyLine(uint8_t board, const Reply& reply) { (void)board, (void)reply; }
  // A request sent with send() ended.
  virtual void requestDone(uint8_t board, RequestOutcome outcome) { (void)board, (void)outcome; }
  // The roll call's rounds are over.
  virtual void rollCallDone() {}
  // A board answered the roll call, but there was no room to keep it.
  virtual void tableFull() {}

 protected:
  ~ClientListener() {}
};

class CapiClient {
 public:
  // How long the client waits for a board's next line (docs/serial.md).
  static constexpr uint32_t kReplyTimeoutMs = 500;
  // One roll call round: the 250 ms window plus the reply timeout.
  static constexpr uint32_t kRoundMs = 750;
  static constexpr uint8_t kRounds = 2;

  // `boards` is the caller's storage for up to `capacity` boards.
  // `nonceSeed` should differ each time the client starts (a random number):
  // a board ignores a nonce it answered last, so a client that restarts with
  // the same nonces would go unanswered.
  CapiClient(KnownBoard* boards, uint8_t capacity, uint8_t portCount, ClientLink& link,
         ClientListener& listener, uint32_t nonceSeed);

  // Adds a board the caller stored earlier, so it can be pinged without a
  // roll call. Its port is unknown until it answers. Returns its index, or
  // -1 if the id is invalid or there's no room. An id already known keeps
  // its entry and gets the stored values.
  int remember(const char* id, const char* name, const char* firmware, const char* firmwareDate,
               bool hasConfigRev, uint16_t configRev);

  // Restores a remembered board's last-known port (e.g. from persistent cache)
  // so send() and ping() can target that port immediately without a boot roll
  // call. Leaves status, busy, pinging, and seenInRollCall unchanged (so
  // kUnknown stays kUnknown and kReporting stays kReporting), does not invoke
  // listener_.boardSeen(), and emits no wire traffic. Returns false if
  // index >= count_, port >= portCount_, or the board is marked kDuplicate.
  bool restorePort(uint8_t index, uint8_t port);

  // Starts a roll call on every port: kRounds rounds of kRoundMs. Clears
  // duplicate marks, so an id the user fixed is found again.
  void startRollCall(uint32_t nowMs);
  bool rollCallRunning() const { return rollCallRound_ != 0; }

  // Checks that a known board is still there. Sent on every port when its
  // port isn't known, else on its port. False if the board is busy with a
  // request, or marked duplicate.
  bool ping(uint8_t board, uint32_t nowMs);

  // Sends a request to a board, on the port of its latest HERE. The request's
  // board id is filled in. Its reply arrives through replyLine() and
  // requestDone(). False if the board is busy, marked duplicate, its port
  // isn't known, or the request can't be written.
  bool send(uint8_t board, const Request& request, uint32_t nowMs);

  // A line that arrived on `port`, without its terminator.
  void receive(uint8_t port, const char* line, size_t size, uint32_t nowMs);

  // Call regularly: ends roll call rounds and times out requests.
  void tick(uint32_t nowMs);

  uint8_t boardCount() const { return count_; }
  const KnownBoard& board(uint8_t index) const { return boards_[index]; }
  // The index of the board with this id, or -1.
  int find(Span id) const;

 private:
  void nextNonce(char* out);
  void sendWho(const char* target, const char* nonce, bool allPorts, uint8_t port);
  void beginRound(uint32_t nowMs);
  void endRollCall();
  void hereArrived(uint8_t port, const Reply& reply, uint32_t nowMs);
  BoardChange update(KnownBoard& board, const BoardInfo& info);
  int add(Span id);
  void lost(uint8_t index);

  KnownBoard* boards_;
  uint8_t capacity_;
  uint8_t count_;
  uint8_t portCount_;
  ClientLink& link_;
  ClientListener& listener_;
  uint32_t nonceCounter_;

  uint8_t rollCallRound_;  // 0 when no roll call is running
  uint32_t roundStartMs_;
  char rollCallNonce_[kMaxNonceLength + 1];
};

// A CapiClient with storage for `Capacity` boards.
template <uint8_t Capacity>
class StaticCapiClient : public CapiClient {
 public:
  StaticCapiClient(uint8_t portCount, ClientLink& link, ClientListener& listener, uint32_t nonceSeed)
      : CapiClient(storage_, Capacity, portCount, link, listener, nonceSeed) {}

 private:
  KnownBoard storage_[Capacity];
};

}  // namespace capabilities
