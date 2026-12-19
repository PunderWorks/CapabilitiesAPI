//! Text helpers for CAPI lines: a field splitter, number parsing and the
//! character rules of `docs/model.md` and `docs/serial.md`.

use crate::protocol::{
    MAX_BOARD_ID_LENGTH, MAX_CAPABILITY_NAME_LENGTH, MAX_CHANNEL_LENGTH, MAX_GROUP_LENGTH, MAX_KEY_LENGTH,
    MAX_LABEL_LENGTH, MAX_NONCE_LENGTH, MAX_PREFIX_LENGTH,
};

/// Splits a line body on commas. `"a,,b,"` has four fields: `"a"`, `""`,
/// `"b"`, `""`; an empty body has one empty field.
#[derive(Clone, Debug)]
pub struct FieldReader<'a> {
    rest: Option<&'a str>,
}

impl<'a> FieldReader<'a> {
    /// A reader over `body`.
    #[must_use]
    pub fn new(body: &'a str) -> Self {
        Self { rest: Some(body) }
    }

    /// Everything not read yet as one field, commas included: the text of a
    /// DESC line. `None` when there is nothing left to read.
    pub fn rest(&mut self) -> Option<&'a str> {
        self.rest.take()
    }
}

impl<'a> Iterator for FieldReader<'a> {
    type Item = &'a str;

    fn next(&mut self) -> Option<&'a str> {
        let rest = self.rest?;
        if let Some((field, after)) = rest.split_once(',') {
            self.rest = Some(after);
            Some(field)
        } else {
            self.rest = None;
            Some(rest)
        }
    }
}

/// Why a number field didn't parse.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum NumberError {
    /// Not a number as the spec writes it.
    Syntax,
    /// A valid number above the maximum.
    Range,
}

/// A decimal integer as the spec writes it: digits only, no sign, no leading
/// zero (except `"0"` itself), at most `max`.
///
/// # Errors
///
/// [`NumberError::Syntax`] when `text` isn't written that way,
/// [`NumberError::Range`] when it is a valid number above `max`.
pub fn parse_decimal(text: &str, max: u32) -> Result<u32, NumberError> {
    let bytes = text.as_bytes();
    if bytes.is_empty() || !bytes.iter().all(u8::is_ascii_digit) || (bytes.len() > 1 && bytes[0] == b'0') {
        return Err(NumberError::Syntax);
    }
    let mut value: u32 = 0;
    for &c in bytes {
        let digit = u32::from(c - b'0');
        if digit > max || value > (max - digit) / 10 {
            return Err(NumberError::Range);
        }
        value = value * 10 + digit;
    }
    Ok(value)
}

/// A signed 32-bit decimal integer: optional leading `-` (never `+` or `-0`),
/// no leading zeros except `"0"`, within `min..=max`.
///
/// # Errors
///
/// [`NumberError::Syntax`] when `text` isn't written that way,
/// [`NumberError::Range`] when it is a valid number outside `min..=max`.
pub fn parse_signed_decimal(text: &str, min: i32, max: i32) -> Result<i32, NumberError> {
    if text.is_empty() {
        return Err(NumberError::Syntax);
    }
    let (negative, digits) = match text.strip_prefix('-') {
        Some(rest) if !rest.is_empty() && !rest.starts_with('0') => (true, rest),
        Some(_) => return Err(NumberError::Syntax),
        None => (false, text),
    };
    let mag_limit = if negative {
        i32::MIN.unsigned_abs()
    } else {
        i32::MAX.unsigned_abs()
    };
    let mag = parse_decimal(digits, mag_limit)?;
    let parsed = if negative {
        match i32::try_from(mag) {
            Ok(v) => -v,
            Err(_) => i32::MIN,
        }
    } else {
        i32::try_from(mag).map_err(|_| NumberError::Range)?
    };
    if !(min..=max).contains(&parsed) {
        return Err(NumberError::Range);
    }
    Ok(parsed)
}

/// 1 to 8 uppercase hex digits, as `legacy_mask` is written.
#[must_use]
pub fn parse_hex(text: &str) -> Option<u32> {
    if text.is_empty() || text.len() > 8 {
        return None;
    }
    text.bytes().try_fold(0u32, |value, c| {
        let digit = match c {
            b'0'..=b'9' => c - b'0',
            b'A'..=b'F' => c - b'A' + 10,
            _ => return None,
        };
        Some(value << 4 | u32::from(digit))
    })
}

/// Exactly 6 uppercase hex digits (`RRGGBB`), returning `0x000000..=0xFFFFFF`.
#[must_use]
pub fn parse_rgb(text: &str) -> Option<u32> {
    (text.len() == 6).then(|| parse_hex(text)).flatten()
}

/// Printable ASCII only (0x20-0x7E).
#[must_use]
pub fn is_printable(text: &[u8]) -> bool {
    text.iter().all(|&c| (0x20..=0x7E).contains(&c))
}

fn all_of(text: &str, min: usize, max: usize, allowed: fn(u8) -> bool) -> bool {
    (min..=max).contains(&text.len()) && text.bytes().all(allowed)
}

