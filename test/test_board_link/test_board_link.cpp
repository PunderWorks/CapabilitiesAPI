// BoardLink: portable multi-path paced responder for Board.

#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "capabilities/board_link.h"
#include "capabilities/checksum.h"

using namespace capabilities;

namespace {

class FakeCommands : public CommandHandler {
 public:
  uint8_t commandCount() override { return 2; }
  void commandRecord(uint8_t index, CommandRecord& record, Span& description) override {
    static const char* const kCommands[] = {":OP01", ":CL01"};
    record.command = Span::of(kCommands[index]);
    record.hasDuration = false;
    record.durationMs = 0;
    description = Span();
  }
};

class FakeSink : public BoardLinkSink {
 public:
  uint32_t now = 0;
  uint16_t delay = 0;
  int sendBudget = 1000;
  bool customPaths = false;
  struct Sent {
    uint8_t origin;
    char body[kReplyBufferSize];
  };
  Sent sent[16];
  int count = 0;

  uint32_t nowMs() override { return now; }
  bool canSend(uint8_t) override { return sendBudget > 0; }
  void send(uint8_t origin, const char* line, size_t size) override {
    if (sendBudget < 1000) --sendBudget;
    size_t bodySize = 0;
    TEST_ASSERT_EQUAL(ChecksumStatus::kValid, checkChecksum(line, size, bodySize));
    Sent& s = sent[count++];
    s.origin = origin;
    memcpy(s.body, line, bodySize);
    s.body[bodySize] = '\0';
  }
  uint16_t rollCallDelay() override { return delay; }
  uint8_t pathOf(uint8_t origin) const override {
    if (customPaths) return static_cast<uint8_t>(origin + 1);
    return origin == 0 ? 1 : 2;
  }

