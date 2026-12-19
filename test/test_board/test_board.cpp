// Board: answering requests from a board's description and handlers.

#include <stdio.h>
#include <string.h>
#include <unity.h>

#include "capabilities/board.h"
#include "capabilities/checksum.h"
#include "capabilities/line_reader.h"

using namespace capabilities;

namespace {

struct FakeServo {
  const char* channel;
  const char* flags;
  uint16_t closedUs;
  uint16_t openUs;
  char label[kMaxLabelLength + 1];
};

class FakeServos : public ServoHandler {
 public:
  FakeServo servos[3] = {
      {"M0", "P", 1000, 2000, "Panel 1"},
      {"M1", "M", 1500, 1500, "Holo"},
      {"M2", "", 2100, 900, "Arm"},
  };
  Result nextResult = Result::success();
  int calls = 0;
  char lastCall[64] = "";
  ServoMove lastMove = ServoMove();

  uint8_t servoCount() override { return 3; }
  void servoRecord(uint8_t index, ServoRecord& record) override {
    const FakeServo& s = servos[index];
    record.index = 99;  // the board puts in the right index
    record.channel = Span::of(s.channel);
    record.group = Span::of("Body");
    record.flags = Span::of(s.flags);
    record.closedUs = s.closedUs;
    record.openUs = s.openUs;
    record.speedMs = 500;
    record.state = ServoState::kIdle;
    record.label = Span::of(s.label);
  }
  Result setServo(uint8_t index, const Request& request) override {
    if (nextResult.ok && request.field == ServoField::kLabel) {
      memcpy(servos[index].label, request.text.data, request.text.size);
      servos[index].label[request.text.size] = '\0';
    }
    return record("set %u %s", index, servoFieldName(request.field));
  }
  Result moveServo(uint8_t index, const ServoMove& move) override {
    lastMove = move;
    return record("move %u %u", index, move.us);
  }
  Result homeServos() override { return record("home", 0, ""); }
  Result relaxServos(uint8_t index) override { return record("relax %u", index, ""); }
  Result resetServos(uint8_t index) override { return record("reset %u", index, ""); }
  Result saveServos() override { return record("save", 0, ""); }

 private:
  template <typename T>
  Result record(const char* format, unsigned index, T detail) {
    snprintf(lastCall, sizeof(lastCall), format, index, detail);
    ++calls;
    return nextResult;
  }
};

class FakeCommands : public CommandHandler {
 public:
  uint8_t commandCount() override { return 3; }
  void commandRecord(uint8_t index, CommandRecord& record, Span& description) override {
    static const char* const kCommands[] = {":OP01", ":SE01", "@1T5"};
    static const char* const kDescriptions[] = {"Open panel 1", "", "Scream, then stop"};
    record.command = Span::of(kCommands[index]);
    record.hasDuration = index == 1;
    record.durationMs = 2500;
    description = Span::of(kDescriptions[index]);
  }
};

class RichCommands : public CommandHandler {
 public:
  uint8_t commandCount() override { return 1; }
  void commandRecord(uint8_t, CommandRecord& record, Span& description) override {
    record.command = Span::of(":PP{height}");
    record.group = Span::of("Motion/Lifter");
    record.flags = Span::of("T");
    description = Span::of("Move lifter");
  }
  uint8_t commandArgCount(uint8_t) override { return 2; }
  void commandArg(uint8_t, uint8_t argIndex, CommandArgRecord& arg) override {
    if (argIndex == 0) {
      arg.name = Span::of("height");
      arg.type = ArgType::kInt;
      arg.hasMin = true;
      arg.min = 0;
      arg.hasMax = true;
      arg.max = 100;
      arg.defaultValue = Span::of("50");
      arg.detail = Span::of("%");
    } else {
      arg.name = Span::of("mode");
      arg.type = ArgType::kEnum;
      arg.flags = Span::of("O");
      arg.defaultValue = Span::of("norm");
      arg.detail = Span::of("norm|fast");
    }
  }
};

class FakeSystem : public SystemHandler {
 public:
  int stops = 0;
  int saves = 0;
  int resets = 0;
  int reboots = 0;
  Result nextResult = Result::success();

  Result stopBoard() override {
    ++stops;
    return nextResult;
  }
  Result saveBoard() override {
    ++saves;
    return nextResult;
  }
  Result resetBoard() override {
    ++resets;
    return nextResult;
  }
  Result rebootBoard() override {
    ++reboots;
    return nextResult;
  }
};

class FakeLights : public LightHandler {
 public:
  uint8_t power = 0;
  uint8_t bright = 50;
  uint32_t color = 0x00FF80;
  uint8_t mode = 1;
  bool lastRandom = false;
  int calls = 0;

  uint8_t lightCount() override { return 2; }
  void lightRecord(uint8_t index, LightRecord& record) override {
    if (index == 0) {
      record.group = Span::of("Body/DataPanel");
      record.flags = Span::of("PBCMR");
      record.state = power ? LightState::kOn : LightState::kOff;
      record.hasBrightness = true;
      record.brightness = bright;
      record.hasColor = true;
      record.color = color;
      record.hasMode = true;
      record.mode = mode;
      record.modeCount = 3;
      record.label = Span::of("Data Panel");
    } else {
      record.group = Span::of("Head/Periscope");
      record.flags = Span::of("PM");
      record.state = LightState::kOff;
      record.hasMode = true;
      record.mode = 0;
      record.modeCount = 2;
      record.label = Span::of("Light Kit");
    }
  }
  Span lightModeName(uint8_t, uint8_t modeIndex) override {
    static const char* const kNames[] = {"Off", "Obi Wan", "Sith"};
    return Span::of(kNames[modeIndex]);
  }
  Result setLightPower(uint8_t, bool on) override {
    ++calls;
    power = on ? 1 : 0;
    return Result::success();
  }
  Result setLightBrightness(uint8_t, uint8_t percent) override {
    ++calls;
    bright = percent;
    return Result::success();
  }
  Result setLightColor(uint8_t, uint32_t rgb) override {
    ++calls;
    color = rgb;
    return Result::success();
  }
  Result setLightMode(uint8_t, uint8_t modeIndex, bool random) override {
    ++calls;
    lastRandom = random;
    if (!random) mode = modeIndex;
    return Result::success();
  }
};

BoardDescription description(const char* text, uint8_t flags, const char* prefixes = nullptr) {
  return BoardDescription{"BOARDA", "Board A", "ESP32-C3", "2.0.0+g3d811a2", "2026-12-01", text, flags, prefixes};
}

// Every line of the answer to `request`, without checksums, joined by `|`.
// Empty lines show as `-`.
const char* ask(Board& board, const char* request, uint8_t from = 0) {
  static char lines[2048];
  lines[0] = '\0';
  char out[kReplyBufferSize];
  for (uint8_t index = from;; ++index) {
    Answer answer = board.answer(request, strlen(request), index, out, sizeof(out));
    if (lines[0]) strcat(lines, "|");
    if (answer.length == 0) {
      strcat(lines, "-");
    } else {
      TEST_ASSERT_EQUAL(strlen(out), answer.length);
      size_t body = 0;
      TEST_ASSERT_EQUAL(ChecksumStatus::kValid, checkChecksum(out, answer.length, body));
      strncat(lines, out, body);
    }
    if (!answer.more) break;
  }
  return lines;
}

FakeServos servos;
FakeCommands commands;

void test_roll_call(void) {
  Board board(description("", 0), &servos, &commands, 12);
  char out[kReplyBufferSize];
  const char who[] = "CAPI,*,WHO?,7";
  Answer answer = board.answer(who, strlen(who), 0, out, sizeof(out));
  TEST_ASSERT_TRUE(answer.rollCall);
  TEST_ASSERT_FALSE(answer.more);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CAPS,HERE,8,1,Board A,2.0.0+g3d811a2,2026-12-01,12",
                           ask(board, "CAPI,BOARDA,WHO?,8"));
  // A nonce is answered once, wherever its copies arrive.
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,WHO?,8"));
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,*,WHO?,8"));
  // Not on a later page.
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,*,WHO?,9", 1));
  // A WHO? to this board without a nonce.
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CAPS,ERR,WHO?,-,syntax", ask(board, "CAPI,BOARDA,WHO?"));
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,WHO?", 1));
  // Not for this board.
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,OTHER,WHO?,3"));
}

