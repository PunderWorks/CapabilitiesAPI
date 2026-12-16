// A board that answers the CAPI roll call and discovery on its serial port.
//
// It reads request lines, answers `CAPI,*,WHO?,<nonce>` and
// `CAPI,BOARDA,WHO?,<nonce>` with HERE, and `CAPI,BOARDA,CAPS?` with its
// header, and answers anything else addressed to it with ERR. Try it from a
// serial monitor (115200 baud, newline line ending):
//
//   CAPI,*,WHO?,7
//   CAPI,BOARDA,CAPS?
//
// A real board waits a random 0-250 ms before answering a roll call
// (docs/serial.md#roll-call). This sketch answers at once to stay short.
//
// CI compiles it for the ESP32-S3, the ESP32-C3 and the Arduino Uno.

#include <CapabilitiesAPI.h>

using namespace capabilities;

static const char kBoardId[] = "BOARDA";

static char requestLine[kRequestBufferSize + 1];  // one more, to notice a line that's too long
static size_t requestLength = 0;
static bool tooLong = false;

static BoardInfo boardInfo() {
  BoardInfo info = BoardInfo();
  info.protocol = kProtocolVersion;
  info.boardType = Span::of("Example");
  info.firmware = Span::of("0.1.0");
  info.firmwareDate = Span::of("");  // a build script would set this
  info.name = Span::of("Board A");
  return info;
}

static void send(const Reply& reply) {
  char line[kReplyBufferSize];
  if (formatReply(reply, line, sizeof(line)) != 0) Serial.println(line);
}

static Reply reply(const Request& request, ReplyKind kind) {
  Reply out = Reply();
  out.board = Span::of(kBoardId);
  out.capabilityName = request.capabilityName;
  out.kind = kind;
  return out;
}

static void answer(const Request& request, RequestStatus status) {
  if (status == RequestStatus::kError) {
    Reply err = reply(request, ReplyKind::kError);
    err.verb = request.verbName;
    err.hasIndex = request.hasIndex;
    err.index = request.index;
    err.reason = request.reason;
    send(err);
  } else if (request.verb == Verb::kWho) {
    Reply here = reply(request, ReplyKind::kHere);
    here.nonce = request.nonce;
    here.info = boardInfo();
    send(here);
  } else if (request.verb == Verb::kCapsQuery) {
    Reply header = reply(request, ReplyKind::kHeader);
    header.info = boardInfo();
    send(header);
    send(reply(request, ReplyKind::kEnd));
  }
}

static void handleLine() {
  if (requestLength == 0 || tooLong) return;  // an empty or over-long line gets no answer
  Request request;
  // This sketch has no servos or commands, so it answers no capabilities.
  RequestStatus status = parseRequest(requestLine, requestLength, kBoardId, 0, request);
  if (status != RequestStatus::kIgnore) answer(request, status);
}

void setup() { Serial.begin(115200); }

void loop() {
  while (Serial.available() > 0) {
    char c = static_cast<char>(Serial.read());
    if (c == '\r' || c == '\n') {
      handleLine();
      requestLength = 0;
      tooLong = false;
    } else if (requestLength < kMaxRequestLength + 1) {
      requestLine[requestLength++] = c;
    } else {
      tooLong = true;
    }
  }
}
