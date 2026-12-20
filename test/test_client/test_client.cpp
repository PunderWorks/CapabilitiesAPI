// Client: roll call, pings, requests, duplicates and the change check.

#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "capabilities/board.h"
#include "capabilities/checksum.h"
#include "capabilities/client.h"

using namespace capabilities;

namespace {

// Records what the client sends.
class FakeLink : public ClientLink {
 public:
  struct Sent {
    uint8_t port;
    char line[kRequestBufferSize];
  };
  Sent sent[32];
  int count = 0;

  void send(uint8_t port, const char* line, size_t size) override {
    Sent& s = sent[count++ % 32];
    s.port = port;
    memcpy(s.line, line, size);
    s.line[size] = '\0';
  }
  // The last line sent, without its checksum.
  const char* last(uint8_t* port = nullptr) {
    static char body[kRequestBufferSize];
    const Sent& s = sent[(count - 1) % 32];
    if (port) *port = s.port;
    size_t size = 0;
    checkChecksum(s.line, strlen(s.line), size);
    memcpy(body, s.line, size);
    body[size] = '\0';
    return body;
  }
};

// Records what the client reports, as text.
class FakeListener : public ClientListener {
 public:
  char events[1024] = "";

  void boardSeen(uint8_t board, BoardChange change) override {
    static const char* const kChanges[] = {"none", "new", "reflashed", "settings"};
    add("seen %u %s", board, kChanges[static_cast<int>(change)]);
  }
  void duplicateId(uint8_t board) override { add("duplicate %u", board, ""); }
  void notReporting(uint8_t board) override { add("lost %u", board, ""); }
  void replyLine(uint8_t board, const Reply& reply) override {
    add("line %u %s", board, replyKindName(reply.kind));
  }
  void requestDone(uint8_t board, RequestOutcome outcome) override {
    add("done %u %s", board, outcome == RequestOutcome::kComplete ? "complete" : "timeout");
  }
  void rollCallDone() override { add("rollcall done", 0, ""); }
  void tableFull() override { add("full", 0, ""); }

  // The events since the last call, joined by `|`.
  const char* take() {
    static char out[1024];
    strcpy(out, events);
    events[0] = '\0';
    return out;
  }