fn is_id_char(c: u8) -> bool {
    c.is_ascii_uppercase() || c.is_ascii_digit()
}

/// Board id: 1-6 characters, A-Z0-9.
#[must_use]
pub fn is_valid_board_id(text: &str) -> bool {
    all_of(text, 1, MAX_BOARD_ID_LENGTH, is_id_char)
}

/// Roll-call nonce: 1-4 characters, A-Z0-9.
#[must_use]
pub fn is_valid_nonce(text: &str) -> bool {
    all_of(text, 1, MAX_NONCE_LENGTH, is_id_char)
}

/// Capability name: 1-8 characters, A-Z0-9.
#[must_use]
pub fn is_valid_capability_name(text: &str) -> bool {
    all_of(text, 1, MAX_CAPABILITY_NAME_LENGTH, is_id_char)
}

/// Servo channel: 1-6 characters, A-Za-z0-9.
#[must_use]
pub fn is_valid_channel(text: &str) -> bool {
    all_of(text, 1, MAX_CHANNEL_LENGTH, |c| c.is_ascii_alphanumeric())
}

/// Free text in a field: `min`-`max` printable characters, no comma.
#[must_use]
pub fn is_valid_text(text: &str, min: usize, max: usize) -> bool {
    (min..=max).contains(&text.len()) && is_printable(text.as_bytes()) && !text.contains(',')
}

/// Servo label: 0-24 printable characters, none of `, ; = @ *`.
#[must_use]
pub fn is_valid_label(text: &str) -> bool {
    is_valid_text(text, 0, MAX_LABEL_LENGTH) && !text.bytes().any(|c| matches!(c, b';' | b'=' | b'@' | b'*'))
}

/// Servo group: 0-28 characters of A-Za-z0-9, space, `_` and `-`, with single
/// slashes between parts (none at either end).
#[must_use]
pub fn is_valid_group(text: &str) -> bool {
    text.len() <= MAX_GROUP_LENGTH
        && (text.is_empty()
            || text.split('/').all(|part| {
                !part.is_empty()
                    && part
                        .bytes()
                        .all(|c| c.is_ascii_alphanumeric() || matches!(c, b' ' | b'_' | b'-'))
            }))
}

/// A firmware date: YYYY-MM-DD, month 01-12, day 01-31.
#[must_use]
pub fn is_valid_date(text: &str) -> bool {
    let b = text.as_bytes();
    if b.len() != 10 || b[4] != b'-' || b[7] != b'-' {
        return false;
    }
    if !b
        .iter()
        .enumerate()
        .all(|(i, c)| i == 4 || i == 7 || c.is_ascii_digit())
    {
        return false;
    }
    let two = |i: usize| (b[i] - b'0') * 10 + (b[i + 1] - b'0');
    (1..=12).contains(&two(5)) && (1..=31).contains(&two(8))
}

/// A command prefix: 1-16 printable characters, no comma or space.
#[must_use]
pub fn is_valid_prefix(text: &str) -> bool {
    is_valid_text(text, 1, MAX_PREFIX_LENGTH) && !text.contains(' ')
}

/// A key or argument name: 1-16 characters of A-Za-z0-9, `_` and `-`.
#[must_use]
pub fn is_valid_key(text: &str) -> bool {
    all_of(text, 1, MAX_KEY_LENGTH, |c| {
        c.is_ascii_alphanumeric() || c == b'_' || c == b'-'
    })
}

