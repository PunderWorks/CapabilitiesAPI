// Text helpers, the checksum and the line writer.

#include <string.h>
#include <unity.h>

#include "capabilities/checksum.h"
#include "capabilities/line_writer.h"
#include "capabilities/protocol.h"
#include "capabilities/text.h"

using namespace capabilities;

namespace {

Span S(const char* text) { return Span::of(text); }

void test_span(void) {
  TEST_ASSERT_TRUE(S("ABC").equals("ABC"));
  TEST_ASSERT_FALSE(S("ABC").equals("AB"));
  TEST_ASSERT_TRUE(S("").equals(""));
  TEST_ASSERT_TRUE(S("ABC").equals(S("ABC")));
  TEST_ASSERT_FALSE(S("ABC").equals(S("ABD")));
  TEST_ASSERT_TRUE(Span::of(nullptr).empty());
  TEST_ASSERT_FALSE(Span::of(nullptr).contains(','));
  TEST_ASSERT_TRUE(S("a,b").contains(','));
  char longText[300];
  memset(longText, 'x', sizeof(longText) - 1);
  longText[sizeof(longText) - 1] = '\0';
  TEST_ASSERT_EQUAL(255, Span::of(longText).size);
}

void test_field_reader(void) {
  const char line[] = "a,,b,";
  FieldReader fields(line, strlen(line));
  Span f;
  TEST_ASSERT_TRUE(fields.next(f));
  TEST_ASSERT_TRUE(f.equals("a"));
  TEST_ASSERT_TRUE(fields.next(f));
  TEST_ASSERT_TRUE(f.empty());
  TEST_ASSERT_TRUE(fields.next(f));
  TEST_ASSERT_TRUE(f.equals("b"));
  TEST_ASSERT_TRUE(fields.next(f));
  TEST_ASSERT_TRUE(f.empty());
  TEST_ASSERT_FALSE(fields.next(f));
  TEST_ASSERT_FALSE(fields.rest(f));

  const char desc[] = "4,Scream, loudly";
  FieldReader text(desc, strlen(desc));
  TEST_ASSERT_TRUE(text.next(f));
  TEST_ASSERT_TRUE(text.rest(f));
  TEST_ASSERT_TRUE(f.equals("Scream, loudly"));
  TEST_ASSERT_EQUAL(0, text.skipRemaining());

  const char extra[] = "x,y,z";
  FieldReader three(extra, strlen(extra));
  TEST_ASSERT_TRUE(three.next(f));
  TEST_ASSERT_EQUAL(2, three.skipRemaining());
}

void test_parse_decimal(void) {
  uint32_t v = 0;
  TEST_ASSERT_EQUAL(NumberStatus::kOk, parseDecimal(S("0"), 10, v));
  TEST_ASSERT_EQUAL(0, v);
  TEST_ASSERT_EQUAL(NumberStatus::kOk, parseDecimal(S("65535"), 65535, v));
  TEST_ASSERT_EQUAL(65535, v);
  TEST_ASSERT_EQUAL(NumberStatus::kRange, parseDecimal(S("65536"), 65535, v));
  TEST_ASSERT_EQUAL(NumberStatus::kRange, parseDecimal(S("99999999999"), 65535, v));
  TEST_ASSERT_EQUAL(NumberStatus::kRange, parseDecimal(S("4294967296"), 0xFFFFFFFFUL, v));
  TEST_ASSERT_EQUAL(NumberStatus::kOk, parseDecimal(S("4294967295"), 0xFFFFFFFFUL, v));
  TEST_ASSERT_EQUAL(NumberStatus::kRange, parseDecimal(S("9"), 5, v));
  TEST_ASSERT_EQUAL(NumberStatus::kSyntax, parseDecimal(S(""), 10, v));
  TEST_ASSERT_EQUAL(NumberStatus::kSyntax, parseDecimal(S("01"), 10, v));
  TEST_ASSERT_EQUAL(NumberStatus::kSyntax, parseDecimal(S("-1"), 10, v));
  TEST_ASSERT_EQUAL(NumberStatus::kSyntax, parseDecimal(S("1a"), 10, v));
}

void test_parse_hex(void) {
  uint32_t v = 0;
  TEST_ASSERT_TRUE(parseHex(S("FFFFFFFF"), v));
  TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFF, v);
  TEST_ASSERT_TRUE(parseHex(S("0A"), v));
  TEST_ASSERT_EQUAL(10, v);
  TEST_ASSERT_FALSE(parseHex(S(""), v));
  TEST_ASSERT_FALSE(parseHex(S("123456789"), v));
  TEST_ASSERT_TRUE(parseRgb(S("00FF80"), v));
  TEST_ASSERT_EQUAL_HEX32(0x00FF80, v);
  TEST_ASSERT_FALSE(parseRgb(S("FFF"), v));
  TEST_ASSERT_FALSE(parseRgb(S("00ff80"), v));
  TEST_ASSERT_FALSE(parseRgb(S("1234567"), v));
  TEST_ASSERT_FALSE(parseHex(S("ff"), v));
  TEST_ASSERT_FALSE(parseHex(S("G"), v));
}

