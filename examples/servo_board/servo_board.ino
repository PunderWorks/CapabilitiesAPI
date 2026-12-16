// A board that answers CAPI on its serial port: the roll call, discovery, and
// two servos and two commands (docs/serial.md).
//
// The servos are kept in RAM and only printed when they move, so the sketch
// runs on any board. A real board drives its servos in moveServo() and keeps
// their settings in its storage. Try it from a serial monitor (115200 baud,
// newline line ending):
//
//   CAPI,*,WHO?,7
//   CAPI,BOARDA,CAPS?
//   CAPI,BOARDA,SERVO,LIST?
//   CAPI,BOARDA,SERVO,MOVE,0,50%
//   CAPI,BOARDA,SERVO,SET,1,LABEL,Left Door
//   CAPI,BOARDA,CMD,LIST?
//
// CI compiles it for the ESP32-S3, the ESP32-C3 and the Arduino Uno.

#include <CapabilitiesAPI.h>
#include <string.h>

using namespace capabilities;

struct Servo {
  const char* channel;
  uint16_t closedUs;
  uint16_t openUs;
  uint16_t speedMs;
  char label[kMaxLabelLength + 1];
  uint16_t us;
  bool held;
};

static Servo servoTable[] = {
    {"D9", 1000, 2000, 500, "Panel", 1000, false},
    {"D10", 2000, 1100, 800, "Door", 2000, false},
};
static const uint8_t kServos = sizeof(servoTable) / sizeof(servoTable[0]);

class Servos : public ServoHandler {
 public:
  uint8_t servoCount() override { return kServos; }

  void servoRecord(uint8_t index, ServoRecord& record) override {
    const Servo& s = servoTable[index];
    record.channel = Span::of(s.channel);
    record.group = Span::of("Body");
    record.flags = Span::of(index == 0 ? "P" : "");  // servo 0 opens a panel
    record.closedUs = s.closedUs;
    record.openUs = s.openUs;
    record.speedMs = s.speedMs;
    record.state = s.held ? ServoState::kHeld : ServoState::kIdle;
    record.label = Span::of(s.label);
  }

  Result setServo(uint8_t index, const Request& request) override {
    Servo& s = servoTable[index];
    switch (request.field) {
      case ServoField::kClosed:
        s.closedUs = request.value;
        break;
      case ServoField::kOpen:
        s.openUs = request.value;
        break;
      case ServoField::kSpeed:
        s.speedMs = request.value;
        break;
      case ServoField::kLabel:
        memcpy(s.label, request.text.data, request.text.size);
        s.label[request.text.size] = '\0';
        break;
      default:  // this board has no acceleration control or groups to change
        return Result::failure(ErrorReason::kReadonly);
    }
    return Result::success();
  }

  Result moveServo(uint8_t index, const ServoMove& move) override {
    Servo& s = servoTable[index];
    s.us = move.us;
    s.held = true;
    Serial.print(F("# servo "));
    Serial.print(index);
    Serial.print(F(" to "));
    Serial.println(move.us);
    return Result::success();
  }

  Result homeServos() override {
    for (uint8_t i = 0; i < kServos; ++i) {
      servoTable[i].us = servoTable[i].closedUs;
      servoTable[i].held = true;
    }
    return Result::success();
  }

  Result relaxServos(uint8_t index) override {
    for (uint8_t i = 0; i < kServos; ++i) {
      if (index == kAllItems || index == i) servoTable[i].held = false;
    }
    return Result::success();
  }

  // This sketch keeps nothing across a reset, so these have nothing to do.
  Result resetServos(uint8_t) override { return Result::success(); }
  Result saveServos() override { return Result::failure(ErrorReason::kStorage); }
};

class Commands : public CommandHandler {
 public:
  uint8_t commandCount() override { return 2; }
  void commandRecord(uint8_t index, CommandRecord& record, Span& description) override {
    record.command = Span::of(index == 0 ? ":OP01" : ":CL01");
    description = Span::of(index == 0 ? "Open the panel" : "Close the panel");
  }
};

static Servos servos;
static Commands commands;
static const BoardDescription kDescription = {
    "BOARDA",            // id
    "Board A",           // name
    "Example",           // board type
    "0.1.0",             // firmware: a build script would add the commit
    "",                  // firmware date: a build script would set it
    "An example board.", // description
    0,                   // flag capabilities
    ":",                 // command prefixes: its commands start with ":"
};
static StreamBoard* serialLink = nullptr;

void setup() {
  Serial.begin(115200);
  randomSeed(analogRead(A0));
  // config_rev starts at a random value, since this sketch can't store it.
  static Board board(kDescription, &servos, &commands, static_cast<uint16_t>(random(65536)));
  static StreamBoard link(board, Serial);
  serialLink = &link;
}

void loop() { serialLink->poll(); }
