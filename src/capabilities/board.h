#pragma once

// The board side of CAPI: answers requests from the board's own description
// and its servo and command handlers (docs/serial.md, docs/boards.md).
//
// Board is link-independent and keeps no state between the lines of one
// reply: line N of a reply is rebuilt on demand, as CAN paging needs. A link
// adapter (StreamBoard for serial, or a CAN one) reads request lines and
// sends what answer() returns.

#include <stddef.h>
#include <stdint.h>

#include "capabilities/protocol.h"
#include "capabilities/reply.h"
#include "capabilities/request.h"
#include "capabilities/text.h"

namespace capabilities {

// What a handler's write did.
struct Result {
  bool ok;
  ErrorReason reason;  // when !ok

  static Result success() { return Result{true, ErrorReason::kUnknown}; }
  static Result failure(ErrorReason reason) { return Result{false, reason}; }
};

// A MOVE or MOVES, after the board has checked it against the servo ends.
// For MOVES with `percent` true, `us` is 0 and each servo computes its own
// pulse width with percentToUs().
struct ServoMove {
  uint16_t us;           // the target pulse width, between closed_us and open_us
  bool percent;          // the request gave a percentage
  uint8_t percentValue;  // 0-100, when `percent`
  bool hasMs;            // the request overrides speed_ms for this move
  uint16_t ms;
  MoveEasing easing;     // MoveEasing::kLinear when omitted
};

// The board's servos. Implemented by the board's firmware.
class ServoHandler {
 public:
  virtual uint8_t servoCount() = 0;
  // Fills in servo `index` (always below servoCount()). Its spans must point
  // to RAM that stays valid until the next call into the handler.
  virtual void servoRecord(uint8_t index, ServoRecord& record) = 0;

  // SET: changes the live value of `request.field` for servo `index` to
  // `request.value` (hasValue false: ACCEL's default) or `request.text`. The
  // board has already checked the index, and that the servo isn't managed.
  virtual Result setServo(uint8_t index, const Request& request) = 0;
  // MOVE. A panel (flag P) runs its close or open action for 0 % and 100 %.
  virtual Result moveServo(uint8_t index, const ServoMove& move) = 0;
  // MOVES: moves every servo whose bit is set in `mask` (bit i = servo i).
  // For a percentage move, `move.us` is 0 and each servo converts
  // `move.percentValue` against its own ends. The default calls moveServo()
  // for each targeted servo in order.
  virtual Result moveServos(uint32_t mask, const ServoMove& move);
  // HOME: moves every servo that isn't managed to closed.
  virtual Result homeServos() = 0;
  // RELAX and RESET take an index, or kAllItems for every servo.
  virtual Result relaxServos(uint8_t index) = 0;
  virtual Result resetServos(uint8_t index) = 0;
  // SAVE: writes every live setting to storage.
  virtual Result saveServos() = 0;

 protected:
  ~ServoHandler() {}
};

// The board's serial commands. Implemented by the board's firmware.
class CommandHandler {
 public:
  virtual uint8_t commandCount() = 0;
  // Fills in command `index` and its description (empty for none). The spans
  // must point to RAM that stays valid until the next call into the handler.
  virtual void commandRecord(uint8_t index, CommandRecord& record, Span& description) = 0;
  // Optional parameter descriptors for template commands (CMD,ARG).
  virtual uint8_t commandArgCount(uint8_t index) {
    (void)index;
    return 0;
  }
  virtual void commandArg(uint8_t index, uint8_t argIndex, CommandArgRecord& arg) {
    (void)index;
    (void)argIndex;
    (void)arg;
  }

 protected:
  ~CommandHandler() {}
};

// Board-level control (SYS v1): STOP, SAVE, RESET, REBOOT.
class SystemHandler {
 public:
  virtual Result stopBoard() { return Result::failure(ErrorReason::kUnknown); }
  virtual Result saveBoard() { return Result::failure(ErrorReason::kUnknown); }
  virtual Result resetBoard() { return Result::failure(ErrorReason::kUnknown); }
  virtual Result rebootBoard() { return Result::failure(ErrorReason::kUnknown); }

 protected:
  ~SystemHandler() {}
};

// Lighting zones (LIGHT v1): power/blackout, brightness, RGB color, modes.
class LightHandler {
 public:
  virtual uint8_t lightCount() = 0;
  // Fills in zone `index` (always below lightCount()). The board fills in
  // record.index itself.
  virtual void lightRecord(uint8_t index, LightRecord& record) = 0;
  virtual Span lightModeName(uint8_t index, uint8_t modeIndex) {
    (void)index;
    (void)modeIndex;
    return Span();
  }
  virtual Result setLightPower(uint8_t index, bool on) {
    (void)index;
    (void)on;
    return Result::failure(ErrorReason::kUnknown);
  }
  virtual Result setLightBrightness(uint8_t index, uint8_t percent) {
    (void)index;
    (void)percent;
    return Result::failure(ErrorReason::kUnknown);
  }
  virtual Result setLightColor(uint8_t index, uint32_t rgb) {
    (void)index;
    (void)rgb;
    return Result::failure(ErrorReason::kUnknown);
  }
  virtual Result setLightMode(uint8_t index, uint8_t modeIndex, bool random) {
    (void)index;
    (void)modeIndex;
    (void)random;
    return Result::failure(ErrorReason::kUnknown);
  }