void test_validators(void) {
  TEST_ASSERT_TRUE(isValidBoardId(S("BOARD1")));
  TEST_ASSERT_FALSE(isValidBoardId(S("BOARD12")));
  TEST_ASSERT_FALSE(isValidBoardId(S("")));
  TEST_ASSERT_FALSE(isValidBoardId(S("board")));
  TEST_ASSERT_TRUE(isValidNonce(S("A1Z9")));
  TEST_ASSERT_FALSE(isValidNonce(S("A1Z90")));
  TEST_ASSERT_TRUE(isValidCapabilityName(S("WIFIAP")));
  TEST_ASSERT_FALSE(isValidCapabilityName(S("TOOLONGNM")));
  TEST_ASSERT_TRUE(isValidChannel(S("P13")));
  TEST_ASSERT_FALSE(isValidChannel(S("P-13")));

  TEST_ASSERT_TRUE(isValidLabel(S("")));
  TEST_ASSERT_TRUE(isValidLabel(S("Left Door (front)")));
  TEST_ASSERT_FALSE(isValidLabel(S("A;B")));
  TEST_ASSERT_FALSE(isValidLabel(S("A@B")));
  TEST_ASSERT_FALSE(isValidLabel(S("A*B")));
  TEST_ASSERT_FALSE(isValidLabel(S("A,B")));
  TEST_ASSERT_FALSE(isValidLabel(S("1234567890123456789012345")));

  TEST_ASSERT_TRUE(isValidGroup(S("")));
  TEST_ASSERT_TRUE(isValidGroup(S("Body/Doors_1-a b")));
  TEST_ASSERT_FALSE(isValidGroup(S("/Body")));
  TEST_ASSERT_FALSE(isValidGroup(S("Body/")));
  TEST_ASSERT_FALSE(isValidGroup(S("Body//Doors")));
  TEST_ASSERT_FALSE(isValidGroup(S("Body.Doors")));
  TEST_ASSERT_FALSE(isValidGroup(S("12345678901234567890123456789")));

  TEST_ASSERT_TRUE(isValidText(S("x"), 1, 2));
  TEST_ASSERT_FALSE(isValidText(S(""), 1, 2));
  TEST_ASSERT_FALSE(isValidText(S("xyz"), 1, 2));
  TEST_ASSERT_FALSE(isValidText(S("\t"), 0, 2));

  TEST_ASSERT_TRUE(isValidDate(S("2026-12-31")));
  TEST_ASSERT_FALSE(isValidDate(S("2026-13-01")));
  TEST_ASSERT_FALSE(isValidDate(S("2026-00-01")));
  TEST_ASSERT_FALSE(isValidDate(S("2026-12-00")));
  TEST_ASSERT_FALSE(isValidDate(S("2026-12-32")));
  TEST_ASSERT_FALSE(isValidDate(S("2026/12/01")));
  TEST_ASSERT_FALSE(isValidDate(S("2026-1a-01")));
  TEST_ASSERT_FALSE(isValidDate(S("26-12-01")));

  TEST_ASSERT_TRUE(isValidFlags(S("")));
  TEST_ASSERT_TRUE(isValidFlags(S("MPZ")));
  TEST_ASSERT_FALSE(isValidFlags(S("MM")));
  TEST_ASSERT_FALSE(isValidFlags(S("m")));
  TEST_ASSERT_TRUE(isValidPrefix(S("#AP")));
  TEST_ASSERT_TRUE(isValidPrefix(S("*")));
  TEST_ASSERT_TRUE(isValidPrefix(S("ABCDEFGHIJKLMNOP")));
  TEST_ASSERT_FALSE(isValidPrefix(S("ABCDEFGHIJKLMNOPQ")));
  TEST_ASSERT_FALSE(isValidPrefix(S("")));
  TEST_ASSERT_FALSE(isValidPrefix(S("BD :")));
  TEST_ASSERT_FALSE(isValidPrefix(S("BD,")));
  TEST_ASSERT_TRUE(isValidKey(S("height_1-a")));
  TEST_ASSERT_FALSE(isValidKey(S("")));
  TEST_ASSERT_FALSE(isValidKey(S("bad key")));
  TEST_ASSERT_FALSE(isValidKey(S("ABCDEFGHIJKLMNOPQ")));

  int32_t signedVal = 0;
  TEST_ASSERT_EQUAL(NumberStatus::kOk, parseSignedDecimal(S("0"), -10, 10, signedVal));
  TEST_ASSERT_EQUAL(0, signedVal);
  TEST_ASSERT_EQUAL(NumberStatus::kOk,
                    parseSignedDecimal(S("-2147483648"), static_cast<int32_t>(-2147483647L - 1L),
                                       2147483647L, signedVal));
  TEST_ASSERT_EQUAL_INT32(static_cast<int32_t>(-2147483647L - 1L), signedVal);
  TEST_ASSERT_EQUAL(NumberStatus::kOk, parseSignedDecimal(S("2147483647"), -10, 2147483647L, signedVal));
  TEST_ASSERT_EQUAL_INT32(2147483647L, signedVal);
  TEST_ASSERT_EQUAL(NumberStatus::kRange, parseSignedDecimal(S("-11"), -10, 10, signedVal));
  TEST_ASSERT_EQUAL(NumberStatus::kRange, parseSignedDecimal(S("11"), -10, 10, signedVal));
  TEST_ASSERT_EQUAL(NumberStatus::kSyntax, parseSignedDecimal(S(""), -10, 10, signedVal));
  TEST_ASSERT_EQUAL(NumberStatus::kSyntax, parseSignedDecimal(S("-"), -10, 10, signedVal));
  TEST_ASSERT_EQUAL(NumberStatus::kSyntax, parseSignedDecimal(S("-0"), -10, 10, signedVal));
  TEST_ASSERT_EQUAL(NumberStatus::kSyntax, parseSignedDecimal(S("-01"), -10, 10, signedVal));
  TEST_ASSERT_EQUAL(NumberStatus::kSyntax, parseSignedDecimal(S("+1"), -10, 10, signedVal));
}