void test_discovery(void) {
  Board full(description("Panels, on a Maestro.", kOtaFlag | kCanFirmwareFlag | kWifiApFlag),
             &servos, &commands, 0);
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,0,0,Board A|"
      "CAPI,BOARDA,CAPS,DESC,Panels, on a Maestro.|"
      "CAPI,BOARDA,CAPS,CAP,SERVO,1,3|CAPI,BOARDA,CAPS,CAP,CMD,1,3|"
      "CAPI,BOARDA,CAPS,CAP,OTA,1|CAPI,BOARDA,CAPS,CAP,CANFW,1|CAPI,BOARDA,CAPS,CAP,WIFIAP,1|"
      "CAPI,BOARDA,CAPS,END",
      ask(full, "CAPI,BOARDA,CAPS?"));
  // Paging from the middle, and past the end.
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CAPS,CAP,WIFIAP,1|CAPI,BOARDA,CAPS,END",
                           ask(full, "CAPI,BOARDA,CAPS?", 6));
  TEST_ASSERT_EQUAL_STRING("-", ask(full, "CAPI,BOARDA,CAPS?", 8));

  Board bare(description(nullptr, 0), nullptr, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,0,0,Board A|CAPI,BOARDA,CAPS,END",
      ask(bare, "CAPI,BOARDA,CAPS?"));
  // A board without servos or commands doesn't answer for them.
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,LIST?,-,unknown", ask(bare, "CAPI,BOARDA,SERVO,LIST?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CMD,ERR,LIST?,-,unknown", ask(bare, "CAPI,BOARDA,CMD,LIST?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LASER,ERR,FIRE,-,unknown", ask(bare, "CAPI,BOARDA,LASER,FIRE"));
}

void test_command_prefixes(void) {
  // Spaces separate them, and up to kMaxPrefixes (16) are reported with optional flags.
  Board board(description(nullptr, 0,
                          "  DM: : * @ $ #AP 1 2 3 4 5 6 7 8 9 10 11 "),
              nullptr, nullptr, 0);
  board.setCommandPrefixFlags("I - W");
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,0,0,Board A|"
      "CAPI,BOARDA,CAPS,PREFIX,DM:,I|CAPI,BOARDA,CAPS,PREFIX,:|CAPI,BOARDA,CAPS,PREFIX,*,W|"
      "CAPI,BOARDA,CAPS,PREFIX,@|CAPI,BOARDA,CAPS,PREFIX,$|CAPI,BOARDA,CAPS,PREFIX,#AP|"
      "CAPI,BOARDA,CAPS,PREFIX,1|CAPI,BOARDA,CAPS,PREFIX,2|CAPI,BOARDA,CAPS,PREFIX,3|"
      "CAPI,BOARDA,CAPS,PREFIX,4|CAPI,BOARDA,CAPS,PREFIX,5|CAPI,BOARDA,CAPS,PREFIX,6|"
      "CAPI,BOARDA,CAPS,PREFIX,7|CAPI,BOARDA,CAPS,PREFIX,8|CAPI,BOARDA,CAPS,PREFIX,9|"
      "CAPI,BOARDA,CAPS,PREFIX,10|CAPI,BOARDA,CAPS,END",
      ask(board, "CAPI,BOARDA,CAPS?"));
  // One that breaks the rules is sent as nothing; the rest still go.
  Board bad(description(nullptr, 0, "BD: TOOLONGXXXXXXXXXX"), nullptr, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,0,0,Board A|"
      "CAPI,BOARDA,CAPS,PREFIX,BD:|-|CAPI,BOARDA,CAPS,END",
      ask(bad, "CAPI,BOARDA,CAPS?"));
  // Blank means none.
  Board blank(description(nullptr, 0, "   "), nullptr, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,0,0,Board A|CAPI,BOARDA,CAPS,END",
      ask(blank, "CAPI,BOARDA,CAPS?"));
}

void test_rich_commands_and_sys(void) {
  RichCommands rich;
  FakeSystem sys;
  Board board(description("", 0), nullptr, &rich, 10);
  board.setSystemHandler(&sys);
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,10,0,Board A|"
      "CAPI,BOARDA,CAPS,CAP,CMD,1,1|CAPI,BOARDA,CAPS,CAP,SYS,1|CAPI,BOARDA,CAPS,END",
      ask(board, "CAPI,BOARDA,CAPS?"));
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CMD,REC,0,,:PP{height},Motion/Lifter,T|"
      "CAPI,BOARDA,CMD,ARG,0,0,height,int,,0,100,50,%|"
      "CAPI,BOARDA,CMD,ARG,0,1,mode,enum,O,,,norm,norm|fast|"
      "CAPI,BOARDA,CMD,DESC,0,Move lifter|"
      "CAPI,BOARDA,CMD,END",
      ask(board, "CAPI,BOARDA,CMD,LIST?"));

  // SYS verbs: broadcast STOP is silent, unicast returns OK, RESET/SAVE update dirty/config_rev.
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,*,SYS,STOP"));
  TEST_ASSERT_EQUAL(1, sys.stops);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SYS,OK,STOP,-", ask(board, "CAPI,BOARDA,SYS,STOP"));
  TEST_ASSERT_EQUAL(2, sys.stops);
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,SYS,STOP", 1));
  TEST_ASSERT_EQUAL(2, sys.stops);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SYS,OK,RESET,-", ask(board, "CAPI,BOARDA,SYS,RESET"));
  TEST_ASSERT_EQUAL(11, board.configRev());
  TEST_ASSERT_TRUE(board.dirty());
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SYS,OK,SAVE,-", ask(board, "CAPI,BOARDA,SYS,SAVE"));
  TEST_ASSERT_FALSE(board.dirty());
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SYS,OK,REBOOT,-", ask(board, "CAPI,BOARDA,SYS,REBOOT"));
  TEST_ASSERT_EQUAL(1, sys.reboots);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SYS,ERR,LIST?,-,unknown", ask(board, "CAPI,BOARDA,SYS,LIST?"));
  sys.nextResult = Result::failure(ErrorReason::kInterlock);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SYS,ERR,STOP,-,interlock", ask(board, "CAPI,BOARDA,SYS,STOP"));
  // Broadcast STOP remains silent even if handler returns an error.
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,*,SYS,STOP"));
  // Default SystemHandler methods return unknown.
  class EmptySystem : public SystemHandler {};
  EmptySystem emptySys;
  board.setSystemHandler(&emptySys);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SYS,ERR,REBOOT,-,unknown", ask(board, "CAPI,BOARDA,SYS,REBOOT"));
}

