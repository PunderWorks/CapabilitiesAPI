//! The `*HH` line checksum (`docs/serial.md`, "Checksum"): CRC-8/SMBUS,
//! polynomial 0x07, initial value 0, no reflection, no final XOR.

const HEX_DIGITS: &[u8; 16] = b"0123456789ABCDEF";

/// The CRC-8/SMBUS of `data`.
#[must_use]
pub fn crc8(data: &[u8]) -> u8 {
    let mut crc = 0u8;
    for &byte in data {
        crc ^= byte;
        for _ in 0..8 {
            crc = if crc & 0x80 == 0 {
                crc << 1
            } else {
                (crc << 1) ^ 0x07
            };
        }
    }
    crc
}

/// What the end of a line says about its checksum.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ChecksumStatus {
    /// The line has no checksum. The body is the whole line.
    Absent,
    /// It has one, and it matches. The body is the line without it.
    Valid,
    /// It has one that doesn't match, or isn't two uppercase hex digits.
    Invalid,
}

fn hex_value(c: u8) -> Option<u8> {
    match c {
        b'0'..=b'9' => Some(c - b'0'),
        b'A'..=b'F' => Some(c - b'A' + 10),
        _ => None,
    }
}

/// Checks the checksum at the end of `line`. A line carries one when its
/// third-from-last character is `*`. Returns the status and the line's body:
/// the line without the checksum (the whole line when it has none).
#[must_use]
pub fn check_checksum(line: &[u8]) -> (ChecksumStatus, &[u8]) {
    let size = line.len();
    if size < 3 || line[size - 3] != b'*' {
        return (ChecksumStatus::Absent, line);
    }
    let body = &line[..size - 3];
    match (hex_value(line[size - 2]), hex_value(line[size - 1])) {
        (Some(high), Some(low)) if crc8(body) == high * 16 + low => (ChecksumStatus::Valid, body),
        _ => (ChecksumStatus::Invalid, body),
    }
}

/// The `*HH` checksum of `body`.
#[must_use]
pub fn write_checksum(body: &[u8]) -> [u8; 3] {
    let crc = crc8(body);
    [
        b'*',
        HEX_DIGITS[usize::from(crc >> 4)],
        HEX_DIGITS[usize::from(crc & 0x0F)],
    ]
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn crc_check_value() {
        assert_eq!(crc8(b"123456789"), 0xF4);
        assert_eq!(crc8(b""), 0);
    }

    #[test]
    fn checks_the_end_of_a_line() {
        assert_eq!(
            check_checksum(b"CAPI,*,WHO?,7*62"),
            (ChecksumStatus::Valid, &b"CAPI,*,WHO?,7"[..])
        );
        assert_eq!(
            check_checksum(b"CAPI,*,WHO?,7"),
            (ChecksumStatus::Absent, &b"CAPI,*,WHO?,7"[..])
        );
        assert_eq!(check_checksum(b"CAPI,*,WHO?,7*63").0, ChecksumStatus::Invalid);
        assert_eq!(check_checksum(b"CAPI,*,WHO?,7*6x").0, ChecksumStatus::Invalid);
        assert_eq!(check_checksum(b"CAPI,*,WHO?,7*x2").0, ChecksumStatus::Invalid);
        assert_eq!(check_checksum(b"*a").0, ChecksumStatus::Absent);
        assert_eq!(write_checksum(b"CAPI,*,WHO?,7"), *b"*62");
    }
}
