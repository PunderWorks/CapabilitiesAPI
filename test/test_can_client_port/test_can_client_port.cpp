// CanClientPort: routing by node, broadcasts, paging and the call queue, with
// real Boards answering on a fake CAN bus.

#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "capabilities/board.h"
#include "capabilities/can_client_port.h"
#include "capabilities/checksum.h"
#include "capabilities/client.h"

using namespace capabilities;

namespace {

// A node table and the Exchange calls made on it. A node with a Board answers
// like PunderCAN's server would; a node without one never answers.
class FakeBus : public CanTransport {
 public:
  struct Made {
    bool open;
    uint8_t slot;
    uint8_t node;
    uint8_t index;
    char line[kRequestBufferSize];
  };

  uint8_t rows[16] = {};
  uint8_t rowCount = 0;
  Board* boards[128] = {};
  Made calls[128];
  int callCount = 0;
  bool refuse = false;
  CanClientPort* port = nullptr;

  uint8_t nodeRows() const override { return rowCount; }
  uint8_t onlineNode(uint8_t row) const override { return rows[row]; }
  bool call(uint8_t slot, uint8_t node, const char* line, uint8_t index) override {
    if (refuse) return false;
    TEST_ASSERT_TRUE(callCount < 128);
    Made& made = calls[callCount++];
    made.open = true;
    made.slot = slot;
    made.node = node;
    made.index = index;
    strcpy(made.line, line);
    return true;
  }

  int open() const {
    int count = 0;
    for (int i = 0; i < callCount; ++i) count += calls[i].open ? 1 : 0;
    return count;
  }

  // Answers the open calls in order, and the calls those answers lead to.
  void run(uint32_t nowMs) {
    for (int i = 0; i < callCount; ++i) {
      if (!calls[i].open) continue;
      Made made = calls[i];
      calls[i].open = false;
      Board* board = boards[made.node];
      if (!board) {
        port->failed(made.slot);
        continue;
      }
      char out[kReplyBufferSize];
      bool more = false;
      uint8_t size = board->answerLine(made.line, strlen(made.line), made.index, out,
                                       kMaxReplyLength, more);
      port->answered(made.slot, out, size, more, nowMs);
    }
  }

  // The nodes of the calls made since `from`, as text.
  const char* nodesSince(int from) const {
    static char out[256];
    out[0] = '\0';
    for (int i = from; i < callCount; ++i) {
      char one[16];
      snprintf(one, sizeof(one), "%s%u/%u", out[0] ? " " : "", calls[i].node, calls[i].index);
      strcat(out, one);
    }
    return out;
  }
};

// The client's only port is CAN.
class CanLink : public ClientLink {
 public:
  CanClientPort* port = nullptr;
  void send(uint8_t, const char* line, size_t size) override { port->send(line, size); }
};

class Events : public ClientListener {
 public:
  char text[1024] = "";
  void boardSeen(uint8_t board, BoardChange change) override {
    add("seen", board, change == BoardChange::kNew ? " new" : "");
  }
  void notReporting(uint8_t board) override { add("lost", board, ""); }
  void replyLine(uint8_t board, const Reply& reply) override {
    char kind[16];
    snprintf(kind, sizeof(kind), " %s", replyKindName(reply.kind));
    add("line", board, kind);
  }
  void requestDone(uint8_t board, RequestOutcome outcome) override {
    add("done", board, outcome == RequestOutcome::kComplete ? "" : " timeout");
  }
  void rollCallDone() override { add("rollcall", 0, ""); }

  const char* take() {
    static char out[1024];
    strcpy(out, text);
    text[0] = '\0';
    return out;
  }

 private:
  void add(const char* what, unsigned board, const char* detail) {
    char event[64];
    snprintf(event, sizeof(event), "%s%s %u%s", text[0] ? "|" : "", what, board, detail);
    strcat(text, event);
  }
};

BoardDescription describe(const char* id) {
  BoardDescription description = {id, "Board", "ESP32-S3", "2.0.0", "2026-12-01", "", 0, nullptr};
  return description;
}

struct Setup {
  FakeBus bus;
  CanLink link;
  Events events;
  StaticCapiClient<4> client;
  CanClientPort port;