/// Servo flags: letters A-Z, each at most once.
#[must_use]
pub fn is_valid_flags(text: &str) -> bool {
    let mut seen = 0u32;
    text.bytes().all(|c| {
        if !c.is_ascii_uppercase() {
            return false;
        }
        let bit = 1u32 << (c - b'A');
        let fresh = seen & bit == 0;
        seen |= bit;
        fresh
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn splits_fields() {
        let mut fields = FieldReader::new("a,,b,");
        assert_eq!(fields.next(), Some("a"));
        assert_eq!(fields.next(), Some(""));
        assert_eq!(fields.next(), Some("b"));
        assert_eq!(fields.next(), Some(""));
        assert_eq!(fields.next(), None);
        assert_eq!(fields.rest(), None);
        assert_eq!(FieldReader::new("").count(), 1);
        let mut desc = FieldReader::new("3,Panels, on a Maestro.");
        assert_eq!(desc.next(), Some("3"));
        assert_eq!(desc.rest(), Some("Panels, on a Maestro."));
        assert_eq!(desc.next(), None);
    }

    #[test]
    fn decimals() {
        assert_eq!(parse_decimal("0", 10), Ok(0));
        assert_eq!(parse_decimal("65535", 65535), Ok(65535));
        assert_eq!(parse_decimal("65536", 65535), Err(NumberError::Range));
        assert_eq!(parse_decimal("9", 5), Err(NumberError::Range));
        assert_eq!(parse_decimal("4294967296", u32::MAX), Err(NumberError::Range));
        assert_eq!(parse_decimal("", 10), Err(NumberError::Syntax));
        assert_eq!(parse_decimal("01", 10), Err(NumberError::Syntax));
        assert_eq!(parse_decimal("-1", 10), Err(NumberError::Syntax));
        assert_eq!(parse_decimal("1a", 10), Err(NumberError::Syntax));
    }

    #[test]
    fn signed_decimals() {
        assert_eq!(parse_signed_decimal("0", -10, 10), Ok(0));
        assert_eq!(parse_signed_decimal("-10", -10, 10), Ok(-10));
        assert_eq!(
            parse_signed_decimal("-2147483648", i32::MIN, i32::MAX),
            Ok(i32::MIN)
        );
        assert_eq!(
            parse_signed_decimal("2147483647", i32::MIN, i32::MAX),
            Ok(i32::MAX)
        );
        assert_eq!(
            parse_signed_decimal("-2147483649", i32::MIN, i32::MAX),
            Err(NumberError::Range)
        );
        assert_eq!(parse_signed_decimal("11", -10, 10), Err(NumberError::Range));
        for bad in ["", "-", "-0", "-01", "+1", "1a"] {
            assert_eq!(
                parse_signed_decimal(bad, i32::MIN, i32::MAX),
                Err(NumberError::Syntax),
                "{bad}"
            );
        }
    }

    #[test]
    fn hex() {
        assert_eq!(parse_hex("0"), Some(0));
        assert_eq!(parse_hex("FFFFFFFF"), Some(u32::MAX));
        assert_eq!(parse_hex("1A"), Some(26));
        assert_eq!(parse_hex(""), None);
        assert_eq!(parse_hex("123456789"), None);
        assert_eq!(parse_hex("1a"), None);
        assert_eq!(parse_hex("G"), None);
        assert_eq!(parse_rgb("00FF80"), Some(0x0000_FF80));
        assert_eq!(parse_rgb("FFFFFF"), Some(0x00FF_FFFF));
        assert_eq!(parse_rgb("000000"), Some(0));
        for bad in ["", "FFF", "00ff80", "1234567", "GGGGGG"] {
            assert_eq!(parse_rgb(bad), None, "{bad}");
        }
    }

    #[test]
    fn character_rules() {
        assert!(is_printable(b" ~"));
        assert!(!is_printable(b"\t"));
        assert!(!is_printable(&[0x7F]));
        assert!(is_valid_board_id("BOARDA"));
        assert!(!is_valid_board_id("BOARDAB"));
        assert!(!is_valid_board_id("boarda"));
        assert!(!is_valid_board_id(""));
        assert!(is_valid_nonce("A1Z9"));
        assert!(!is_valid_nonce("A1Z90"));
        assert!(is_valid_capability_name("SERVO"));
        assert!(!is_valid_capability_name("SERVOS123"));
        assert!(is_valid_channel("M3a"));
        assert!(!is_valid_channel("M-3"));
        assert!(is_valid_label(""));
        assert!(is_valid_label("Left Door"));
        for bad in ["a,b", "a;b", "a=b", "a@b", "a*b", "ABCDEFGHIJKLMNOPQRSTUVWXY"] {
            assert!(!is_valid_label(bad), "{bad}");
        }
        assert!(is_valid_text("x", 1, 1));
        assert!(!is_valid_text("", 1, 1));
        assert!(!is_valid_text("\u{7f}", 0, 1));
    }

    #[test]
    fn groups() {
        assert!(is_valid_group(""));
        assert!(is_valid_group("Head/Panels"));
        assert!(is_valid_group("A b_c-1"));
        assert!(is_valid_group("ABCDEFGHIJ/KLMNOPQRS/TUVWXYZ"));
        assert!(!is_valid_group("ABCDEFGHIJ/KLMNOPQRS/TUVWXYZ0"));
        for bad in ["/", "/Body", "Body/", "Body//Doors", "Body.Doors"] {
            assert!(!is_valid_group(bad), "{bad}");
        }
    }

    #[test]
    fn dates_and_flags() {
        assert!(is_valid_date("2026-12-01"));
        for bad in [
            "2026-13-01",
            "2026-00-01",
            "2026-12-00",
            "2026-12-32",
            "2026/12/01",
            "2026-1-01",
            "2026-12-0a",
        ] {
            assert!(!is_valid_date(bad), "{bad}");
        }
        assert!(is_valid_flags(""));
        assert!(is_valid_flags("MP"));
        assert!(!is_valid_flags("PP"));
        assert!(!is_valid_flags("p"));
        assert!(is_valid_prefix("#AP"));
        assert!(is_valid_prefix("ABCDEFGHIJKLMNOP"));
        for bad in ["", "ABCDEFGHIJKLMNOPQ", "BD :", "BD,"] {
            assert!(!is_valid_prefix(bad), "{bad}");
        }
        assert!(is_valid_key("height_1-a"));
        assert!(!is_valid_key(""));
        assert!(!is_valid_key("a b"));
        assert!(!is_valid_key("ABCDEFGHIJKLMNOPQ"));
    }
}
