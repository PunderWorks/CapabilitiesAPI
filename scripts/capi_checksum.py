#!/usr/bin/env python3
"""CAPI line checksums (docs/serial.md#checksum).

A checksum is `*HH`: the CRC-8/SMBUS of everything before the `*` (polynomial 0x07, initial
value 0, no reflection, no final XOR), as two uppercase hex digits.

Usage: pipe lines in, and each comes out with its checksum appended.

    echo 'CAPI,BOARDA,CAPS?' | scripts/capi_checksum.py
"""

import sys


def crc8(text: str) -> int:
    crc = 0
    for byte in text.encode("ascii"):
        crc ^= byte
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def sign(line: str) -> str:
    """Returns the line with its checksum appended."""
    return "%s*%02X" % (line, crc8(line))


def split(line: str):
    """Returns (body, checksum ok) when the line carries a checksum, else (line, None).

    A line carries a checksum when its third-from-last character is `*`.
    """
    if len(line) >= 3 and line[-3] == "*":
        body = line[:-3]
        return body, line[-2:] == "%02X" % crc8(body)
    return line, None


assert crc8("123456789") == 0xF4, "CRC-8/SMBUS check value"

if __name__ == "__main__":
    for raw in sys.stdin:
        print(sign(raw.rstrip("\r\n")))
