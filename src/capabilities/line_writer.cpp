#include "capabilities/line_writer.h"

#include <string.h>

#include "capabilities/checksum.h"

namespace capabilities {

namespace {

const size_t kChecksumLength = 3;

}  // namespace

LineWriter::LineWriter(char* buffer, size_t bufferSize, size_t maxLength, bool request)
    : buffer_(buffer), limit_(0), length_(0), request_(request), ok_(true) {
  // Room for the checksum, and in the buffer for the NUL too.
  size_t fitsBuffer = bufferSize > kChecksumLength ? bufferSize - kChecksumLength - 1 : 0;
  size_t fitsLine = maxLength > kChecksumLength ? maxLength - kChecksumLength : 0;
  limit_ = fitsBuffer < fitsLine ? fitsBuffer : fitsLine;
  if (bufferSize <= kChecksumLength) ok_ = false;
  appendRaw("CAPI", 4);
}

void LineWriter::appendRaw(const char* text, size_t size) {
  if (!ok_ || size == 0) return;
  if (size > limit_ - length_) {
    ok_ = false;
    return;
  }
  memcpy(buffer_ + length_, text, size);
  length_ += size;
}

void LineWriter::append(char c) { appendRaw(&c, 1); }

void LineWriter::field(Span text) {
  if (text.contains(',') || !isPrintable(text.data, text.size)) ok_ = false;
  if (request_ && text.contains('*') && !text.equals("*")) ok_ = false;
  append(',');
  appendRaw(text.data, text.size);
}

void LineWriter::freeText(Span text) {
  if (!isPrintable(text.data, text.size)) ok_ = false;
  append(',');
  appendRaw(text.data, text.size);
}

void LineWriter::number(uint32_t value) {
  char digits[10];
  size_t count = 0;
  do {
    digits[count++] = static_cast<char>('0' + value % 10);
    value /= 10;
  } while (value != 0);
  append(',');
  while (count > 0) append(digits[--count]);
}

void LineWriter::optionalNumber(bool present, uint32_t value) {
  if (present) {
    number(value);
  } else {
    append(',');
  }
}

void LineWriter::signedNumber(int32_t value) {
  if (value >= 0) {
    number(static_cast<uint32_t>(value));
    return;
  }
  uint32_t mag = static_cast<uint32_t>(0) - static_cast<uint32_t>(value);
  char digits[10];
  size_t count = 0;
  do {
    digits[count++] = static_cast<char>('0' + mag % 10);
    mag /= 10;
  } while (mag != 0);
  append(',');
  append('-');
  while (count > 0) append(digits[--count]);
}

void LineWriter::optionalSignedNumber(bool present, int32_t value) {
  if (present) {
    signedNumber(value);
  } else {
    append(',');
  }
}

void LineWriter::hex(uint32_t value) {
  static const char kHexDigits[] = "0123456789ABCDEF";
  char digits[8];
  size_t count = 0;
  do {
    digits[count++] = kHexDigits[value & 0x0F];
    value >>= 4;
  } while (value != 0);
  append(',');
  while (count > 0) append(digits[--count]);
}

void LineWriter::rgb(uint32_t value) {
  static const char kHexDigits[] = "0123456789ABCDEF";
  if (value > 0xFFFFFFUL) {
    ok_ = false;
    return;
  }
  append(',');
  for (int shift = 20; shift >= 0; shift -= 4) {
    append(kHexDigits[(value >> shift) & 0x0F]);
  }
}

void LineWriter::optionalRgb(bool present, uint32_t value) {
  if (present) {
    rgb(value);
  } else {
    append(',');
  }
}

size_t LineWriter::finish() {
  if (!ok_) return 0;
  writeChecksum(buffer_, length_, buffer_ + length_);
  length_ += kChecksumLength;
  buffer_[length_] = '\0';
  return length_;
}

}  // namespace capabilities
