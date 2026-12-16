// A board that answers CAPI on CAN and on its serial port with one Board:
// the roll call, discovery and two commands. CAN uses PunderCAN's
// punderworks.capi.Exchange service (docs/serial.md#can).
//
// Needs PunderCAN in the sketch's dependencies. Wire a CAN transceiver to
// TX_PIN / RX_PIN and pick a free node ID.
//
// CI compiles it for the ESP32-S3 and the ESP32-C3.

#include <CapabilitiesAPI.h>
#include <capabilities/pundercan/exchange.h>
#include <punder_can/esp32/esp32_twai_bus.h>
#include <punder_can/static_node.h>

using namespace capabilities;

static const int TX_PIN = 5;
static const int RX_PIN = 4;
static const uint8_t NODE_ID = 100;

class Commands : public CommandHandler {
 public:
  uint8_t commandCount() override { return 2; }
  void commandRecord(uint8_t index, CommandRecord& record, Span& description) override {
    record.command = Span::of(index == 0 ? ":OP01" : ":CL01");
    description = Span::of(index == 0 ? "Open the panel" : "Close the panel");
  }
};

static Commands commands;
static const BoardDescription kDescription = {
    "BOARDA", "Board A", "Example", "0.1.0", "", "An example board on CAN.", 0,
    ":",  // command prefixes: its commands start with ":"
};

static punder_can::Esp32TwaiBus bus;
static punder_can::SmallNode node;
static StreamBoard* serialLink = nullptr;

void setup() {
  Serial.begin(115200);
  // config_rev starts at a random value, since this sketch can't store it.
  static Board theBoard(kDescription, nullptr, &commands, static_cast<uint16_t>(esp_random()));
  static StreamBoard link(theBoard, Serial);
  static PunderCanBoard canLink(theBoard);
  serialLink = &link;

  if (!canLink.attach(node)) Serial.println("# CAN: no room for the CAPI handler");
  punder_can::Esp32TwaiConfig cfg;
  cfg.txPin = TX_PIN;
  cfg.rxPin = RX_PIN;
  if (!bus.begin(cfg)) {
    Serial.println("# CAN: driver failed to start");
    return;
  }
  node.start(NODE_ID, &bus, millis());
}

void loop() {
  serialLink->poll();
  uint32_t now = millis();
  bus.service(now);
  CanardCANFrame frame;
  while (bus.receive(&frame)) node.onFrame(frame, now);
  node.tick(now);
}
