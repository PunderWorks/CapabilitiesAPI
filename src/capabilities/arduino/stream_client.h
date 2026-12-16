#pragma once

// Connects a CapiClient to Arduino Streams, one per port. Thin: it sends lines,
// reads reply lines, and passes millis() to the client.
//
//   StreamClient<2> ports(streams);  // Stream* streams[2] = {&Serial1, &Serial2};
//   StaticCapiClient<16> client(2, ports, listener, esp_random());
//   ports.attach(client);
//   // in loop(): ports.poll();

#ifdef ARDUINO

#include <Arduino.h>

#include "capabilities/client.h"
#include "capabilities/line_reader.h"

namespace capabilities {

template <uint8_t Ports>
class StreamClient : public ClientLink {
 public:
  explicit StreamClient(Stream* const (&streams)[Ports]) : client_(nullptr) {
    for (uint8_t i = 0; i < Ports; ++i) streams_[i] = streams[i];
  }

  void attach(CapiClient& client) { client_ = &client; }

  void send(uint8_t port, const char* line, size_t size) override {
    if (port >= Ports) return;
    streams_[port]->write(line, size);
    streams_[port]->write('\n');
  }

  // Call from loop(). Reads what has arrived on every port, then lets the
  // client end rounds and time out requests.
  void poll() {
    if (client_ == nullptr) return;
    for (uint8_t port = 0; port < Ports; ++port) {
      while (streams_[port]->available() > 0) {
        ReplyLineReader& reader = readers_[port];
        if (reader.feed(static_cast<char>(streams_[port]->read()))) {
          client_->receive(port, reader.line(), reader.size(), millis());
        }
      }
    }
    client_->tick(millis());
  }

 private:
  Stream* streams_[Ports];
  ReplyLineReader readers_[Ports];
  CapiClient* client_;
};

}  // namespace capabilities

#endif  // ARDUINO
