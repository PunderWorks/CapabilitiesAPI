// A controller that finds the CAPI boards on its serial port with a roll call,
// then pings them every 10 seconds and reports what changed.
//
// It uses one port, Serial, for CAPI and prints what it finds as `#` lines,
// which boards ignore. A controller with more ports lists more Streams, e.g.
// {&Serial1, &Serial2} with StreamClient<2>.
//
// CI compiles it for the ESP32-S3, the ESP32-C3 and the Arduino Uno.

#include <CapabilitiesAPI.h>

using namespace capabilities;

static Stream* const kPorts[] = {&Serial};
static StreamClient<1> ports(kPorts);

class Report : public ClientListener {
 public:
  void boardSeen(uint8_t board, BoardChange change) override {
    static const char* const kChanges[] = {"unchanged", "new", "reflashed", "settings changed"};
    Serial.print(F("# "));
    Serial.print(client->board(board).id);
    Serial.print(' ');
    Serial.println(kChanges[static_cast<uint8_t>(change)]);
  }
  void duplicateId(uint8_t board) override {
    Serial.print(F("# two boards use the id "));
    Serial.println(client->board(board).id);
  }
  void notReporting(uint8_t board) override {
    Serial.print(F("# not reporting: "));
    Serial.println(client->board(board).id);
  }
  void rollCallDone() override { Serial.println(F("# roll call done")); }

  CapiClient* client = nullptr;
};

static Report report;
static CapiClient* client = nullptr;
static uint32_t lastPing = 0;

void setup() {
  Serial.begin(115200);
  randomSeed(analogRead(A0));
  // A random nonce seed, so boards don't ignore a restarted controller's roll call.
  static StaticCapiClient<4> theClient(1, ports, report, static_cast<uint32_t>(random(1000000)));
  client = &theClient;
  report.client = client;
  ports.attach(theClient);
  client->startRollCall(millis());
}

void loop() {
  ports.poll();
  if (!client->rollCallRunning() && millis() - lastPing >= 10000) {
    lastPing = millis();
    for (uint8_t i = 0; i < client->boardCount(); ++i) client->ping(i, lastPing);
  }
}
