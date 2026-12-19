#include "capabilities/text.h"

#include <string.h>

#include "capabilities/protocol.h"

namespace capabilities {

namespace {

bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isUpper(char c) { return c >= 'A' && c <= 'Z'; }
bool isLower(char c) { return c >= 'a' && c <= 'z'; }
bool isUpperHex(char c) { return isDigit(c) || (c >= 'A' && c <= 'F'); }

bool allOf(Span text, uint8_t min, uint8_t max, bool (*allowed)(char)) {
  if (text.size < min || text.size > max) return false;
  for (uint8_t i = 0; i < text.size; ++i) {
    if (!allowed(text.data[i])) return false;
  }
  return true;
}

bool isIdChar(char c) { return isUpper(c) || isDigit(c); }
bool isChannelChar(char c) { return isUpper(c) || isLower(c) || isDigit(c); }
bool isGroupChar(char c) {
  return isUpper(c) || isLower(c) || isDigit(c) || c == ' ' || c == '_' || c == '-';
}
bool isKeyChar(char c) {
  return isUpper(c) || isLower(c) || isDigit(c) || c == '_' || c == '-';
}

uint8_t twoDigits(const char* text) {
  return static_cast<uint8_t>((text[0] - '0') * 10 + (text[1] - '0'));
}

}  // namespace

Span Span::of(const char* text) { return of(text, text ? strlen(text) : 0); }

Span Span::of(const char* text, size_t size) {
  Span span;
  span.data = text;
  span.size = static_cast<uint8_t>(size > 255 ? 255 : size);
  return span;
}

bool Span::equals(const char* text) const {
  size_t length = strlen(text);
  return length == size && (size == 0 || memcmp(data, text, size) == 0);
}

bool Span::equals(Span other) const {
  return other.size == size && (size == 0 || memcmp(data, other.data, size) == 0);
}

bool Span::contains(char c) const {
  return size != 0 && memchr(data, c, size) != nullptr;
}

FieldReader::FieldReader(const char* data, size_t size)
    : pos_(data), end_(data + size), done_(false) {}

bool FieldReader::next(Span& field) {
  if (done_) return false;
  const char* comma = pos_;
  while (comma < end_ && *comma != ',') ++comma;
  field = Span::of(pos_, static_cast<size_t>(comma - pos_));
  if (comma < end_) {
    pos_ = comma + 1;
  } else {
    done_ = true;
  }
  return true;
}

bool FieldReader::rest(Span& field) {
  if (done_) return false;
  field = Span::of(pos_, static_cast<size_t>(end_ - pos_));
  done_ = true;
  return true;
}

uint8_t FieldReader::skipRemaining() {
  uint8_t count = 0;
  Span ignored;
  while (next(ignored)) ++count;
  return count;
}

NumberStatus parseDecimal(Span text, uint32_t max, uint32_t& value) {
  if (text.empty()) return NumberStatus::kSyntax;
  for (uint8_t i = 0; i < text.size; ++i) {
    if (!isDigit(text.data[i])) return NumberStatus::kSyntax;
  }
  if (text.size > 1 && text.data[0] == '0') return NumberStatus::kSyntax;
  uint32_t result = 0;
  for (uint8_t i = 0; i < text.size; ++i) {
    uint32_t digit = static_cast<uint32_t>(text.data[i] - '0');
    if (digit > max || result > (max - digit) / 10) return NumberStatus::kRange;
    result = result * 10 + digit;
  }
  value = result;
  return NumberStatus::kOk;
}

NumberStatus parseSignedDecimal(Span text, int32_t min, int32_t max, int32_t& value) {
  if (text.empty()) return NumberStatus::kSyntax;
  bool negative = text.data[0] == '-';
  Span digits = negative ? Span::of(text.data + 1, static_cast<size_t>(text.size - 1)) : text;
  if (negative && (digits.empty() || digits.data[0] == '0')) return NumberStatus::kSyntax;
  uint32_t mag = 0;
  NumberStatus status = parseDecimal(digits, negative ? 2147483648UL : 2147483647UL, mag);
  if (status != NumberStatus::kOk) return status;
  int32_t parsed = negative ? (mag == 2147483648UL ? static_cast<int32_t>(-2147483647L - 1L)
                                                   : -static_cast<int32_t>(mag))
                            : static_cast<int32_t>(mag);
  if (parsed < min || parsed > max) return NumberStatus::kRange;
  value = parsed;
  return NumberStatus::kOk;
}

bool parseHex(Span text, uint32_t& value) {
  if (text.empty() || text.size > 8) return false;
  uint32_t result = 0;
  for (uint8_t i = 0; i < text.size; ++i) {
    char c = text.data[i];
    if (!isUpperHex(c)) return false;
    result = (result << 4) | static_cast<uint32_t>(isDigit(c) ? c - '0' : c - 'A' + 10);
  }
  value = result;
  return true;
}

bool parseRgb(Span text, uint32_t& value) {
  return text.size == 6 && parseHex(text, value);
}

bool isPrintable(const char* text, size_t size) {
  for (size_t i = 0; i < size; ++i) {
    if (text[i] < 0x20 || text[i] > 0x7E) return false;
  }
  return true;
}

bool isValidBoardId(Span text) { return allOf(text, 1, kMaxBoardIdLength, isIdChar); }
bool isValidNonce(Span text) { return allOf(text, 1, kMaxNonceLength, isIdChar); }
bool isValidCapabilityName(Span text) {
  return allOf(text, 1, kMaxCapabilityNameLength, isIdChar);
}
bool isValidChannel(Span text) { return allOf(text, 1, kMaxChannelLength, isChannelChar); }

bool isValidLabel(Span text) {
  if (!isValidText(text, 0, kMaxLabelLength)) return false;
  for (uint8_t i = 0; i < text.size; ++i) {
    char c = text.data[i];
    if (c == ';' || c == '=' || c == '@' || c == '*') return false;
  }
  return true;
}

bool isValidGroup(Span text) {
  if (text.size > kMaxGroupLength) return false;
  bool partEmpty = true;
  for (uint8_t i = 0; i < text.size; ++i) {
    char c = text.data[i];
    if (c == '/') {
      if (partEmpty) return false;
      partEmpty = true;
    } else if (isGroupChar(c)) {
      partEmpty = false;
    } else {
      return false;
    }
  }
  return text.empty() || !partEmpty;
}

bool isValidText(Span text, uint8_t min, uint8_t max) {
  return text.size >= min && text.size <= max && isPrintable(text.data, text.size) &&
         !text.contains(',');
}

bool isValidDate(Span text) {
  if (text.size != 10 || text.data[4] != '-' || text.data[7] != '-') return false;
  for (uint8_t i = 0; i < 10; ++i) {
    if (i != 4 && i != 7 && !isDigit(text.data[i])) return false;
  }
  uint8_t month = twoDigits(text.data + 5);
  uint8_t day = twoDigits(text.data + 8);
  return month >= 1 && month <= 12 && day >= 1 && day <= 31;
}

bool isValidPrefix(Span text) {
  return isValidText(text, 1, kMaxPrefixLength) && !text.contains(' ');
}

bool isValidKey(Span text) { return allOf(text, 1, kMaxKeyLength, isKeyChar); }

bool isValidFlags(Span text) {
  uint32_t seen = 0;
  for (uint8_t i = 0; i < text.size; ++i) {
    char c = text.data[i];
    if (!isUpper(c)) return false;
    uint32_t bit = 1UL << (c - 'A');
    if (seen & bit) return false;
    seen |= bit;
  }
  return true;
}

}  // namespace capabilities