  void clear() { count = 0; }
};

BoardDescription makeDescription() {
  return BoardDescription{"BOARDA", "Board A", "ESP32-C3", "0.4.0", "", "", 0, nullptr};
}

void test_is_capi_and_non_capi(void) {
  FakeCommands commands;
  Board board(makeDescription(), nullptr, &commands, 7);
  FakeSink sink;
  BoardLink link(board, sink);

  TEST_ASSERT_FALSE(BoardLink::isCapi(nullptr));
  TEST_ASSERT_FALSE(BoardLink::isCapi(nullptr, 10));
  TEST_ASSERT_FALSE(BoardLink::isCapi("CAPI", 4));
  TEST_ASSERT_FALSE(BoardLink::isCapi("DM:OPEN"));
  TEST_ASSERT_TRUE(BoardLink::isCapi("CAPI,"));
  TEST_ASSERT_TRUE(BoardLink::isCapi("CAPI,*", 6));

  TEST_ASSERT_FALSE(link.handle(nullptr, 0));
  TEST_ASSERT_FALSE(link.handle("DM:OPEN", 0));
  // Wrong board is still a CAPI frame (returns true) and sends nothing.
  TEST_ASSERT_TRUE(link.handle("CAPI,OTHER,CAPS?", 0));
  // Oversized CAPI frame is ignored (returns true) and sends nothing.
  const char* tooLong = "CAPI,BOARDA,SERVO,SET,0,LABEL,This label is definitely way too long for a request";
  TEST_ASSERT_TRUE(link.handle(tooLong, 0));
  TEST_ASSERT_EQUAL(0, sink.count);
  TEST_ASSERT_EQUAL(BoardLink::kNoPath, link.activePath());
  TEST_ASSERT_FALSE(link.herePending());
  TEST_ASSERT_FALSE(link.replying());
}

void test_roll_call_delay_and_active_path(void) {
  FakeCommands commands;
  Board board(makeDescription(), nullptr, &commands, 7);
  FakeSink sink;
  sink.now = UINT32_MAX - 100;
  sink.delay = 999;  // clamped to 250 ms
  BoardLink link(board, sink);

  TEST_ASSERT_EQUAL_STRING("BOARDA", board.boardId());
  TEST_ASSERT_EQUAL(kCmdCapability, board.capabilities());

  // First WHO? arrives on mesh origin 5.
  TEST_ASSERT_TRUE(link.handle("CAPI,*,WHO?,1", 5));
  TEST_ASSERT_EQUAL(2, link.activePath());
  TEST_ASSERT_TRUE(link.herePending());
  TEST_ASSERT_EQUAL(0, sink.count);

  // Duplicate nonce on serial (origin 0) is ignored and leaves HERE intact.
  TEST_ASSERT_TRUE(link.handle("CAPI,*,WHO?,1", 0));
  TEST_ASSERT_EQUAL(2, link.activePath());
  TEST_ASSERT_TRUE(link.herePending());

  // 249 ms elapsed across uint32_t wraparound: still waiting.
  sink.now += 249;
  link.poll();
  TEST_ASSERT_TRUE(link.herePending());

  // 250 ms elapsed: HERE goes out on origin 5.
  sink.now += 1;
  link.poll();
  TEST_ASSERT_FALSE(link.herePending());
  TEST_ASSERT_EQUAL(1, sink.count);
  TEST_ASSERT_EQUAL(5, sink.sent[0].origin);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CAPS,HERE,1,1,Board A,0.4.0,,7", sink.sent[0].body);

  // Non-WHO? from serial (path 1) is blocked while mesh (path 2) is active.
  TEST_ASSERT_TRUE(link.handle("CAPI,BOARDA,CAPS?", 0));
  TEST_ASSERT_EQUAL(1, sink.count);

  // New WHO? on serial switches the active path.
  sink.delay = 0;
  TEST_ASSERT_TRUE(link.handle("CAPI,BOARDA,WHO?,2", 0));
  TEST_ASSERT_EQUAL(1, link.activePath());
  TEST_ASSERT_FALSE(link.herePending());
  TEST_ASSERT_EQUAL(2, sink.count);
  TEST_ASSERT_EQUAL(0, sink.sent[1].origin);

  // Malformed WHO? on another path answers ERR and keeps the active path.
  TEST_ASSERT_TRUE(link.handle("CAPI,BOARDA,WHO?", 5));
  TEST_ASSERT_EQUAL(1, link.activePath());
  TEST_ASSERT_EQUAL(3, sink.count);
  TEST_ASSERT_EQUAL(5, sink.sent[2].origin);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CAPS,ERR,WHO?,-,syntax", sink.sent[2].body);
}

void test_accepts_before_first_roll_call(void) {
  FakeCommands commands;
  Board board(makeDescription(), nullptr, &commands, 0);
  FakeSink sink;
  BoardLink link(board, sink);

  Request r = Request();
  TEST_ASSERT_EQUAL(RequestStatus::kOk, board.parse("CAPI,BOARDA,CAPS?", 17, r));
  TEST_ASSERT_TRUE(link.accepts(r, 0));
  TEST_ASSERT_TRUE(link.accepts(r, 3));
  TEST_ASSERT_TRUE(link.handle("CAPI,BOARDA,CAPS?", 3));
  TEST_ASSERT_EQUAL(3, sink.sent[0].origin);
  TEST_ASSERT_EQUAL(BoardLink::kNoPath, link.activePath());
}

void test_paced_multiline_and_supersede(void) {
  FakeCommands commands;
  Board board(makeDescription(), nullptr, &commands, 7);
  FakeSink sink;
  sink.sendBudget = 1;
  BoardLink link(board, sink);

  TEST_ASSERT_TRUE(link.handle("CAPI,BOARDA,CMD,LIST?", 0));
  TEST_ASSERT_TRUE(link.replying());
  TEST_ASSERT_EQUAL(1, sink.count);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CMD,REC,0,,:OP01", sink.sent[0].body);

  // Duplicate WHO? while replying leaves reply intact.
  sink.delay = 0;
  TEST_ASSERT_TRUE(link.handle("CAPI,*,WHO?,7", 0));
  TEST_ASSERT_TRUE(link.herePending());
  sink.sendBudget = 1;
  link.poll();  // flushes HERE first
  TEST_ASSERT_FALSE(link.herePending());
  TEST_ASSERT_TRUE(link.replying());
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CAPS,HERE,7,1,Board A,0.4.0,,7", sink.sent[1].body);
  TEST_ASSERT_TRUE(link.handle("CAPI,*,WHO?,7", 0));
  TEST_ASSERT_TRUE(link.replying());

  // Flush remaining lines one at a time.
  sink.sendBudget = 1;
  link.poll();
  TEST_ASSERT_TRUE(link.replying());
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CMD,REC,1,,:CL01", sink.sent[2].body);
  sink.sendBudget = 1;
  link.poll();
  TEST_ASSERT_FALSE(link.replying());
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CMD,END", sink.sent[3].body);

  // Supersede an in-flight reply with a new request on the active path.
  sink.clear();
  sink.sendBudget = 1;
  TEST_ASSERT_TRUE(link.handle("CAPI,BOARDA,CMD,LIST?", 0));
  TEST_ASSERT_TRUE(link.replying());
  sink.sendBudget = 10;
  TEST_ASSERT_TRUE(link.handle("CAPI,BOARDA,CMD,LIST?,1", 0));
  TEST_ASSERT_FALSE(link.replying());
  TEST_ASSERT_EQUAL(3, sink.count);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CMD,REC,0,,:OP01", sink.sent[0].body);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CMD,REC,1,,:CL01", sink.sent[1].body);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CMD,END", sink.sent[2].body);
}