 private:
  void add(const char* format, unsigned board, const char* detail) {
    char event[64];
    snprintf(event, sizeof(event), format, board, detail);
    if (events[0]) strcat(events, "|");
    strcat(events, event);
  }
};

// Delivers a reply line, with a checksum, from `port`.
void deliver(CapiClient& client, uint8_t port, const char* body, uint32_t nowMs) {
  char line[kReplyBufferSize];
  size_t size = strlen(body);
  memcpy(line, body, size);
  writeChecksum(body, size, line + size);
  client.receive(port, line, size + 3, nowMs);
}

// The nonce in the last WHO? the client sent.
const char* lastNonce(FakeLink& link) {
  static char nonce[8];
  const char* line = link.last();
  strcpy(nonce, strrchr(line, ',') + 1);
  return nonce;
}

void here(CapiClient& client, uint8_t port, const char* id, const char* nonce, const char* tail,
          uint32_t nowMs) {
  char line[kReplyBufferSize];
  snprintf(line, sizeof(line), "CAPI,%s,CAPS,HERE,%s,%s", id, nonce, tail);
  deliver(client, port, line, nowMs);
}

const char kTail[] = "1,Board,2.0.0,2026-12-01,5";

void test_roll_call(void) {
  FakeLink link;
  FakeListener events;
  StaticCapiClient<4> client(2, link, events, 0);
  client.startRollCall(1000);
  TEST_ASSERT_TRUE(client.rollCallRunning());
  // The same nonce on both ports.
  TEST_ASSERT_EQUAL(2, link.count);
  TEST_ASSERT_EQUAL_STRING(link.sent[0].line, link.sent[1].line);
  TEST_ASSERT_EQUAL(0, link.sent[0].port);
  TEST_ASSERT_EQUAL(1, link.sent[1].port);
  TEST_ASSERT_EQUAL_STRING("CAPI,*,WHO?,1", link.last());

  here(client, 1, "BOARDB", "1", kTail, 1100);
  here(client, 0, "BOARDA", "1", kTail, 1200);
  here(client, 0, "BOARDC", "OLD", kTail, 1200);  // not this round's
  TEST_ASSERT_EQUAL_STRING("seen 0 new|seen 1 new", events.take());
  TEST_ASSERT_EQUAL(2, client.boardCount());
  TEST_ASSERT_EQUAL_STRING("BOARDB", client.board(0).id);
  TEST_ASSERT_EQUAL(1, client.board(0).port);
  TEST_ASSERT_EQUAL(BoardStatus::kReporting, client.board(0).status);
  TEST_ASSERT_EQUAL_STRING("2.0.0", client.board(0).firmware);
  TEST_ASSERT_EQUAL(5, client.board(0).configRev);

  // Round 2 starts after 750 ms, with a new nonce.
  client.tick(1749);
  TEST_ASSERT_EQUAL(2, link.count);
  client.tick(1750);
  TEST_ASSERT_EQUAL(4, link.count);
  TEST_ASSERT_EQUAL_STRING("CAPI,*,WHO?,2", link.last());
  // A board may answer on another port in another round.
  here(client, 0, "BOARDB", "2", kTail, 1800);
  TEST_ASSERT_EQUAL(0, client.board(0).port);
  TEST_ASSERT_EQUAL_STRING("seen 0 none", events.take());
  client.tick(2500);
  TEST_ASSERT_FALSE(client.rollCallRunning());
  // BOARDA answered round 1 only: still found.
  TEST_ASSERT_EQUAL_STRING("rollcall done", events.take());
  TEST_ASSERT_EQUAL(BoardStatus::kReporting, client.board(1).status);
}

void test_duplicates(void) {
  FakeLink link;
  FakeListener events;
  StaticCapiClient<4> client(2, link, events, 0);
  client.startRollCall(0);
  here(client, 0, "BOARDA", "1", kTail, 10);
  here(client, 1, "BOARDA", "1", kTail, 20);  // the same id and nonce: two boards
  TEST_ASSERT_EQUAL_STRING("seen 0 new|duplicate 0", events.take());
  TEST_ASSERT_EQUAL(BoardStatus::kDuplicate, client.board(0).status);
  client.tick(750);
  here(client, 0, "BOARDA", "2", kTail, 760);
  TEST_ASSERT_EQUAL_STRING("", events.take());  // left alone
  Request caps = Request();
  caps.verb = Verb::kCapsQuery;
  TEST_ASSERT_FALSE(client.send(0, caps, 800));
  TEST_ASSERT_FALSE(client.ping(0, 800));
  client.tick(1500);
  TEST_ASSERT_EQUAL_STRING("rollcall done", events.take());
  TEST_ASSERT_EQUAL(BoardStatus::kDuplicate, client.board(0).status);

  // After the user fixes it, the next roll call finds the board again.
  client.startRollCall(2000);
  here(client, 1, "BOARDA", lastNonce(link), kTail, 2010);
  TEST_ASSERT_EQUAL_STRING("seen 0 none", events.take());
  TEST_ASSERT_EQUAL(BoardStatus::kReporting, client.board(0).status);
}

void test_remember_and_ping(void) {
  FakeLink link;
  FakeListener events;
  StaticCapiClient<2> client(3, link, events, 41);
  TEST_ASSERT_EQUAL(-1, client.remember("board", "", "", "", false, 0));
  TEST_ASSERT_EQUAL(0, client.remember("BOARDA", "Board A", "2.0.0", "2026-12-01", true, 5));
  TEST_ASSERT_EQUAL(0, client.remember("BOARDA", "Board A", "2.0.0", "bad date", true, 5));
  TEST_ASSERT_EQUAL_STRING("", client.board(0).firmwareDate);
  TEST_ASSERT_EQUAL(0, client.remember("BOARDA", "Board A", "2.0.0", "2026-12-01", true, 5));
  TEST_ASSERT_EQUAL(BoardStatus::kUnknown, client.board(0).status);
  Request caps = Request();
  caps.verb = Verb::kCapsQuery;
  TEST_ASSERT_FALSE(client.send(0, caps, 0));  // its port isn't known yet

  // Port unknown: the ping goes on every port.
  TEST_ASSERT_TRUE(client.ping(0, 0));
  TEST_ASSERT_EQUAL(3, link.count);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,WHO?,16", link.last());  // 41 + 1 in base 36
  TEST_ASSERT_FALSE(client.ping(0, 0));  // already waiting
  here(client, 2, "BOARDA", "16", "1,Board A,2.0.0,2026-12-01,5", 100);
  TEST_ASSERT_EQUAL_STRING("seen 0 none", events.take());
  TEST_ASSERT_EQUAL(2, client.board(0).port);
  TEST_ASSERT_TRUE(client.board(0).portKnown);

  // Port known: only there. A settings change, then a reflash.
  TEST_ASSERT_TRUE(client.ping(0, 200));
  uint8_t port = 0;
  link.last(&port);
  TEST_ASSERT_EQUAL(4, link.count);
  TEST_ASSERT_EQUAL(2, port);
  here(client, 2, "BOARDA", lastNonce(link), "1,Board A,2.0.0,2026-12-01,6", 250);
  TEST_ASSERT_TRUE(client.ping(0, 300));
  here(client, 2, "BOARDA", lastNonce(link), "1,Board A,2.0.0,2026-12-01,", 350);
  TEST_ASSERT_TRUE(client.ping(0, 400));
  here(client, 2, "BOARDA", lastNonce(link), "1,Board A,2.0.1,2026-12-01,", 450);
  TEST_ASSERT_TRUE(client.ping(0, 500));
  here(client, 2, "BOARDA", lastNonce(link), "1,Board A,2.0.1,2026-12-02,", 550);
  TEST_ASSERT_EQUAL_STRING("seen 0 settings|seen 0 settings|seen 0 reflashed|seen 0 reflashed",
                           events.take());

  // A HERE with an old ping's nonce is ignored, as is one with no ping out.
  here(client, 2, "BOARDA", "16", kTail, 600);
  TEST_ASSERT_EQUAL_STRING("", events.take());

  // No answer within 500 ms.
  TEST_ASSERT_TRUE(client.ping(0, 1000));
  client.tick(1499);
  TEST_ASSERT_EQUAL_STRING("", events.take());
  client.tick(1500);
  TEST_ASSERT_EQUAL_STRING("lost 0", events.take());
  TEST_ASSERT_EQUAL(BoardStatus::kNotReporting, client.board(0).status);

  // A known board that misses a whole roll call is not reporting.
  TEST_ASSERT_EQUAL(1, client.remember("BOARDB", "Board B", "1.0", "", false, 0));
  client.startRollCall(2000);
  client.tick(2750);
  client.tick(3500);
  TEST_ASSERT_EQUAL_STRING("lost 1|rollcall done", events.take());
}

void test_requests(void) {
  FakeLink link;
  FakeListener events;
  StaticCapiClient<2> client(2, link, events, 0);
  client.startRollCall(0);
  here(client, 1, "BOARDA", "1", kTail, 10);
  events.take();

  Request list = Request();
  list.capability = Capability::kServo;
  list.verb = Verb::kList;
  TEST_ASSERT_TRUE(client.send(0, list, 100));
  uint8_t port = 0;
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,LIST?", link.last(&port));
  TEST_ASSERT_EQUAL(1, port);
  TEST_ASSERT_FALSE(client.send(0, list, 100));  // one at a time
  TEST_ASSERT_FALSE(client.ping(0, 100));

  deliver(client, 0, "CAPI,BOARDA,SERVO,REC,0,M0,,0,,1000,2000,500,,idle,", 150);  // wrong port
  deliver(client, 1, "CAPI,BOARDB,SERVO,END", 150);                                // unknown board
  client.receive(1, "CAPI,BOARDA,SERVO,END", 21, 150);                             // no checksum
  deliver(client, 1, "CAPI,BOARDA,SERVO,REC,0,M0,,0,,1000,2000,500,,idle,", 400);
  client.tick(850);  // 450 ms since the last line: still waiting
  deliver(client, 1, "CAPI,BOARDA,SERVO,END", 860);
  TEST_ASSERT_EQUAL_STRING("line 0 REC|line 0 END|done 0 complete", events.take());
  deliver(client, 1, "CAPI,BOARDA,SERVO,END", 870);  // nothing outstanding
  TEST_ASSERT_EQUAL_STRING("", events.take());

  // Discovery's header updates what the client stored.
  Request caps = Request();
  caps.verb = Verb::kCapsQuery;
  TEST_ASSERT_TRUE(client.send(0, caps, 900));
  deliver(client, 1, "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.1,2026-12-05,9,0,Board A", 910);
  TEST_ASSERT_EQUAL_STRING("2.0.1", client.board(0).firmware);
  TEST_ASSERT_EQUAL_STRING("2026-12-05", client.board(0).firmwareDate);
  TEST_ASSERT_EQUAL(9, client.board(0).configRev);

  // A board that stops mid-reply.
  client.tick(1410);
  TEST_ASSERT_EQUAL_STRING("line 0 HDR|lost 0|done 0 timeout", events.take());

  // A WHO? goes through ping(), and a request that can't be written isn't sent.
  Request who = Request();
  who.verb = Verb::kWho;
  who.nonce = Span::of("1");
  TEST_ASSERT_FALSE(client.send(0, who, 2000));
  Request bad = Request();
  bad.capability = Capability::kServo;
  bad.verb = Verb::kMove;  // no index or target
  TEST_ASSERT_FALSE(client.send(0, bad, 2000));
  TEST_ASSERT_FALSE(client.send(5, caps, 2000));
  TEST_ASSERT_FALSE(client.ping(5, 2000));
  // A write ends at its OK.
  Request home = Request();
  home.capability = Capability::kServo;
  home.verb = Verb::kHome;
  TEST_ASSERT_TRUE(client.send(0, home, 2000));
  deliver(client, 1, "CAPI,BOARDA,SERVO,OK,HOME,-", 2010);
  TEST_ASSERT_EQUAL_STRING("line 0 OK|done 0 complete", events.take());

  // MOVES with easing and empty ms.
  Request moves = Request();
  moves.capability = Capability::kServo;
  moves.verb = Verb::kMoves;
  moves.mask = 0x5;
  moves.hasValue = true;
  moves.unit = MoveUnit::kPercent;
  moves.value = 100;
  moves.easing = MoveEasing::kEaseOut;
  TEST_ASSERT_TRUE(client.send(0, moves, 2100));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,MOVES,5,100%,,O", link.last());
  deliver(client, 1, "CAPI,BOARDA,SERVO,OK,MOVES,-", 2110);
  TEST_ASSERT_EQUAL_STRING("line 0 OK|done 0 complete", events.take());
  TEST_ASSERT_TRUE(client.send(0, moves, 2200));
  deliver(client, 1, "CAPI,BOARDA,SERVO,ERR,MOVES,-,stopped", 2210);
  TEST_ASSERT_EQUAL_STRING("line 0 ERR|done 0 complete", events.take());
}

void test_protocol_and_capacity(void) {
  FakeLink link;
  FakeListener events;
  StaticCapiClient<1> client(1, link, events, 0);
  client.startRollCall(0);
  here(client, 0, "BOARDA", "1", "2,Board A,9.0.0,,", 10);  // a newer protocol
  TEST_ASSERT_EQUAL_STRING("lost 0", events.take());
  TEST_ASSERT_EQUAL(BoardStatus::kNotReporting, client.board(0).status);
  here(client, 0, "BOARDB", "1", kTail, 20);  // no room
  TEST_ASSERT_EQUAL_STRING("full", events.take());
  TEST_ASSERT_EQUAL(1, client.boardCount());
  TEST_ASSERT_EQUAL(-1, client.remember("BOARDC", "", "", "", false, 0));
  TEST_ASSERT_EQUAL(-1, client.find(Span::of("BOARDC")));
}

void test_nonces(void) {
  FakeLink link;
  FakeListener events;
  // The counter wraps after ZZZZ, back to 0.
  StaticCapiClient<1> client(1, link, events, 36UL * 36 * 36 * 36 - 2);
  client.startRollCall(0);
  TEST_ASSERT_EQUAL_STRING("ZZZZ", lastNonce(link));
  client.tick(750);
  TEST_ASSERT_EQUAL_STRING("0", lastNonce(link));
}

// A real Board answering the client over a fake link.
class BoardLink : public ClientLink {
 public:
  Board* board = nullptr;
  CapiClient* client = nullptr;
  uint32_t now = 0;