  Setup() : client(1, link, events, 0), port(client, 0, bus) {
    link.port = &port;
    bus.port = &port;
  }
};

// Sends `body` with its checksum as a line from the CAN port.
bool sendLine(CanClientPort& port, const char* body) {
  char line[kReplyBufferSize];
  size_t size = strlen(body);
  memcpy(line, body, size);
  writeChecksum(body, size, line + size);
  return port.send(line, size + 3);
}

void test_roll_call_and_requests(void) {
  Setup s;
  Board boardA(describe("BOARDA"), nullptr, nullptr, 1);
  Board boardB(describe("BOARDB"), nullptr, nullptr, 2);
  s.bus.boards[10] = &boardA;
  s.bus.boards[20] = &boardB;
  // Node 30 has no Exchange service; the second row is offline.
  s.bus.rowCount = 4;
  s.bus.rows[0] = 10;
  s.bus.rows[1] = 0;
  s.bus.rows[2] = 20;
  s.bus.rows[3] = 30;

  s.client.startRollCall(0);
  TEST_ASSERT_EQUAL_STRING("10/0 20/0 30/0", s.bus.nodesSince(0));
  TEST_ASSERT_EQUAL(3, s.port.inFlight());
  s.bus.run(10);
  TEST_ASSERT_EQUAL(0, s.port.inFlight());
  TEST_ASSERT_EQUAL_STRING("seen 0 new|seen 1 new", s.events.take());
  TEST_ASSERT_EQUAL(10, s.port.nodeFor(Span::of("BOARDA")));
  TEST_ASSERT_EQUAL(20, s.port.nodeFor(Span::of("BOARDB")));
  TEST_ASSERT_EQUAL(0, s.port.nodeFor(Span::of("OTHER")));
  s.client.tick(750);
  s.bus.run(760);
  s.client.tick(1500);
  TEST_ASSERT_EQUAL_STRING("seen 0|seen 1|rollcall 0", s.events.take());

  // A request goes to its board's node only, and its reply is read by index.
  int from = s.bus.callCount;
  Request caps = Request();
  caps.verb = Verb::kCapsQuery;
  TEST_ASSERT_TRUE(s.client.send(1, caps, 2000));
  s.bus.run(2010);
  TEST_ASSERT_EQUAL_STRING("20/0 20/1", s.bus.nodesSince(from));
  TEST_ASSERT_EQUAL_STRING("line 1 HDR|line 1 END|done 1", s.events.take());

  // A ping finds the board on its node.
  from = s.bus.callCount;
  TEST_ASSERT_TRUE(s.client.ping(0, 3000));
  s.bus.run(3010);
  TEST_ASSERT_EQUAL_STRING("10/0", s.bus.nodesSince(from));
  TEST_ASSERT_EQUAL_STRING("seen 0", s.events.take());
}

void test_remembered_board_is_found_on_any_node(void) {
  Setup s;
  Board boardB(describe("BOARDB"), nullptr, nullptr, 2);
  Board other(describe("OTHER"), nullptr, nullptr, 1);
  s.bus.boards[10] = &boardB;
  s.bus.boards[20] = &other;  // answers BOARDB's ping with an empty line
  s.bus.rowCount = 2;
  s.bus.rows[0] = 20;
  s.bus.rows[1] = 10;

  int index = s.client.remember("BOARDB", "Board", "2.0.0", "2026-12-01", true, 2);
  TEST_ASSERT_TRUE(s.client.ping(static_cast<uint8_t>(index), 0));
  TEST_ASSERT_EQUAL_STRING("20/0 10/0", s.bus.nodesSince(0));
  s.bus.run(10);
  TEST_ASSERT_EQUAL_STRING("seen 0", s.events.take());
  TEST_ASSERT_EQUAL(10, s.port.nodeFor(Span::of("BOARDB")));
  TEST_ASSERT_EQUAL(0, s.port.nodeFor(Span::of("OTHER")));
}

void test_calls_wait_for_a_slot(void) {
  Setup s;
  s.bus.rowCount = 12;
  for (uint8_t i = 0; i < 12; ++i) s.bus.rows[i] = static_cast<uint8_t>(40 + i);

  TEST_ASSERT_TRUE(sendLine(s.port, "CAPI,*,WHO?,A"));
  TEST_ASSERT_TRUE(sendLine(s.port, "CAPI,BOARDA,CAPS?"));  // unknown: every node too
  TEST_ASSERT_EQUAL(CanClientPort::kSlots, s.port.inFlight());
  TEST_ASSERT_EQUAL(2, s.port.queued());
  TEST_ASSERT_EQUAL(8, s.bus.open());

  // No node answers: each failure lets a waiting call go.
  s.bus.run(10);
  TEST_ASSERT_EQUAL(0, s.port.inFlight());
  TEST_ASSERT_EQUAL(0, s.port.queued());
  TEST_ASSERT_EQUAL(24, s.bus.callCount);
  TEST_ASSERT_EQUAL_MEMORY("CAPI,BOARDA,CAPS?*", s.bus.calls[23].line, 18);
}

void test_lines_that_cant_be_sent(void) {
  Setup s;
  s.bus.rowCount = 1;
  s.bus.rows[0] = 10;
  TEST_ASSERT_FALSE(s.port.send("HELLO", 5));
  TEST_ASSERT_FALSE(s.port.send("CAPI,", 5));
  char longLine[80];
  memset(longLine, 'A', sizeof(longLine));
  memcpy(longLine, "CAPI,BOARDA,", 12);
  TEST_ASSERT_FALSE(s.port.send(longLine, kMaxRequestLength + 1));

  // The node never answers, so the queue fills behind the one call.
  for (uint8_t i = 0; i < CanClientPort::kSlots + CanClientPort::kQueue; ++i) {
    TEST_ASSERT_TRUE(sendLine(s.port, "CAPI,*,WHO?,A"));
  }
  TEST_ASSERT_FALSE(sendLine(s.port, "CAPI,*,WHO?,A"));

  // A call the transport refuses frees its slot at once.
  Setup t;
  t.bus.rowCount = 1;
  t.bus.rows[0] = 10;
  t.bus.refuse = true;
  TEST_ASSERT_TRUE(sendLine(t.port, "CAPI,*,WHO?,A"));
  TEST_ASSERT_EQUAL(0, t.port.inFlight());
  TEST_ASSERT_EQUAL(0, t.port.queued());

  // No online node: the broadcast is dropped.
  Setup u;
  TEST_ASSERT_TRUE(sendLine(u.port, "CAPI,*,WHO?,A"));
  TEST_ASSERT_EQUAL(0, u.port.queued());
}

void test_stray_answers_are_ignored(void) {
  Setup s;
  s.port.answered(0, "CAPI", 4, false, 0);
  s.port.answered(CanClientPort::kSlots, "CAPI", 4, false, 0);
  s.port.failed(0);
  s.port.failed(CanClientPort::kSlots);
  TEST_ASSERT_EQUAL(0, s.port.inFlight());
  TEST_ASSERT_EQUAL_STRING("", s.events.take());
}

void test_paging_stops_when_a_page_cant_be_asked(void) {
  Setup s;
  Board boardA(describe("BOARDA"), nullptr, nullptr, 1);
  s.bus.boards[10] = &boardA;
  s.bus.rowCount = 1;
  s.bus.rows[0] = 10;
  TEST_ASSERT_TRUE(sendLine(s.port, "CAPI,BOARDA,CAPS?"));
  s.bus.refuse = true;
  s.bus.run(0);  // HDR arrives with more set; the call for line 1 is refused
  TEST_ASSERT_EQUAL(1, s.bus.callCount);
  TEST_ASSERT_EQUAL(0, s.port.inFlight());
  TEST_ASSERT_EQUAL(10, s.port.nodeFor(Span::of("BOARDA")));
}

void test_route_table_reuses_the_oldest_entry(void) {
  Setup s;
  s.bus.rowCount = 1;
  s.bus.rows[0] = 10;
  for (unsigned i = 0; i <= CanClientPort::kRoutes; ++i) {
    TEST_ASSERT_TRUE(sendLine(s.port, "CAPI,*,WHO?,A"));
    char id[8];
    snprintf(id, sizeof(id), "B%u", i);
    char body[64];
    snprintf(body, sizeof(body), "CAPI,%s,CAPS,HERE,A,1,Board,2.0.0,,", id);
    char line[kReplyBufferSize];
    size_t size = strlen(body);
    memcpy(line, body, size);
    writeChecksum(body, size, line + size);
    s.bus.calls[s.bus.callCount - 1].open = false;
    s.port.answered(s.bus.calls[s.bus.callCount - 1].slot, line, size + 3, false, 0);
  }
  TEST_ASSERT_EQUAL(0, s.port.nodeFor(Span::of("B0")));
  TEST_ASSERT_EQUAL(10, s.port.nodeFor(Span::of("B1")));
  TEST_ASSERT_EQUAL(10, s.port.nodeFor(Span::of("B32")));
  // A line that doesn't parse teaches nothing.
  TEST_ASSERT_TRUE(sendLine(s.port, "CAPI,*,WHO?,A"));
  s.port.answered(s.bus.calls[s.bus.callCount - 1].slot, "CAPI,B0,CAPS,HERE", 17, false, 0);
  TEST_ASSERT_EQUAL(0, s.port.nodeFor(Span::of("B0")));
}

}  // namespace

void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_roll_call_and_requests);
  RUN_TEST(test_remembered_board_is_found_on_any_node);
  RUN_TEST(test_calls_wait_for_a_slot);
  RUN_TEST(test_lines_that_cant_be_sent);
  RUN_TEST(test_stray_answers_are_ignored);
  RUN_TEST(test_paging_stops_when_a_page_cant_be_asked);
  RUN_TEST(test_route_table_reuses_the_oldest_entry);
  return UNITY_END();
}