void test_path_lost_and_custom_paths(void) {
  FakeCommands commands;
  Board board(makeDescription(), nullptr, &commands, 0);
  FakeSink sink;
  sink.customPaths = true;
  sink.delay = 10;
  sink.sendBudget = 0;
  BoardLink link(board, sink);

  TEST_ASSERT_TRUE(link.handle("CAPI,*,WHO?,1", 2));
  TEST_ASSERT_EQUAL(3, link.activePath());
  TEST_ASSERT_TRUE(link.herePending());
  TEST_ASSERT_TRUE(link.handle("CAPI,BOARDA,CMD,LIST?", 2));
  TEST_ASSERT_TRUE(link.replying());

  // Losing an unrelated path changes nothing.
  link.pathLost(1);
  TEST_ASSERT_EQUAL(3, link.activePath());
  TEST_ASSERT_TRUE(link.herePending());
  TEST_ASSERT_TRUE(link.replying());

  // Losing path 3 clears everything on it.
  link.pathLost(3);
  TEST_ASSERT_EQUAL(BoardLink::kNoPath, link.activePath());
  TEST_ASSERT_FALSE(link.herePending());
  TEST_ASSERT_FALSE(link.replying());
}

class FakeSystem : public SystemHandler {
 public:
  int stops = 0;
  Result stopBoard() override {
    ++stops;
    return Result::success();
  }
};

void test_single_line_reply_pacing(void) {
  FakeCommands commands;
  Board board(makeDescription(), nullptr, &commands, 0);
  FakeSink sink;
  sink.sendBudget = 0;
  BoardLink link(board, sink);

  TEST_ASSERT_TRUE(link.handle("CAPI,BOARDA,CMD,LIST?,99", 0));
  TEST_ASSERT_TRUE(link.replying());
  sink.sendBudget = 1;
  link.poll();
  TEST_ASSERT_FALSE(link.replying());
  TEST_ASSERT_EQUAL(1, sink.count);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CMD,ERR,LIST?,99,index", sink.sent[0].body);
}

void test_broadcast_sys_stop_accepted_on_any_path(void) {
  FakeCommands commands;
  FakeSystem sys;
  Board board(makeDescription(), nullptr, &commands, 0);
  board.setSystemHandler(&sys);
  FakeSink sink;
  sink.delay = 0;
  BoardLink link(board, sink);

  // Lock active path to serial (origin 0).
  TEST_ASSERT_TRUE(link.handle("CAPI,*,WHO?,1", 0));
  TEST_ASSERT_EQUAL(1, link.activePath());
  sink.clear();

  // Broadcast SYS,STOP from inactive mesh path (origin 5) still executes silently.
  TEST_ASSERT_TRUE(link.handle("CAPI,*,SYS,STOP", 5));
  TEST_ASSERT_EQUAL(1, sys.stops);
  TEST_ASSERT_EQUAL(0, sink.count);
  TEST_ASSERT_EQUAL(1, link.activePath());
}

}  // namespace

void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_is_capi_and_non_capi);
  RUN_TEST(test_roll_call_delay_and_active_path);
  RUN_TEST(test_accepts_before_first_roll_call);
  RUN_TEST(test_paced_multiline_and_supersede);
  RUN_TEST(test_path_lost_and_custom_paths);
  RUN_TEST(test_single_line_reply_pacing);
  RUN_TEST(test_broadcast_sys_stop_accepted_on_any_path);
  return UNITY_END();
}