void test_names(void) {
  TEST_ASSERT_EQUAL_STRING("", capabilityName(Capability::kOther));
  TEST_ASSERT_EQUAL(Capability::kOther, capabilityFromName(S("LASER")));
  Verb verb;
  TEST_ASSERT_FALSE(verbFromName(S("WIGGLE"), verb));
  TEST_ASSERT_TRUE(verbFromName(S("MOVES"), verb));
  TEST_ASSERT_EQUAL(Verb::kMoves, verb);
  TEST_ASSERT_EQUAL_STRING("MOVES", verbName(Verb::kMoves));
  TEST_ASSERT_EQUAL_STRING("L", moveEasingName(MoveEasing::kLinear));
  TEST_ASSERT_EQUAL_STRING("I", moveEasingName(MoveEasing::kEaseIn));
  TEST_ASSERT_EQUAL_STRING("O", moveEasingName(MoveEasing::kEaseOut));
  TEST_ASSERT_EQUAL_STRING("IO", moveEasingName(MoveEasing::kEaseInOut));
  TEST_ASSERT_EQUAL_STRING("B", moveEasingName(MoveEasing::kBounceOut));
  TEST_ASSERT_EQUAL_STRING("", moveEasingName(static_cast<MoveEasing>(99)));
  MoveEasing easing = MoveEasing::kLinear;
  TEST_ASSERT_TRUE(moveEasingFromName(S("IO"), easing));
  TEST_ASSERT_EQUAL(MoveEasing::kEaseInOut, easing);
  TEST_ASSERT_FALSE(moveEasingFromName(S("io"), easing));
  TEST_ASSERT_FALSE(moveEasingFromName(S("Z"), easing));
  TEST_ASSERT_EQUAL_STRING("", servoStateName(ServoState::kUnknown));
  TEST_ASSERT_EQUAL(ServoState::kFault, servoStateFromName(S("fault")));
  TEST_ASSERT_EQUAL_STRING("", errorReasonName(ErrorReason::kOther));
  TEST_ASSERT_EQUAL(ErrorReason::kOther, errorReasonFromName(S("busy")));
  TEST_ASSERT_EQUAL(ErrorReason::kStorage, errorReasonFromName(S("storage")));
  TEST_ASSERT_EQUAL(ErrorReason::kStopped, errorReasonFromName(S("stopped")));
  TEST_ASSERT_EQUAL(ErrorReason::kInterlock, errorReasonFromName(S("interlock")));
  TEST_ASSERT_EQUAL_STRING("SYS", capabilityName(Capability::kSys));
  TEST_ASSERT_EQUAL(Capability::kSys, capabilityFromName(S("SYS")));
  TEST_ASSERT_EQUAL_STRING("STOP", verbName(Verb::kStop));
  TEST_ASSERT_EQUAL_STRING("REBOOT", verbName(Verb::kReboot));
  TEST_ASSERT_EQUAL_STRING("ARG", replyKindName(ReplyKind::kArg));
  TEST_ASSERT_EQUAL_STRING("int", argTypeName(ArgType::kInt));
  TEST_ASSERT_EQUAL_STRING("rgb", argTypeName(ArgType::kRgb));
  TEST_ASSERT_EQUAL_STRING("", argTypeName(ArgType::kUnknown));
  TEST_ASSERT_EQUAL(ArgType::kEnum, argTypeFromName(S("enum")));
  TEST_ASSERT_EQUAL(ArgType::kUnknown, argTypeFromName(S("custom")));
  TEST_ASSERT_EQUAL_STRING("LIGHT", capabilityName(Capability::kLight));
  TEST_ASSERT_EQUAL(Capability::kLight, capabilityFromName(S("LIGHT")));
  TEST_ASSERT_EQUAL_STRING("MODES?", verbName(Verb::kModes));
  TEST_ASSERT_EQUAL_STRING("COLOR", verbName(Verb::kColor));
  TEST_ASSERT_EQUAL_STRING("MODE", replyKindName(ReplyKind::kMode));
  TEST_ASSERT_EQUAL_STRING("on", lightStateName(LightState::kOn));
  TEST_ASSERT_EQUAL_STRING("", lightStateName(LightState::kUnknown));
  TEST_ASSERT_EQUAL(LightState::kFault, lightStateFromName(S("fault")));
  TEST_ASSERT_EQUAL(LightState::kUnknown, lightStateFromName(S("dimming")));
}