 protected:
  ~LightHandler() {}
};

// Non-servo actuators (AXIS v1): encoder-tracked motors, lifters, rotary axes.
class AxisHandler {
 public:
  virtual uint8_t axisCount() = 0;
  // Fills in axis `index` (always below axisCount()). The board fills in
  // record.index itself.
  virtual void axisRecord(uint8_t index, AxisRecord& record) = 0;
  virtual Result moveAxis(uint8_t index, int32_t target, bool hasSpeed, uint8_t speed) {
    (void)index;
    (void)target;
    (void)hasSpeed;
    (void)speed;
    return Result::failure(ErrorReason::kUnknown);
  }
  virtual Result moveAxisRel(uint8_t index, int32_t delta, bool hasSpeed, uint8_t speed) {
    (void)index;
    (void)delta;
    (void)hasSpeed;
    (void)speed;
    return Result::failure(ErrorReason::kUnknown);
  }
  virtual Result setAxisVelocity(uint8_t index, int8_t speed) {
    (void)index;
    (void)speed;
    return Result::failure(ErrorReason::kUnknown);
  }
  // HOME and STOP take an index, or kAllItems for every axis.
  virtual Result homeAxis(uint8_t index) {
    (void)index;
    return Result::failure(ErrorReason::kUnknown);
  }
  virtual Result stopAxis(uint8_t index) {
    (void)index;
    return Result::failure(ErrorReason::kUnknown);
  }

 protected:
  ~AxisHandler() {}
};

// Read-only live telemetry channels (TELEM v1).
class TelemHandler {
 public:
  virtual uint8_t telemCount() = 0;
  // Fills in channel `index` (always below telemCount()). The board fills in
  // record.index itself.
  virtual void telemRecord(uint8_t index, TelemRecord& record) = 0;

 protected:
  ~TelemHandler() {}
};

// Generic typed remote configuration parameters (PARAM v1).
class ParamHandler {
 public:
  virtual uint8_t paramCount() = 0;
  // Fills in parameter `index` (always below paramCount()). The board fills in
  // record.index itself.
  virtual void paramRecord(uint8_t index, ParamRecord& record) = 0;
  virtual Span paramOption(uint8_t index, uint8_t optIndex) {
    (void)index;
    (void)optIndex;
    return Span();
  }
  virtual Result setParam(uint8_t index, Span value) {
    (void)index;
    (void)value;
    return Result::failure(ErrorReason::kUnknown);
  }
  virtual Result saveParams() { return Result::failure(ErrorReason::kUnknown); }
  // RESET takes an index, or kAllItems for every parameter.
  virtual Result resetParams(uint8_t index) {
    (void)index;
    return Result::failure(ErrorReason::kUnknown);
  }

 protected:
  ~ParamHandler() {}
};

// Wi-Fi access point status and runtime ON/OFF control (WIFIAP v2).
class WifiApHandler {
 public:
  // Fills in the current runtime AP state, SSID, and optional IP.
  virtual void wifiApStatus(WifiApStatus& status) = 0;
  // Enables or disables the SoftAP at runtime without persisting to flash or
  // changing config_rev/dirty. Default refuses with readonly.
  virtual Result setWifiApEnabled(bool enabled) {
    (void)enabled;
    return Result::failure(ErrorReason::kReadonly);
  }

 protected:
  ~WifiApHandler() {}
};

// Capabilities that are only flags (docs/model.md#capabilities).
constexpr uint8_t kOtaFlag = 1 << 0;
constexpr uint8_t kCanFirmwareFlag = 1 << 1;
constexpr uint8_t kWifiApFlag = 1 << 2;

struct BoardDescription {
  const char* id;            // 1-6 characters, A-Z0-9
  const char* name;          // 1-24 characters
  const char* boardType;     // 1-16 characters, e.g. "ESP32-C3"
  const char* firmware;      // 1-32 characters; should change on every build
  const char* firmwareDate;  // "YYYY-MM-DD", or "" if unknown
  const char* description;   // 0-128 characters, or "" for none
  uint8_t flags;             // kOtaFlag | kCanFirmwareFlag | kWifiApFlag
  // The command prefixes the board acts on, separated by spaces, e.g.
  // "DM: : #AP", or nullptr or "" for none. Discovery reports the first
  // kMaxPrefixes, each 1-16 printable characters with no comma or space.
  const char* commandPrefixes;
};

// One line of an answer.
struct Answer {
  size_t length;  // characters written; 0 means send nothing for this line
  bool more;      // the reply has another line: ask for lineIndex + 1
  bool rollCall;  // a HERE for WHO?: on serial, send it after a random 0-250 ms
};

class Board {
 public:
  // `servos` and `commands` may be null when the board has none. Their
  // capabilities are then not reported, and requests for them get ERR unknown.
  // `configRev` is where config_rev starts: the value kept in storage, or a
  // random one when the board can't keep it (docs/model.md).
  Board(const BoardDescription& description, ServoHandler* servos, CommandHandler* commands,
        uint16_t configRev);

