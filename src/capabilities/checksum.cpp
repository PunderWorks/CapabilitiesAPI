#include "capabilities/checksum.h"

namespace capabilities {

namespace {

const char kHexDigits[] = "0123456789ABCDEF";

int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

}  // namespace

uint8_t crc8(const char* data, size_t size) {
  uint8_t crc = 0;
  for (size_t i = 0; i < size; ++i) {
    crc ^= static_cast<uint8_t>(data[i]);
    for (uint8_t bit = 0; bit < 8; ++bit) {
      crc = (crc & 0x80) ? static_cast<uint8_t>((crc << 1) ^ 0x07) : static_cast<uint8_t>(crc << 1);
    }
  }
  return crc;
}

ChecksumStatus checkChecksum(const char* line, size_t size, size_t& bodySize) {
  if (size < 3 || line[size - 3] != '*') {
    bodySize = size;
    return ChecksumStatus::kAbsent;
  }
  int high = hexValue(line[size - 2]);
  int low = hexValue(line[size - 1]);
  if (high < 0 || low < 0) return ChecksumStatus::kInvalid;
  if (crc8(line, size - 3) != static_cast<uint8_t>(high * 16 + low)) {
    return ChecksumStatus::kInvalid;
  }
  bodySize = size - 3;
  return ChecksumStatus::kValid;
}

void writeChecksum(const char* line, size_t size, char* out) {
  uint8_t crc = crc8(line, size);
  out[0] = '*';
  out[1] = kHexDigits[crc >> 4];
  out[2] = kHexDigits[crc & 0x0F];
}

}  // namespace capabilities
