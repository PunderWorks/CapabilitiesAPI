#pragma once

// The `*HH` line checksum (docs/serial.md#checksum): CRC-8/SMBUS, polynomial
// 0x07, initial value 0, no reflection, no final XOR.

#include <stddef.h>
#include <stdint.h>

namespace capabilities {

uint8_t crc8(const char* data, size_t size);

enum class ChecksumStatus : uint8_t {
  kAbsent,   // the line has no checksum
  kValid,    // it has one, and it matches
  kInvalid,  // it has one that doesn't match, or isn't two uppercase hex digits
};

// Checks the checksum at the end of `line`. A line carries one when its
// third-from-last character is `*`. On kValid and kAbsent, `bodySize` is the
// length of the line without it.
ChecksumStatus checkChecksum(const char* line, size_t size, size_t& bodySize);

// Writes `*HH` for the first `size` characters of `line` into `out`, which
// has room for at least 3 characters. Doesn't add a NUL.
void writeChecksum(const char* line, size_t size, char* out);

}  // namespace capabilities
