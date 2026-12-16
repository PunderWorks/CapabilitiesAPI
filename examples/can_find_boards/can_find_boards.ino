// A controller that finds the CAPI boards on CAN with a roll call, then pings
// them every 10 seconds and prints what changed on Serial.
//
// The client has one port, CAN. A controller with serial ports too gives
// them other port numbers, and its ClientLink passes each line to the right
// one. Needs PunderCAN in the sketch's dependencies. Wire a CAN transceiver
// to TX_PIN / RX_PIN and pick a free node ID.
//
// CI compiles it for the ESP32-S3 and the ESP32-C3.

#include <CapabilitiesAPI.h>
#include <capabilities/pundercan/exchange.h>
#include <punder_can/esp32/esp32_twai_bus.h>
#include <punder_can/static_node.h>

using namespace capabilities;

static const int TX_PIN = 5;
static const int RX_PIN = 4;
static const uint8_t NODE_ID = 10;
static const uint8_t kCanPort = 0;

static uint32_t nowMs() { return millis(); }

static punder_can::Esp32TwaiBus bus;
static punder_can::SmallNode node;
static PunderCanClientPort* can = nullptr;

class Link : public ClientLink {
 public:
  void send(uint8_t port, const char* line, size_t size) override {
    if (port == kCanPort) can->send(line, size);
  }
};

class Report : public ClientListener {
 public:
  void boardSeen(uint8_t board, BoardChange change) override {
    static const char* const kChanges[] = {"unchanged", "new", "reflashed", "settings changed"};
    Serial.printf("# %s %s\n", client->board(board).id, kChanges[static_cast<uint8_t>(change)]);
  }
  void duplicateId(uint8_t board) override {
    Serial.printf("# two boards use the id %s\n", client->board(board).id);
  }
  void notReporting(uint8_t board) override {
    Serial.printf("# not reporting: %s\n", client->board(board).id);
  }
  void rollCallDone() override { Serial.println("# roll call done"); }

  CapiClient* client = nullptr;
};

static Link ports;
static Report report;
static CapiClient* client = nullptr;
static uint32_t lastPing = 0;
static bool started = false;

void setup() {
  Serial.begin(115200);
  // A random nonce seed, so boards don't ignore a restarted controller's roll call.
  static StaticCapiClient<8> theClient(1, ports, report, esp_random());
  static PunderCanClientPort canPort(node, theClient, kCanPort, nowMs);
  client = &theClient;
  can = &canPort;
  report.client = client;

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
  uint32_t now = millis();
  bus.service(now);
  CanardCANFrame frame;
  while (bus.receive(&frame)) node.onFrame(frame, now);
  node.tick(now);
  client->tick(now);

  // Give the node table a moment to fill from NodeStatus, then roll call.
  if (!started && now > 3000) {
    started = true;
    client->startRollCall(now);
  }
  if (started && !client->rollCallRunning() && now - lastPing >= 10000) {
    lastPing = now;
    for (uint8_t i = 0; i < client->boardCount(); ++i) client->ping(i, now);
  }
}