  void send(uint8_t port, const char* line, size_t size) override {
    char out[kReplyBufferSize];
    for (uint8_t index = 0;; ++index) {
      Answer answer = board->answer(line, size, index, out, sizeof(out));
      if (answer.length) client->receive(port, out, answer.length, now);
      if (!answer.more) break;
    }
  }
};

void test_with_a_board(void) {
  BoardLink link;
  FakeListener events;
  StaticCapiClient<2> client(1, link, events, 7);
  BoardDescription description = {"BOARDA", "Board A", "ESP32-C3", "2.0.0", "2026-12-01", "", kOtaFlag, nullptr};
  Board board(description, nullptr, nullptr, 3);
  link.board = &board;
  link.client = &client;

  client.startRollCall(0);
  client.tick(750);
  client.tick(1500);
  TEST_ASSERT_EQUAL_STRING("seen 0 new|seen 0 none|rollcall done", events.take());

  Request caps = Request();
  caps.verb = Verb::kCapsQuery;
  TEST_ASSERT_TRUE(client.send(0, caps, 2000));
  TEST_ASSERT_EQUAL_STRING("line 0 HDR|line 0 CAP|line 0 END|done 0 complete", events.take());

  // A setting changes on the board itself; the next ping shows it.
  board.settingsChanged();
  TEST_ASSERT_TRUE(client.ping(0, 3000));
  TEST_ASSERT_EQUAL_STRING("seen 0 settings", events.take());
  TEST_ASSERT_EQUAL(4, client.board(0).configRev);
}

class ClientWifiAp : public WifiApHandler {
 public:
  bool on = false;
  void wifiApStatus(WifiApStatus& s) override {
    s.state = on ? WifiApState::kOn : WifiApState::kOff;
    s.ssid = Span::of("BoardA-AP");
    s.ip = on ? Span::of("192.168.4.1") : Span();
  }
  Result setWifiApEnabled(bool enabled) override {
    on = enabled;
    return Result::success();
  }
};

void test_client_wifi_ap(void) {
  BoardLink link;
  FakeListener events;
  StaticCapiClient<2> client(1, link, events, 11);
  BoardDescription desc = {"BOARDA", "Board A", "ESP32-C3", "2.0.0", "2026-12-01", "", kWifiApFlag, nullptr};
  Board board(desc, nullptr, nullptr, 5);
  ClientWifiAp wifiAp;
  board.setWifiApHandler(&wifiAp);
  link.board = &board;
  link.client = &client;

  client.startRollCall(0);
  client.tick(750);
  client.tick(1500);
  events.take();

  Request req = Request();
  req.capability = Capability::kWifiAp;
  req.verb = Verb::kStatus;
  TEST_ASSERT_TRUE(client.send(0, req, 2000));
  TEST_ASSERT_EQUAL_STRING("line 0 STAT|line 0 END|done 0 complete", events.take());

  req.verb = Verb::kOn;
  TEST_ASSERT_TRUE(client.send(0, req, 2500));
  TEST_ASSERT_EQUAL_STRING("line 0 OK|done 0 complete", events.take());
  TEST_ASSERT_TRUE(wifiAp.on);
  TEST_ASSERT_EQUAL(5, board.configRev());
  TEST_ASSERT_FALSE(board.dirty());

  // Flag-only board answers STATUS? with ERR.
  Board flagOnly(desc, nullptr, nullptr, 5);
  link.board = &flagOnly;
  req.verb = Verb::kStatus;
  TEST_ASSERT_TRUE(client.send(0, req, 3000));
  TEST_ASSERT_EQUAL_STRING("line 0 ERR|done 0 complete", events.take());
}

void test_restore_port(void) {
  FakeLink link;
  FakeListener events;
  StaticCapiClient<2> client(3, link, events, 7);

  TEST_ASSERT_EQUAL(0, client.remember("BOARDA", "Board A", "2.0.0", "2026-12-01", true, 5));
  TEST_ASSERT_FALSE(client.board(0).portKnown);
  TEST_ASSERT_EQUAL(BoardStatus::kUnknown, client.board(0).status);

  // Rejects out-of-range index and port.
  TEST_ASSERT_FALSE(client.restorePort(1, 0));
  TEST_ASSERT_FALSE(client.restorePort(0, 3));
  TEST_ASSERT_FALSE(client.board(0).portKnown);

  // Restoring a valid port sets portKnown/port without wire traffic or callbacks.
  TEST_ASSERT_TRUE(client.restorePort(0, 2));
  TEST_ASSERT_TRUE(client.board(0).portKnown);
  TEST_ASSERT_EQUAL(2, client.board(0).port);
  TEST_ASSERT_EQUAL(BoardStatus::kUnknown, client.board(0).status);
  TEST_ASSERT_FALSE(client.board(0).busy);
  TEST_ASSERT_FALSE(client.board(0).pinging);
  TEST_ASSERT_FALSE(client.board(0).seenInRollCall);
  TEST_ASSERT_EQUAL(0, link.count);
  TEST_ASSERT_EQUAL_STRING("", events.take());

  // Subsequent send() targets only the restored port; completion promotes kUnknown -> kReporting
  // without firing boardSeen().
  Request caps = Request();
  caps.verb = Verb::kCapsQuery;
  TEST_ASSERT_TRUE(client.send(0, caps, 100));
  uint8_t port = 0;
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CAPS?", link.last(&port));
  TEST_ASSERT_EQUAL(1, link.count);
  TEST_ASSERT_EQUAL(2, port);
  deliver(client, 2, "CAPI,BOARDA,CAPS,END", 120);
  TEST_ASSERT_EQUAL_STRING("line 0 END|done 0 complete", events.take());
  TEST_ASSERT_EQUAL(BoardStatus::kReporting, client.board(0).status);

  // Updating port on a kReporting board preserves status and targets only the new port on ping().
  TEST_ASSERT_TRUE(client.restorePort(0, 1));
  TEST_ASSERT_EQUAL(1, client.board(0).port);
  TEST_ASSERT_EQUAL(BoardStatus::kReporting, client.board(0).status);
  TEST_ASSERT_EQUAL(1, link.count);
  TEST_ASSERT_TRUE(client.ping(0, 200));
  link.last(&port);
  TEST_ASSERT_EQUAL(2, link.count);
  TEST_ASSERT_EQUAL(1, port);

  // Timeout marks kNotReporting; a completed reply on a subsequent send() recovers to kReporting.
  client.tick(700);
  TEST_ASSERT_EQUAL_STRING("lost 0", events.take());
  TEST_ASSERT_EQUAL(BoardStatus::kNotReporting, client.board(0).status);
  TEST_ASSERT_TRUE(client.send(0, caps, 800));
  deliver(client, 1, "CAPI,BOARDA,CAPS,END", 820);
  TEST_ASSERT_EQUAL_STRING("line 0 END|done 0 complete", events.take());
  TEST_ASSERT_EQUAL(BoardStatus::kReporting, client.board(0).status);

  // Duplicate board refuses restorePort() and keeps its existing port.
  client.startRollCall(1000);
  const char* nonce = lastNonce(link);
  here(client, 0, "BOARDA", nonce, kTail, 1010);
  here(client, 2, "BOARDA", nonce, kTail, 1020);
  TEST_ASSERT_EQUAL(BoardStatus::kDuplicate, client.board(0).status);
  TEST_ASSERT_EQUAL(0, client.board(0).port);
  TEST_ASSERT_FALSE(client.restorePort(0, 1));
  TEST_ASSERT_EQUAL(0, client.board(0).port);
  TEST_ASSERT_EQUAL(BoardStatus::kDuplicate, client.board(0).status);
}

}  // namespace

void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_roll_call);
  RUN_TEST(test_duplicates);
  RUN_TEST(test_remember_and_ping);
  RUN_TEST(test_requests);
  RUN_TEST(test_protocol_and_capacity);
  RUN_TEST(test_nonces);
  RUN_TEST(test_with_a_board);
  RUN_TEST(test_client_wifi_ap);
  RUN_TEST(test_restore_port);
  return UNITY_END();
}
