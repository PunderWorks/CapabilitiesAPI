#pragma once

// Thin Arduino/ESP32 adapter serving a Board over a WCB ESP-NOW mesh
// (WCB_Client) and an optional serial Stream via BoardLink.
//
// Header-only, and not included by CapabilitiesAPI.h: include it from a
// sketch that has WCB_Client in its dependencies.
//
// Usage:
//   WcbBoardLink<> capi(board, wcb, &Serial);
//   // In WCB command callback (safe from WiFi RX task on ESP32):
//   if (capi.enqueueMesh(senderID, command)) return;
//   // In loop():
//   capi.poll();

#ifdef ARDUINO

#include <Arduino.h>
#include <WCB_Client.h>
#include <string.h>

#ifdef ESP32
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#endif

#include "capabilities/board.h"
#include "capabilities/board_link.h"
#include "capabilities/line_reader.h"

namespace capabilities {

template <uint8_t QueueDepth = 8>
class WcbBoardLink : private BoardLinkSink {
  static_assert(QueueDepth > 0, "QueueDepth must be at least 1");

 public:
  static constexpr uint8_t kSerialOrigin = 0;
  static constexpr uint8_t kSerialPath = 1;
  static constexpr uint8_t kMeshPath = 2;
  static constexpr uint32_t kDefaultMeshSpacingMs = 10;

  WcbBoardLink(Board& board, WCB_Client& wcb, Stream* serial = nullptr,
               uint32_t meshSpacingMs = kDefaultMeshSpacingMs)
      : link_(board, *this),
        wcb_(wcb),
        serial_(serial),
        meshSpacingMs_(meshSpacingMs),
        meshReady_(false),
        lastMeshSendMs_(0),
        head_(0),
        tail_(0),
        count_(0) {}

  // Marks the WCB mesh ready or unavailable. Transitioning from true to false
  // cancels any pending HERE or in-flight reply on the mesh path and clears
  // it as the active path.
  void setMeshReady(bool ready) {
    if (meshReady_ && !ready) link_.pathLost(kMeshPath);
    meshReady_ = ready;
  }

  bool meshReady() const { return meshReady_; }

  // Queues an incoming WCB mesh line if it starts with "CAPI,". Trims
  // trailing CR/LF. Safe to call from WCB_Client's ESP-NOW RX callback on
  // ESP32. Returns true when the line was a CAPI frame (even if dropped due
  // to length or a full queue) so callers skip normal command dispatch.
  bool enqueueMesh(uint8_t senderId, const char* line) {
    if (line == nullptr) return false;
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) --len;
    if (!BoardLink::isCapi(line, len)) return false;
    if (len > kMaxRequestLength) return true;

#ifdef ESP32
    portENTER_CRITICAL(&mux_);
#endif
    if (count_ < QueueDepth) {
      QueuedLine& item = queue_[tail_];
      item.sender = senderId;
      item.len = static_cast<uint8_t>(len);
      memcpy(item.line, line, len);
      item.line[len] = '\0';
      tail_ = static_cast<uint8_t>((tail_ + 1) % QueueDepth);
      ++count_;
    }
#ifdef ESP32
    portEXIT_CRITICAL(&mux_);
#endif
    return true;
  }

  bool handleSerial(const char* line, size_t size) {
    return link_.handle(line, size, kSerialOrigin);
  }

  bool handleSerial(const char* line) { return link_.handle(line, kSerialOrigin); }

  void feedSerial(char ch) {
    if (reader_.feed(ch)) link_.handle(reader_.line(), reader_.size(), kSerialOrigin);
  }

  // Drains queued mesh CAPI lines and optional serial Stream input, then
  // flushes due HERE and paced reply lines.
  void poll() {
    QueuedLine item;
    while (popMesh(item)) link_.handle(item.line, item.len, item.sender);
    if (serial_ != nullptr) {
      while (serial_->available() > 0) feedSerial(static_cast<char>(serial_->read()));
    }
    link_.poll();
  }

  BoardLink& link() { return link_; }
  const BoardLink& link() const { return link_; }

 private:
  struct QueuedLine {
    uint8_t sender;
    uint8_t len;
    char line[kRequestBufferSize];
  };

  bool popMesh(QueuedLine& out) {
    bool found = false;
#ifdef ESP32
    portENTER_CRITICAL(&mux_);
#endif
    if (count_ > 0) {
      out = queue_[head_];
      head_ = static_cast<uint8_t>((head_ + 1) % QueueDepth);
      --count_;
      found = true;
    }
#ifdef ESP32
    portEXIT_CRITICAL(&mux_);
#endif
    return found;
  }

  uint32_t nowMs() override { return millis(); }

  uint16_t rollCallDelay() override {
#ifdef ESP32
    return static_cast<uint16_t>(esp_random() % (BoardLink::kMaxRollCallDelayMs + 1));
#else
    return static_cast<uint16_t>(random(0, BoardLink::kMaxRollCallDelayMs + 1));
#endif
  }

  uint8_t pathOf(uint8_t origin) const override {
    return origin == kSerialOrigin ? kSerialPath : kMeshPath;
  }

  bool canSend(uint8_t origin) override {
    if (origin == kSerialOrigin) {
      return serial_ != nullptr &&
             serial_->availableForWrite() >= static_cast<int>(kReplyBufferSize + 2);
    }
    return meshReady_ && static_cast<uint32_t>(millis() - lastMeshSendMs_) >= meshSpacingMs_;
  }

  void send(uint8_t origin, const char* line, size_t size) override {
    if (origin == kSerialOrigin) {
      if (serial_ == nullptr || size > kMaxReplyLength) return;
      char buf[kReplyBufferSize + 2];
      memcpy(buf, line, size);
      buf[size] = '\r';
      buf[size + 1] = '\n';
      serial_->write(reinterpret_cast<const uint8_t*>(buf), size + 2);
      return;
    }
    lastMeshSendMs_ = millis();
    if (!meshReady_ || size > kMaxReplyLength) return;
    char buf[kReplyBufferSize];
    memcpy(buf, line, size);
    buf[size] = '\0';
    wcb_.send(origin, buf);
  }

  BoardLink link_;
  WCB_Client& wcb_;
  Stream* serial_;
  uint32_t meshSpacingMs_;
  bool meshReady_;
  uint32_t lastMeshSendMs_;
  LineReader reader_;
  QueuedLine queue_[QueueDepth];
  uint8_t head_;
  uint8_t tail_;
  uint8_t count_;
#ifdef ESP32
  portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
#endif
};

}  // namespace capabilities

#endif  // ARDUINO