void test_checksum(void) {
  TEST_ASSERT_EQUAL_HEX8(0xF4, crc8("123456789", 9));
  size_t body = 0;
  const char valid[] = "123456789*F4";
  TEST_ASSERT_EQUAL(ChecksumStatus::kValid, checkChecksum(valid, strlen(valid), body));
  TEST_ASSERT_EQUAL(9, body);
  const char absent[] = "CAPI,*,WHO?,7";
  TEST_ASSERT_EQUAL(ChecksumStatus::kAbsent, checkChecksum(absent, strlen(absent), body));
  TEST_ASSERT_EQUAL(strlen(absent), body);
  TEST_ASSERT_EQUAL(ChecksumStatus::kAbsent, checkChecksum("ab", 2, body));
  const char wrong[] = "123456789*F5";
  TEST_ASSERT_EQUAL(ChecksumStatus::kInvalid, checkChecksum(wrong, strlen(wrong), body));
  const char lower[] = "123456789*f4";
  TEST_ASSERT_EQUAL(ChecksumStatus::kInvalid, checkChecksum(lower, strlen(lower), body));
  const char notHex[] = "123456789*4G";
  TEST_ASSERT_EQUAL(ChecksumStatus::kInvalid, checkChecksum(notHex, strlen(notHex), body));
  char out[4] = {0};
  writeChecksum("123456789", 9, out);
  TEST_ASSERT_EQUAL_STRING("*F4", out);
}