void test_lights(void) {
  FakeLights lights;
  Board board(description("", 0), nullptr, nullptr, 5);
  board.setLightHandler(&lights);
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,5,0,Board A|"
      "CAPI,BOARDA,CAPS,CAP,LIGHT,1,2|CAPI,BOARDA,CAPS,END",
      ask(board, "CAPI,BOARDA,CAPS?"));
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,LIGHT,REC,0,Body/DataPanel,PBCMR,off,50,00FF80,1,3,Data Panel|"
      "CAPI,BOARDA,LIGHT,REC,1,Head/Periscope,PM,off,,,0,2,Light Kit|"
      "CAPI,BOARDA,LIGHT,END",
      ask(board, "CAPI,BOARDA,LIGHT,LIST?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,ERR,LIST?,2,index",
                           ask(board, "CAPI,BOARDA,LIGHT,LIST?,2"));
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,LIGHT,MODE,0,0,Off|CAPI,BOARDA,LIGHT,MODE,0,1,Obi Wan|"
      "CAPI,BOARDA,LIGHT,MODE,0,2,Sith|CAPI,BOARDA,LIGHT,END",
      ask(board, "CAPI,BOARDA,LIGHT,MODES?,0"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,ERR,MODES?,2,index",
                           ask(board, "CAPI,BOARDA,LIGHT,MODES?,2"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,OK,POWER,-",
                           ask(board, "CAPI,BOARDA,LIGHT,POWER,*,1*8E"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,OK,BRIGHT,0",
                           ask(board, "CAPI,BOARDA,LIGHT,BRIGHT,0,80"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,OK,COLOR,0",
                           ask(board, "CAPI,BOARDA,LIGHT,COLOR,0,FF00AA"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,OK,MODE,0",
                           ask(board, "CAPI,BOARDA,LIGHT,MODE,0,2"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,OK,MODE,0",
                           ask(board, "CAPI,BOARDA,LIGHT,MODE,0,R"));
  TEST_ASSERT_TRUE(lights.lastRandom);
  TEST_ASSERT_EQUAL(5, board.configRev());
  TEST_ASSERT_FALSE(board.dirty());
  // Zone 1 lacks flag R; mode 3 >= modeCount (3).
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,ERR,MODE,1,unknown",
                           ask(board, "CAPI,BOARDA,LIGHT,MODE,1,R"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,ERR,MODE,0,range",
                           ask(board, "CAPI,BOARDA,LIGHT,MODE,0,3"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,ERR,POWER,2,index",
                           ask(board, "CAPI,BOARDA,LIGHT,POWER,2,1"));
  // Write-once: line 1 does not repeat write.
  int calls = lights.calls;
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,LIGHT,POWER,0,0", 1));
  TEST_ASSERT_EQUAL(calls, lights.calls);
  // Default LightHandler returns unknown.
  class BareLights : public LightHandler {
   public:
    uint8_t lightCount() override { return 1; }
    void lightRecord(uint8_t, LightRecord& r) override {
      r.flags = Span::of("PBCMR");
      r.state = LightState::kOff;
      r.modeCount = 1;
    }
  };
  BareLights bare;
  board.setLightHandler(&bare);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,ERR,POWER,0,unknown",
                           ask(board, "CAPI,BOARDA,LIGHT,POWER,0,1"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,ERR,BRIGHT,0,unknown",
                           ask(board, "CAPI,BOARDA,LIGHT,BRIGHT,0,50"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,ERR,COLOR,0,unknown",
                           ask(board, "CAPI,BOARDA,LIGHT,COLOR,0,FFFFFF"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,LIGHT,ERR,MODE,0,unknown",
                           ask(board, "CAPI,BOARDA,LIGHT,MODE,0,0"));
}

class FakeAxes : public AxisHandler {
 public:
  int calls = 0;
  int32_t lastTarget = 0;
  int8_t lastVel = 0;
  bool hasSpeed = false;
  uint8_t speed = 0;
  uint8_t lastIndex = 0;
  Result nextResult = Result::success();

  uint8_t axisCount() override { return 3; }
  void axisRecord(uint8_t index, AxisRecord& r) override {
    if (index == 0) {
      r.group = Span::of("Head/Lift");
      r.flags = Span::of("H");
      r.unit = AxisUnit::kPercent;
      r.min = 0;
      r.max = 100;
      r.hasPos = true;
      r.pos = 25;
      r.state = AxisState::kIdle;
      r.label = Span::of("Lifter");
    } else if (index == 1) {
      r.group = Span::of("Head/Spin");
      r.flags = Span::of("HRVW");
      r.unit = AxisUnit::kDegrees;
      r.min = 0;
      r.max = 360;
      r.hasPos = false;
      r.state = AxisState::kUnhomed;
      r.label = Span::of("Rotary");
    } else {
      r.group = Span::of("Head/Auto");
      r.flags = Span::of("MHRV");
      r.unit = AxisUnit::kSteps;
      r.min = -100;
      r.max = 100;
      r.hasPos = true;
      r.pos = 0;
      r.state = AxisState::kHeld;
      r.label = Span::of("Auto");
    }
  }
  Result moveAxis(uint8_t index, int32_t target, bool hs, uint8_t s) override {
    ++calls;
    lastIndex = index;
    lastTarget = target;
    hasSpeed = hs;
    speed = s;
    return nextResult;
  }
  Result moveAxisRel(uint8_t index, int32_t delta, bool hs, uint8_t s) override {
    ++calls;
    lastIndex = index;
    lastTarget = delta;
    hasSpeed = hs;
    speed = s;
    return nextResult;
  }
  Result setAxisVelocity(uint8_t index, int8_t s) override {
    ++calls;
    lastIndex = index;
    lastVel = s;
    return nextResult;
  }
  Result homeAxis(uint8_t index) override {
    ++calls;
    lastIndex = index;
    return nextResult;
  }
  Result stopAxis(uint8_t index) override {
    ++calls;
    lastIndex = index;
    return nextResult;
  }
};

void test_axes(void) {
  FakeAxes axes;
  Board board(description("", 0), nullptr, nullptr, 5);
  board.setAxisHandler(&axes);
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,5,0,Board A|"
      "CAPI,BOARDA,CAPS,CAP,AXIS,1,3|CAPI,BOARDA,CAPS,END",
      ask(board, "CAPI,BOARDA,CAPS?"));
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,AXIS,REC,0,Head/Lift,H,pct,0,100,25,idle,Lifter|"
      "CAPI,BOARDA,AXIS,REC,1,Head/Spin,HRVW,deg,0,360,,unhomed,Rotary|"
      "CAPI,BOARDA,AXIS,REC,2,Head/Auto,MHRV,steps,-100,100,0,held,Auto|"
      "CAPI,BOARDA,AXIS,END",
      ask(board, "CAPI,BOARDA,AXIS,LIST?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,LIST?,3,index",
                           ask(board, "CAPI,BOARDA,AXIS,LIST?,3"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,OK,MOVE,0",
                           ask(board, "CAPI,BOARDA,AXIS,MOVE,0,80,50"));
  TEST_ASSERT_EQUAL(80, axes.lastTarget);
  TEST_ASSERT_TRUE(axes.hasSpeed);
  TEST_ASSERT_EQUAL(50, axes.speed);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,MOVE,0,range",
                           ask(board, "CAPI,BOARDA,AXIS,MOVE,0,101"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,REL,0,unknown",
                           ask(board, "CAPI,BOARDA,AXIS,REL,0,10"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,VEL,0,unknown",
                           ask(board, "CAPI,BOARDA,AXIS,VEL,0,20"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,OK,REL,1",
                           ask(board, "CAPI,BOARDA,AXIS,REL,1,-45,60"));
  TEST_ASSERT_EQUAL(-45, axes.lastTarget);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,OK,VEL,1",
                           ask(board, "CAPI,BOARDA,AXIS,VEL,1,-80"));
  TEST_ASSERT_EQUAL(-80, axes.lastVel);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,OK,HOME,0",
                           ask(board, "CAPI,BOARDA,AXIS,HOME,0"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,OK,HOME,-",
                           ask(board, "CAPI,BOARDA,AXIS,HOME,*"));
  TEST_ASSERT_EQUAL(kAllItems, axes.lastIndex);
  // Managed axis blocks MOVE/REL/VEL/HOME, but STOP still runs.
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,MOVE,2,managed",
                           ask(board, "CAPI,BOARDA,AXIS,MOVE,2,0"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,REL,2,managed",
                           ask(board, "CAPI,BOARDA,AXIS,REL,2,5"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,VEL,2,managed",
                           ask(board, "CAPI,BOARDA,AXIS,VEL,2,10"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,HOME,2,managed",
                           ask(board, "CAPI,BOARDA,AXIS,HOME,2"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,OK,STOP,2",
                           ask(board, "CAPI,BOARDA,AXIS,STOP,2"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,OK,STOP,-",
                           ask(board, "CAPI,BOARDA,AXIS,STOP,*"));
  // Interlock error propagates; config_rev/dirty unchanged.
  axes.nextResult = Result::failure(ErrorReason::kInterlock);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,MOVE,0,interlock",
                           ask(board, "CAPI,BOARDA,AXIS,MOVE,0,0"));
  TEST_ASSERT_EQUAL(5, board.configRev());
  TEST_ASSERT_FALSE(board.dirty());
  // Write-once: line 1 does not repeat write.
  int calls = axes.calls;
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,AXIS,STOP,*", 1));
  TEST_ASSERT_EQUAL(calls, axes.calls);
  // Out-of-range index.
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,MOVE,3,index",
                           ask(board, "CAPI,BOARDA,AXIS,MOVE,3,0"));
  // Default AxisHandler returns unknown.
  class BareAxes : public AxisHandler {
   public:
    uint8_t axisCount() override { return 1; }
    void axisRecord(uint8_t, AxisRecord& r) override {
      r.flags = Span::of("HRV");
      r.unit = AxisUnit::kPercent;
      r.min = 0;
      r.max = 100;
      r.state = AxisState::kIdle;
    }
  };
  BareAxes bare;
  board.setAxisHandler(&bare);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,MOVE,0,unknown",
                           ask(board, "CAPI,BOARDA,AXIS,MOVE,0,10"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,REL,0,unknown",
                           ask(board, "CAPI,BOARDA,AXIS,REL,0,10"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,VEL,0,unknown",
                           ask(board, "CAPI,BOARDA,AXIS,VEL,0,10"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,HOME,0,unknown",
                           ask(board, "CAPI,BOARDA,AXIS,HOME,0"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,AXIS,ERR,STOP,0,unknown",
                           ask(board, "CAPI,BOARDA,AXIS,STOP,0"));
}

class FakeTelem : public TelemHandler {
 public:
  uint8_t telemCount() override { return 2; }
  void telemRecord(uint8_t index, TelemRecord& r) override {
    if (index == 0) {
      r.group = Span::of("Power");
      r.key = Span::of("batt_v");
      r.type = TelemType::kDec;
      r.unit = Span::of("V");
      r.flags = Span::of("");
      r.value = Span::of("12.4");
      r.label = Span::of("Battery");
    } else {
      r.group = Span::of("Head/Switches");
      r.key = Span::of("limit_top");
      r.type = TelemType::kBool;
      r.unit = Span::of("");
      r.flags = Span::of("F");
      r.value = Span::of("1");
      r.label = Span::of("Top Limit");
    }
  }
};

class FakeParams : public ParamHandler {
 public:
  int calls = 0;
  char lastValue[24] = "";
  uint8_t lastIndex = 0;
  Result nextResult = Result::success();

  uint8_t paramCount() override { return 4; }
  void paramRecord(uint8_t index, ParamRecord& r) override {
    if (index == 0) {
      r.group = Span::of("Motor");
      r.key = Span::of("safe_h");
      r.type = ParamType::kInt;
      r.flags = Span::of("A");
      r.hasMin = true;
      r.min = 0;
      r.hasMax = true;
      r.max = 100;
      r.optCount = 0;
      r.value = Span::of("75");
      r.label = Span::of("Safe Height");
    } else if (index == 1) {
      r.group = Span::of("Motor");
      r.key = Span::of("gear");
      r.type = ParamType::kEnum;
      r.flags = Span::of("B");
      r.optCount = 2;
      r.value = Span::of("19:1");
      r.label = Span::of("Gear Ratio");
    } else if (index == 2) {
      r.group = Span::of("Safety");
      r.key = Span::of("expert");
      r.type = ParamType::kBool;
      r.flags = Span::of("");
      r.value = Span::of("0");
      r.label = Span::of("Expert");
    } else {
      r.group = Span::of("");
      r.key = Span::of("tag");
      r.type = ParamType::kStr;
      r.flags = Span::of("R");
      r.value = Span::of("BoardA");
      r.label = Span::of("Tag");
    }
  }
  Span paramOption(uint8_t, uint8_t optIndex) override {
    return optIndex == 0 ? Span::of("6.3:1") : Span::of("19:1");
  }
  Result setParam(uint8_t index, Span value) override {
    ++calls;
    lastIndex = index;
    memcpy(lastValue, value.data, value.size);
    lastValue[value.size] = '\0';
    return nextResult;
  }
  Result saveParams() override {
    ++calls;
    return nextResult;
  }
  Result resetParams(uint8_t index) override {
    ++calls;
    lastIndex = index;
    return nextResult;
  }
};

void test_telem_and_params(void) {
  FakeTelem telem;
  FakeParams params;
  Board board(description("", 0), nullptr, nullptr, 10);
  board.setTelemHandler(&telem);
  board.setParamHandler(&params);

  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,10,0,Board A|"
      "CAPI,BOARDA,CAPS,CAP,TELEM,1,2|CAPI,BOARDA,CAPS,CAP,PARAM,1,4|CAPI,BOARDA,CAPS,END",
      ask(board, "CAPI,BOARDA,CAPS?"));
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,TELEM,REC,0,Power,batt_v,dec,V,,12.4,Battery|"
      "CAPI,BOARDA,TELEM,REC,1,Head/Switches,limit_top,bool,,F,1,Top Limit|"
      "CAPI,BOARDA,TELEM,END",
      ask(board, "CAPI,BOARDA,TELEM,LIST?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,TELEM,ERR,LIST?,2,index",
                           ask(board, "CAPI,BOARDA,TELEM,LIST?,2"));
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,TELEM,VAL,0,,12.4|CAPI,BOARDA,TELEM,VAL,1,F,1|CAPI,BOARDA,TELEM,END",
      ask(board, "CAPI,BOARDA,TELEM,POLL?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,TELEM,VAL,1,F,1|CAPI,BOARDA,TELEM,END",
                           ask(board, "CAPI,BOARDA,TELEM,POLL?,1"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,TELEM,ERR,POLL?,2,index",
                           ask(board, "CAPI,BOARDA,TELEM,POLL?,2"));

  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,PARAM,REC,0,Motor,safe_h,int,A,0,100,0,75,Safe Height|"
      "CAPI,BOARDA,PARAM,REC,1,Motor,gear,enum,B,,,2,19:1,Gear Ratio|"
      "CAPI,BOARDA,PARAM,REC,2,Safety,expert,bool,,,,0,0,Expert|"
      "CAPI,BOARDA,PARAM,REC,3,,tag,str,R,,,0,BoardA,Tag|"
      "CAPI,BOARDA,PARAM,END",
      ask(board, "CAPI,BOARDA,PARAM,LIST?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,OPT,1,0,6.3:1|CAPI,BOARDA,PARAM,OPT,1,1,19:1|"
                           "CAPI,BOARDA,PARAM,END",
                           ask(board, "CAPI,BOARDA,PARAM,OPTS?,1"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,ERR,OPTS?,4,index",
                           ask(board, "CAPI,BOARDA,PARAM,OPTS?,4"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,OK,SET,0",
                           ask(board, "CAPI,BOARDA,PARAM,SET,0,50"));
  TEST_ASSERT_EQUAL_STRING("50", params.lastValue);
  TEST_ASSERT_EQUAL(11, board.configRev());
  TEST_ASSERT_TRUE(board.dirty());
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,ERR,SET,0,range",
                           ask(board, "CAPI,BOARDA,PARAM,SET,0,101"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,ERR,SET,0,syntax",
                           ask(board, "CAPI,BOARDA,PARAM,SET,0,abc"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,OK,SET,1",
                           ask(board, "CAPI,BOARDA,PARAM,SET,1,6.3:1"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,ERR,SET,1,range",
                           ask(board, "CAPI,BOARDA,PARAM,SET,1,99:1"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,OK,SET,2",
                           ask(board, "CAPI,BOARDA,PARAM,SET,2,1"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,ERR,SET,2,range",
                           ask(board, "CAPI,BOARDA,PARAM,SET,2,yes"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,ERR,SET,3,readonly",
                           ask(board, "CAPI,BOARDA,PARAM,SET,3,Other"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,OK,SAVE,-",
                           ask(board, "CAPI,BOARDA,PARAM,SAVE"));
  TEST_ASSERT_FALSE(board.dirty());
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,OK,RESET,-",
                           ask(board, "CAPI,BOARDA,PARAM,RESET,*"));
  TEST_ASSERT_EQUAL(kAllItems, params.lastIndex);
  TEST_ASSERT_TRUE(board.dirty());
  int calls = params.calls;
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,PARAM,RESET,*", 1));
  TEST_ASSERT_EQUAL(calls, params.calls);
  // Default ParamHandler returns unknown.
  class BareParams : public ParamHandler {
   public:
    uint8_t paramCount() override { return 1; }
    void paramRecord(uint8_t, ParamRecord& r) override {
      r.key = Span::of("k");
      r.type = ParamType::kStr;
    }
  };
  BareParams bare;
  board.setParamHandler(&bare);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,ERR,SET,0,unknown",
                           ask(board, "CAPI,BOARDA,PARAM,SET,0,hi"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,ERR,SAVE,-,unknown",
                           ask(board, "CAPI,BOARDA,PARAM,SAVE"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,PARAM,ERR,RESET,0,unknown",
                           ask(board, "CAPI,BOARDA,PARAM,RESET,0"));
}

class FakeWifiAp : public WifiApHandler {
 public:
  bool enabled = false;
  int calls = 0;
  Result nextResult = Result::success();

  void wifiApStatus(WifiApStatus& s) override {
    s.state = enabled ? WifiApState::kOn : WifiApState::kOff;
    s.ssid = Span::of("BoardA-AP");
    s.ip = enabled ? Span::of("192.168.4.1") : Span();
  }
  Result setWifiApEnabled(bool on) override {
    ++calls;
    if (nextResult.ok) enabled = on;
    return nextResult;
  }
};

void test_wifi_ap(void) {
  // Flag-only board advertises WIFIAP v1 and refuses requests with unknown.
  Board flagOnly(description("", kWifiApFlag), nullptr, nullptr, 3);
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,3,0,Board A|"
      "CAPI,BOARDA,CAPS,CAP,WIFIAP,1|CAPI,BOARDA,CAPS,END",
      ask(flagOnly, "CAPI,BOARDA,CAPS?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,WIFIAP,ERR,STATUS?,-,unknown",
                           ask(flagOnly, "CAPI,BOARDA,WIFIAP,STATUS?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,WIFIAP,ERR,ON,-,unknown",
                           ask(flagOnly, "CAPI,BOARDA,WIFIAP,ON"));

  // Controllable board advertises WIFIAP v2 once, even with kWifiApFlag set.
  FakeWifiAp wifiAp;
  Board board(description("", kOtaFlag | kWifiApFlag), nullptr, nullptr, 3);
  board.setWifiApHandler(&wifiAp);
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CAPS,HDR,1,ESP32-C3,2.0.0+g3d811a2,2026-12-01,3,0,Board A|"
      "CAPI,BOARDA,CAPS,CAP,WIFIAP,2|CAPI,BOARDA,CAPS,CAP,OTA,1|CAPI,BOARDA,CAPS,END",
      ask(board, "CAPI,BOARDA,CAPS?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,WIFIAP,STAT,off,BoardA-AP,|CAPI,BOARDA,WIFIAP,END",
                           ask(board, "CAPI,BOARDA,WIFIAP,STATUS?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,WIFIAP,OK,ON,-", ask(board, "CAPI,BOARDA,WIFIAP,ON"));
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,WIFIAP,STAT,on,BoardA-AP,192.168.4.1|CAPI,BOARDA,WIFIAP,END",
      ask(board, "CAPI,BOARDA,WIFIAP,STATUS?"));
  // Runtime-only: config_rev and dirty stay untouched.
  TEST_ASSERT_EQUAL(3, board.configRev());
  TEST_ASSERT_FALSE(board.dirty());
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,WIFIAP,OK,OFF,-", ask(board, "CAPI,BOARDA,WIFIAP,OFF"));
  TEST_ASSERT_FALSE(wifiAp.enabled);
  // Write-once on CAN: line 1 does not repeat toggle.
  int calls = wifiAp.calls;
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,WIFIAP,ON", 1));
  TEST_ASSERT_EQUAL(calls, wifiAp.calls);
  // Read-only default handler refuses ON/OFF with readonly.
  class ReadOnlyWifiAp : public WifiApHandler {
   public:
    void wifiApStatus(WifiApStatus& s) override {
      s.state = WifiApState::kOn;
      s.ssid = Span::of("ReadOnlyAP");
      s.ip = Span::of("192.168.4.1");
    }
  };
  ReadOnlyWifiAp ro;
  board.setWifiApHandler(&ro);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,WIFIAP,ERR,OFF,-,readonly",
                           ask(board, "CAPI,BOARDA,WIFIAP,OFF"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,WIFIAP,ERR,ON,-,readonly",
                           ask(board, "CAPI,BOARDA,WIFIAP,ON"));
}

void test_list_servos(void) {
  Board board(description("", 0), &servos, &commands, 0);
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,SERVO,REC,0,M0,Body,0,P,1000,2000,500,,idle,Panel 1|"
      "CAPI,BOARDA,SERVO,REC,1,M1,Body,0,M,1500,1500,500,,idle,Holo|"
      "CAPI,BOARDA,SERVO,REC,2,M2,Body,0,,2100,900,500,,idle,Arm|"
      "CAPI,BOARDA,SERVO,END",
      ask(board, "CAPI,BOARDA,SERVO,LIST?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,REC,2,M2,Body,0,,2100,900,500,,idle,Arm|CAPI,BOARDA,SERVO,END",
                           ask(board, "CAPI,BOARDA,SERVO,LIST?,2"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,LIST?,3,index", ask(board, "CAPI,BOARDA,SERVO,LIST?,3"));
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,SERVO,LIST?,3", 1));
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,SERVO,LIST?", 5));
}

void test_list_commands(void) {
  Board board(description("", 0), &servos, &commands, 0);
  TEST_ASSERT_EQUAL_STRING(
      "CAPI,BOARDA,CMD,REC,0,,:OP01|CAPI,BOARDA,CMD,DESC,0,Open panel 1|"
      "CAPI,BOARDA,CMD,REC,1,2500,:SE01|"
      "CAPI,BOARDA,CMD,REC,2,,@1T5|CAPI,BOARDA,CMD,DESC,2,Scream, then stop|"
      "CAPI,BOARDA,CMD,END",
      ask(board, "CAPI,BOARDA,CMD,LIST?"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CMD,REC,2,,@1T5|CAPI,BOARDA,CMD,DESC,2,Scream, then stop|CAPI,BOARDA,CMD,END",
                           ask(board, "CAPI,BOARDA,CMD,LIST?,2"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CMD,REC,1,2500,:SE01|CAPI,BOARDA,CMD,END",
                           ask(board, "CAPI,BOARDA,CMD,LIST?,1"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,CMD,ERR,LIST?,9,index", ask(board, "CAPI,BOARDA,CMD,LIST?,9"));
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,CMD,LIST?,9", 1));
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,CMD,LIST?", 6));
}

void test_writes(void) {
  FakeServos fake;
  Board board(description("", 0), &fake, nullptr, 65535);

  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,SET,0", ask(board, "CAPI,BOARDA,SERVO,SET,0,LABEL,Door"));
  TEST_ASSERT_EQUAL_STRING("set 0 LABEL", fake.lastCall);
  TEST_ASSERT_EQUAL_STRING("Door", fake.servos[0].label);
  // SET changes config_rev, which wraps, and sets dirty; SAVE clears dirty.
  TEST_ASSERT_EQUAL(0, board.configRev());
  TEST_ASSERT_TRUE(board.dirty());
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,SAVE,-", ask(board, "CAPI,BOARDA,SERVO,SAVE"));
  TEST_ASSERT_FALSE(board.dirty());
  TEST_ASSERT_EQUAL(0, board.configRev());
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,RESET,-", ask(board, "CAPI,BOARDA,SERVO,RESET,*"));
  TEST_ASSERT_EQUAL_STRING("reset 255", fake.lastCall);
  TEST_ASSERT_EQUAL(1, board.configRev());
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,RELAX,2", ask(board, "CAPI,BOARDA,SERVO,RELAX,2"));
  TEST_ASSERT_EQUAL_STRING("relax 2", fake.lastCall);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,HOME,-", ask(board, "CAPI,BOARDA,SERVO,HOME"));
  TEST_ASSERT_EQUAL_STRING("home", fake.lastCall);
  TEST_ASSERT_EQUAL(1, board.configRev());  // MOVE, HOME and RELAX change no setting

  // A write runs only at line 0, so a later page never repeats it.
  int calls = fake.calls;
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,SERVO,HOME", 1));
  TEST_ASSERT_EQUAL(calls, fake.calls);

  // Checks the board makes before calling the handler.
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,SET,3,index", ask(board, "CAPI,BOARDA,SERVO,SET,3,OPEN,1"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,MOVE,1,managed", ask(board, "CAPI,BOARDA,SERVO,MOVE,1,50%"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,SET,1,managed",
                           ask(board, "CAPI,BOARDA,SERVO,SET,1,SPEED,5"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,RELAX,5,index", ask(board, "CAPI,BOARDA,SERVO,RELAX,5"));
  TEST_ASSERT_EQUAL(calls, fake.calls);
  // A malformed request: ERR at line 0, nothing after.
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,MOVE,0,range", ask(board, "CAPI,BOARDA,SERVO,MOVE,0,101%"));
  TEST_ASSERT_EQUAL_STRING("-", ask(board, "CAPI,BOARDA,SERVO,MOVE,0,101%", 1));

  // The handler's own refusal.
  fake.nextResult = Result::failure(ErrorReason::kReadonly);
  uint16_t rev = board.configRev();
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,SET,0,readonly",
                           ask(board, "CAPI,BOARDA,SERVO,SET,0,GROUP,Head"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,RESET,0,readonly", ask(board, "CAPI,BOARDA,SERVO,RESET,0"));
  TEST_ASSERT_EQUAL(rev, board.configRev());
  fake.nextResult = Result::failure(ErrorReason::kStorage);
  board.settingsChanged();
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,SAVE,-,storage", ask(board, "CAPI,BOARDA,SERVO,SAVE"));
  TEST_ASSERT_TRUE(board.dirty());
}

void test_moves(void) {
  FakeServos fake;
  Board board(description("", 0), &fake, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,MOVE,0", ask(board, "CAPI,BOARDA,SERVO,MOVE,0,25%,300"));
  TEST_ASSERT_EQUAL(1250, fake.lastMove.us);
  TEST_ASSERT_TRUE(fake.lastMove.percent);
  TEST_ASSERT_EQUAL(25, fake.lastMove.percentValue);
  TEST_ASSERT_TRUE(fake.lastMove.hasMs);
  TEST_ASSERT_EQUAL(300, fake.lastMove.ms);
  TEST_ASSERT_EQUAL(MoveEasing::kLinear, fake.lastMove.easing);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,MOVE,0", ask(board, "CAPI,BOARDA,SERVO,MOVE,0,50%,,O"));
  TEST_ASSERT_FALSE(fake.lastMove.hasMs);
  TEST_ASSERT_EQUAL(MoveEasing::kEaseOut, fake.lastMove.easing);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,MOVE,0", ask(board, "CAPI,BOARDA,SERVO,MOVE,0,50%,130,B"));
  TEST_ASSERT_EQUAL(130, fake.lastMove.ms);
  TEST_ASSERT_EQUAL(MoveEasing::kBounceOut, fake.lastMove.easing);
  // Servo 2 is mounted the other way round: closed 2100, open 900.
  ask(board, "CAPI,BOARDA,SERVO,MOVE,2,100%");
  TEST_ASSERT_EQUAL(900, fake.lastMove.us);
  ask(board, "CAPI,BOARDA,SERVO,MOVE,2,0%");
  TEST_ASSERT_EQUAL(2100, fake.lastMove.us);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,MOVE,2", ask(board, "CAPI,BOARDA,SERVO,MOVE,2,900"));
  TEST_ASSERT_FALSE(fake.lastMove.percent);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,MOVE,2,range", ask(board, "CAPI,BOARDA,SERVO,MOVE,2,899"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,MOVE,2,range", ask(board, "CAPI,BOARDA,SERVO,MOVE,2,2101"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,MOVE,2", ask(board, "CAPI,BOARDA,SERVO,MOVE,2,2100"));
  // The board's own stop holds motion: MOVE and HOME are refused, RELAX still works.
  fake.nextResult = Result::failure(ErrorReason::kStopped);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,MOVE,2,stopped", ask(board, "CAPI,BOARDA,SERVO,MOVE,2,50%"));
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,HOME,-,stopped", ask(board, "CAPI,BOARDA,SERVO,HOME"));
  fake.nextResult = Result::success();
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,RELAX,-", ask(board, "CAPI,BOARDA,SERVO,RELAX,*"));
}

class RecordingServos : public FakeServos {
 public:
  uint16_t seenUs[3] = {0, 0, 0};

  Result moveServo(uint8_t index, const ServoMove& move) override {
    seenUs[index] = move.us;
    return FakeServos::moveServo(index, move);
  }
};

class BatchServos : public FakeServos {
 public:
  uint32_t lastMask = 0;
  int moveServosCalls = 0;
  ServoMove lastBatchMove = ServoMove();

  Result moveServos(uint32_t mask, const ServoMove& move) override {
    lastMask = mask;
    lastBatchMove = move;
    ++moveServosCalls;
    return nextResult;
  }
};

void test_moves_batch(void) {
  // Default ServoHandler::moveServos fallback converts % per servo.
  RecordingServos fallback;
  Board board(description("", 0), &fallback, nullptr, 0);
  // Mask 5 = servos 0 (1000..2000) and 2 (2100..900, reversed).
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,MOVES,-", ask(board, "CAPI,BOARDA,SERVO,MOVES,5,100%,,IO"));
  TEST_ASSERT_EQUAL(2, fallback.calls);
  TEST_ASSERT_EQUAL(2000, fallback.seenUs[0]);
  TEST_ASSERT_EQUAL(900, fallback.seenUs[2]);
  TEST_ASSERT_EQUAL(MoveEasing::kEaseInOut, fallback.lastMove.easing);
  // Shared µs target valid for both ends.
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,MOVES,-", ask(board, "CAPI,BOARDA,SERVO,MOVES,5,1500,200,I"));
  TEST_ASSERT_EQUAL(1500, fallback.seenUs[0]);
  TEST_ASSERT_EQUAL(1500, fallback.seenUs[2]);
  TEST_ASSERT_EQUAL(MoveEasing::kEaseIn, fallback.lastMove.easing);
  // Validation order & atomicity: no moveServo call when any check fails.
  int calls = fallback.calls;
  // Bit 3 is out of range (servoCount == 3) and bit 1 is managed -> index wins.
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,MOVES,-,index", ask(board, "CAPI,BOARDA,SERVO,MOVES,A,50%"));
  // Bit 1 is managed and 899 is out of range for servo 2 -> managed wins.
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,MOVES,-,managed", ask(board, "CAPI,BOARDA,SERVO,MOVES,6,899"));
  // 950 is valid for servo 2 (2100..900) but out of range for servo 0 (1000..2000) -> range.
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,MOVES,-,range", ask(board, "CAPI,BOARDA,SERVO,MOVES,5,950"));
  TEST_ASSERT_EQUAL(calls, fallback.calls);
  // Default fallback stops on first error and returns it.
  fallback.nextResult = Result::failure(ErrorReason::kStopped);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,MOVES,-,stopped", ask(board, "CAPI,BOARDA,SERVO,MOVES,5,50%"));
  TEST_ASSERT_EQUAL(calls + 1, fallback.calls);

  // Custom moveServos override receives one call with the full mask.
  BatchServos batch;
  Board batchBoard(description("", 0), &batch, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,OK,MOVES,-",
                           ask(batchBoard, "CAPI,BOARDA,SERVO,MOVES,5,75%,130,B"));
  TEST_ASSERT_EQUAL(1, batch.moveServosCalls);
  TEST_ASSERT_EQUAL_HEX32(0x5, batch.lastMask);
  TEST_ASSERT_TRUE(batch.lastBatchMove.percent);
  TEST_ASSERT_EQUAL(75, batch.lastBatchMove.percentValue);
  TEST_ASSERT_EQUAL(0, batch.lastBatchMove.us);
  TEST_ASSERT_TRUE(batch.lastBatchMove.hasMs);
  TEST_ASSERT_EQUAL(130, batch.lastBatchMove.ms);
  TEST_ASSERT_EQUAL(MoveEasing::kBounceOut, batch.lastBatchMove.easing);
  // Write-once on CAN: lineIndex == 1 does not run moveServos again.
  TEST_ASSERT_EQUAL_STRING("-", ask(batchBoard, "CAPI,BOARDA,SERVO,MOVES,5,50%", 1));
  TEST_ASSERT_EQUAL(1, batch.moveServosCalls);
  // Handler refusal propagates.
  batch.nextResult = Result::failure(ErrorReason::kStopped);
  TEST_ASSERT_EQUAL_STRING("CAPI,BOARDA,SERVO,ERR,MOVES,-,stopped",
                           ask(batchBoard, "CAPI,BOARDA,SERVO,MOVES,5,50%"));
}

void test_servo_math(void) {
  ServoRecord servo = ServoRecord();
  servo.closedUs = 2100;
  servo.openUs = 900;
  TEST_ASSERT_EQUAL(2100, percentToUs(servo, 0));
  TEST_ASSERT_EQUAL(1500, percentToUs(servo, 50));
  TEST_ASSERT_EQUAL(1488, percentToUs(servo, 51));  // 2100 - 612
  TEST_ASSERT_EQUAL(900, percentToUs(servo, 100));
  servo.closedUs = 1000;
  servo.openUs = 1003;
  TEST_ASSERT_EQUAL(1002, percentToUs(servo, 50));  // 1.5 rounds up
  // |Δus| / |open - closed| × speed_ms
  servo.openUs = 2000;
  TEST_ASSERT_EQUAL(250, moveDurationMs(servo, 1500, 1250, 1000));
  TEST_ASSERT_EQUAL(1000, moveDurationMs(servo, 1000, 2000, 1000));
  TEST_ASSERT_EQUAL(65535, moveDurationMs(servo, 0, 65535, 65535));
  servo.openUs = 1000;
  TEST_ASSERT_EQUAL(0, moveDurationMs(servo, 1000, 2000, 1000));
}

void test_unwritable_line(void) {
  // A handler that gives a field over its limit: that line is sent as nothing.
  FakeServos fake;
  strcpy(fake.servos[0].label, "Label=bad");
  Board board(description("", 0), &fake, nullptr, 0);
  TEST_ASSERT_EQUAL_STRING("-|CAPI,BOARDA,SERVO,END", ask(board, "CAPI,BOARDA,SERVO,LIST?,0"));
}

void test_answer_line(void) {
  // CAN's form: no NUL, a capacity, and `more` only with a line.
  Board board(description(nullptr, 0), nullptr, nullptr, 0);
  const char caps[] = "CAPI,BOARDA,CAPS?";
  char out[kMaxReplyLength];
  bool more = false;
  uint8_t size = board.answerLine(caps, strlen(caps), 0, out, sizeof(out), more);
  TEST_ASSERT_TRUE(size > 0);
  TEST_ASSERT_TRUE(more);
  TEST_ASSERT_EQUAL_MEMORY("CAPI,BOARDA,CAPS,HDR,", out, 21);
  size = board.answerLine(caps, strlen(caps), 1, out, sizeof(out), more);
  TEST_ASSERT_EQUAL(strlen("CAPI,BOARDA,CAPS,END*HH"), size);
  TEST_ASSERT_FALSE(more);
  // Past the end: no line.
  more = true;
  TEST_ASSERT_EQUAL(0, board.answerLine(caps, strlen(caps), 2, out, sizeof(out), more));
  TEST_ASSERT_FALSE(more);
  // A line that doesn't fit is not sent.
  more = true;
  TEST_ASSERT_EQUAL(0, board.answerLine(caps, strlen(caps), 0, out, 20, more));
  TEST_ASSERT_FALSE(more);
}

void test_line_reader(void) {
  LineReader reader;
  const char input[] = "\r\nCAPI,*,WHO?,7\r\n\nA\n";
  const char* lines[4];
  char copies[4][kRequestBufferSize];
  int count = 0;
  for (const char* c = input; *c; ++c) {
    if (reader.feed(*c)) {
      TEST_ASSERT_EQUAL(strlen(reader.line()), reader.size());
      strcpy(copies[count], reader.line());
      lines[count] = copies[count];
      ++count;
    }
  }
  TEST_ASSERT_EQUAL(2, count);
  TEST_ASSERT_EQUAL_STRING("CAPI,*,WHO?,7", lines[0]);
  TEST_ASSERT_EQUAL_STRING("A", lines[1]);

  // 63 characters make a line; 64 are dropped whole.
  for (size_t length = 63; length <= 64; ++length) {
    for (size_t i = 0; i < length; ++i) TEST_ASSERT_FALSE(reader.feed('x'));
    TEST_ASSERT_EQUAL(length == 63, reader.feed('\n'));
  }
  TEST_ASSERT_FALSE(reader.feed('y'));
  TEST_ASSERT_TRUE(reader.feed('\r'));
  TEST_ASSERT_EQUAL_STRING("y", reader.line());
}

}  // namespace

void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_roll_call);
  RUN_TEST(test_discovery);
  RUN_TEST(test_command_prefixes);
  RUN_TEST(test_rich_commands_and_sys);
  RUN_TEST(test_lights);
  RUN_TEST(test_axes);
  RUN_TEST(test_telem_and_params);
  RUN_TEST(test_wifi_ap);
  RUN_TEST(test_list_servos);
  RUN_TEST(test_list_commands);
  RUN_TEST(test_writes);
  RUN_TEST(test_moves);
  RUN_TEST(test_moves_batch);
  RUN_TEST(test_servo_math);
  RUN_TEST(test_unwritable_line);
  RUN_TEST(test_answer_line);
  RUN_TEST(test_line_reader);
  return UNITY_END();
}