  // Answers one request line, without its terminator, writing reply line
  // `lineIndex` into `out` (kReplyBufferSize bytes is always enough).
  // lineIndex 0 carries out the request; a write is carried out only then.
  // Ask for 1, 2 and on while `more` is true.
  Answer answer(const char* line, size_t size, uint8_t lineIndex, char* out, size_t outSize);

  // The same, for a link that takes a reply line without a terminating NUL
  // in a buffer of `capacity` characters, such as CAN's Exchange (179).
  // Returns the line's length; `more` is false when it is 0, since an empty
  // line ends the reply.
  uint8_t answerLine(const char* line, size_t size, uint8_t lineIndex, char* out, uint8_t capacity,
                     bool& more);

  // Settings changed outside CAPI, for example from the board's web page:
  // bumps config_rev and sets dirty. SET and RESET through answer() call it.
  void settingsChanged();
  // Settings were written to storage: clears dirty. SAVE calls it.
  void settingsSaved() { dirty_ = false; }

  uint16_t configRev() const { return configRev_; }
  bool dirty() const { return dirty_; }
  // Attaches an optional board-level SYS v1 handler.
  void setSystemHandler(SystemHandler* system) { system_ = system; }
  // Attaches an optional LIGHT v1 handler.
  void setLightHandler(LightHandler* lights) { lights_ = lights; }
  // Attaches an optional AXIS v1 handler.
  void setAxisHandler(AxisHandler* axes) { axes_ = axes; }
  // Attaches an optional TELEM v1 handler.
  void setTelemHandler(TelemHandler* telem) { telem_ = telem; }
  // Attaches an optional PARAM v1 handler.
  void setParamHandler(ParamHandler* params) { params_ = params; }
  // Attaches an optional WIFIAP v2 handler (reports CAP,WIFIAP,2 instead of
  // the v1 flag line).
  void setWifiApHandler(WifiApHandler* wifiAp) { wifiAp_ = wifiAp; }
  // Space-separated flags aligned with commandPrefixes ("-" means empty flags
  // for that prefix index).
  void setCommandPrefixFlags(const char* flags) { commandPrefixFlags_ = flags; }
  const char* boardId() const { return description_.id; }
  uint8_t capabilities() const { return capabilityMask(); }
  // Parses a request line using this board's id and supported capabilities.
  RequestStatus parse(const char* line, size_t size, Request& request) const;

 private:
  Reply baseReply(const Request& request, ReplyKind kind) const;
  BoardInfo info() const;
  Answer write(const Reply& reply, bool more, char* out, size_t outSize) const;
  Answer error(const Request& request, ErrorReason reason, char* out, size_t outSize) const;
  Answer rollCall(const Request& request, uint8_t lineIndex, char* out, size_t outSize);
  Answer discovery(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const;
  // The `index`th of the description's command prefixes, or an empty span.
  Span commandPrefix(uint8_t index) const;
  Span commandPrefixFlag(uint8_t index) const;
  Answer listServos(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const;
  Answer listCommands(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const;
  Answer listLights(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const;
  Answer listLightModes(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const;
  Answer listAxes(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const;
  Answer listTelem(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const;
  Answer pollTelem(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const;
  Answer listParams(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const;
  Answer listParamOpts(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const;
  Answer wifiApStatus(const Request& request, uint8_t lineIndex, char* out, size_t outSize) const;
  Answer servoWrite(const Request& request, char* out, size_t outSize);
  Answer systemWrite(const Request& request, char* out, size_t outSize);
  Answer lightWrite(const Request& request, char* out, size_t outSize);
  Answer axisWrite(const Request& request, char* out, size_t outSize);
  Answer paramWrite(const Request& request, char* out, size_t outSize);
  Answer wifiApWrite(const Request& request, char* out, size_t outSize);
  Result moveServo(const Request& request);
  Result moveServos(const Request& request);
  uint8_t capabilityMask() const;

  BoardDescription description_;
  ServoHandler* servos_;
  CommandHandler* commands_;
  SystemHandler* system_;
  LightHandler* lights_;
  AxisHandler* axes_;
  TelemHandler* telem_;
  ParamHandler* params_;
  WifiApHandler* wifiAp_;
  const char* commandPrefixFlags_;
  uint16_t configRev_;
  bool dirty_;
  char lastNonce_[kMaxNonceLength + 1];
};

// The pulse width for `percent` (0-100) between a servo's two ends.
uint16_t percentToUs(const ServoRecord& servo, uint8_t percent);

// How long a move from `fromUs` to `toUs` takes at the servo's speed
// (docs/model.md: |Δus| / |open_us - closed_us| × speed_ms).
uint16_t moveDurationMs(const ServoRecord& servo, uint16_t fromUs, uint16_t toUs, uint16_t speedMs);

}  // namespace capabilities