void test_line_writer(void) {
  char buffer[kReplyBufferSize];
  LineWriter line(buffer, sizeof(buffer), kMaxReplyLength, false);
  line.field("B");
  line.hex(0);
  line.hex(0xABCDEF01);
  line.number(0);
  line.optionalNumber(false, 7);
  line.signedNumber(static_cast<int32_t>(-2147483647L - 1L));
  line.optionalSignedNumber(false, 0);
  line.optionalSignedNumber(true, 42);
  line.rgb(0x000FA0);
  line.optionalRgb(false, 0);
  line.freeText(Span::of("a, b * c"));
  size_t length = line.finish();
  TEST_ASSERT_EQUAL(strlen(buffer), length);
  TEST_ASSERT_EQUAL_STRING_LEN("CAPI,B,0,ABCDEF01,0,,-2147483648,,42,000FA0,,a, b * c*", buffer,
                               length - 2);
  LineWriter badRgb(buffer, sizeof(buffer), kMaxReplyLength, false);
  badRgb.rgb(0x01000000);
  TEST_ASSERT_EQUAL(0, badRgb.finish());

  // A comma inside a field, or `*` inside a request's text field.
  LineWriter comma(buffer, sizeof(buffer), kMaxReplyLength, false);
  comma.field("a,b");
  TEST_ASSERT_EQUAL(0, comma.finish());
  LineWriter star(buffer, sizeof(buffer), kMaxRequestLength, true);
  star.field("a*b");
  TEST_ASSERT_EQUAL(0, star.finish());
  LineWriter wholeStar(buffer, sizeof(buffer), kMaxRequestLength, true);
  wholeStar.field("*");
  TEST_ASSERT_NOT_EQUAL(0, wholeStar.finish());
  LineWriter unprintable(buffer, sizeof(buffer), kMaxReplyLength, false);
  unprintable.freeText(Span::of("a\tb"));
  TEST_ASSERT_EQUAL(0, unprintable.finish());
  LineWriter failed(buffer, sizeof(buffer), kMaxReplyLength, false);
  failed.fail();
  TEST_ASSERT_EQUAL(0, failed.finish());

  // Exactly at the line limit, then one over.
  char request[kRequestBufferSize];
  char text[64];
  memset(text, 'x', sizeof(text));
  LineWriter full(request, sizeof(request), kMaxRequestLength, true);
  full.field(Span::of(text, kMaxRequestLength - 4 - 1 - 3));
  TEST_ASSERT_EQUAL(kMaxRequestLength, full.finish());
  LineWriter over(request, sizeof(request), kMaxRequestLength, true);
  over.field(Span::of(text, kMaxRequestLength - 4 - 1 - 3 + 1));
  TEST_ASSERT_EQUAL(0, over.finish());

  // A buffer smaller than the line limit, and one too small for anything.
  char small[12];
  LineWriter tight(small, sizeof(small), kMaxReplyLength, false);
  tight.field("AB");
  TEST_ASSERT_EQUAL(10, tight.finish());
  LineWriter tooTight(small, sizeof(small), kMaxReplyLength, false);
  tooTight.field("ABCD");
  TEST_ASSERT_EQUAL(0, tooTight.finish());
  LineWriter tiny(small, 3, kMaxReplyLength, false);
  TEST_ASSERT_EQUAL(0, tiny.finish());
}

}  // namespace

void setUp(void) {}
void tearDown(void) {}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_span);
  RUN_TEST(test_field_reader);
  RUN_TEST(test_parse_decimal);
  RUN_TEST(test_parse_hex);
  RUN_TEST(test_validators);
  RUN_TEST(test_names);
  RUN_TEST(test_checksum);
  RUN_TEST(test_line_writer);
  return UNITY_END();
}
