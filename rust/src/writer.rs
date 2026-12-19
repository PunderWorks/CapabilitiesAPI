//! Builds one CAPI line in a caller's buffer: `CAPI`, then comma-separated
//! fields, then the checksum.

use crate::checksum::write_checksum;
use crate::text::is_printable;

const CHECKSUM_LENGTH: usize = 3;

/// Writes a line field by field. Any invalid field or overflow makes
/// [`finish`](Self::finish) return `None`.
#[derive(Debug)]
pub struct LineWriter<'b> {
    buffer: &'b mut [u8],
    limit: usize, // most characters before the checksum
    length: usize,
    request: bool,
    ok: bool,
}

impl<'b> LineWriter<'b> {
    /// A writer into `buffer`. `max_length` is the line limit, checksum
    /// included: [`MAX_REQUEST_LENGTH`](crate::MAX_REQUEST_LENGTH) or
    /// [`MAX_REPLY_LENGTH`](crate::MAX_REPLY_LENGTH). A request writer refuses
    /// `*` inside a text field.
    pub fn new(buffer: &'b mut [u8], max_length: usize, request: bool) -> Self {
        let limit = buffer.len().min(max_length).saturating_sub(CHECKSUM_LENGTH);
        let mut writer = Self {
            ok: buffer.len() > CHECKSUM_LENGTH,
            buffer,
            limit,
            length: 0,
            request,
        };
        writer.append_raw(b"CAPI");
        writer
    }

    fn append_raw(&mut self, text: &[u8]) {
        if !self.ok || text.is_empty() {
            return;
        }
        if text.len() > self.limit - self.length {
            self.ok = false;
            return;
        }
        self.buffer[self.length..self.length + text.len()].copy_from_slice(text);
        self.length += text.len();
    }

    /// Appends a character to the current field, with no comma before it.
    pub fn append(&mut self, c: u8) {
        self.append_raw(&[c]);
    }

    /// Appends `,` and the field. A field can't contain a comma.
    pub fn field(&mut self, text: &str) {
        if text.contains(',') || !is_printable(text.as_bytes()) {
            self.ok = false;
        }
        if self.request && text.contains('*') && text != "*" {
            self.ok = false;
        }
        self.append(b',');
        self.append_raw(text.as_bytes());
    }

    /// Appends `,` and free text that may contain commas: the last field of a
    /// DESC line.
    pub fn free_text(&mut self, text: &str) {
        if !is_printable(text.as_bytes()) {
            self.ok = false;
        }
        self.append(b',');
        self.append_raw(text.as_bytes());
    }

    fn digits(&mut self, mut value: u32, base: u32) {
        const DIGITS: &[u8; 16] = b"0123456789ABCDEF";
        let mut out = [0u8; 10];
        let mut count = 0;
        loop {
            out[count] = DIGITS[(value % base) as usize];
            count += 1;
            value /= base;
            if value == 0 {
                break;
            }
        }
        self.append(b',');
        while count > 0 {
            count -= 1;
            self.append(out[count]);
        }
    }

    /// Appends `,` and a decimal number.
    pub fn number(&mut self, value: u32) {
        self.digits(value, 10);
    }

    /// Appends `,` and a number, or only `,` (an empty field) for `None`.
    pub fn optional_number(&mut self, value: Option<u32>) {
        match value {
            Some(value) => self.number(value),
            None => self.append(b','),
        }
    }

    /// Appends `,` and a signed 32-bit decimal integer (handles `i32::MIN`).
    pub fn signed_number(&mut self, value: i32) {
        if value >= 0 {
            self.number(value.unsigned_abs());
            return;
        }
        let mut mag = value.unsigned_abs();
        let mut out = [0u8; 10];
        let mut count = 0;
        loop {
            out[count] = b'0' + u8::try_from(mag % 10).unwrap_or(0);
            count += 1;
            mag /= 10;
            if mag == 0 {
                break;
            }
        }
        self.append(b',');
        self.append(b'-');
        while count > 0 {
            count -= 1;
            self.append(out[count]);
        }
    }

    /// Appends `,` and a signed number, or only `,` for `None`.
    pub fn optional_signed_number(&mut self, value: Option<i32>) {
        match value {
            Some(value) => self.signed_number(value),
            None => self.append(b','),
        }
    }

    /// Appends `,` and uppercase hex digits.
    pub fn hex(&mut self, value: u32) {
        self.digits(value, 16);
    }

    /// Appends `,` and 6 uppercase hex digits (`RRGGBB`). Fails if `value > 0xFFFFFF`.
    pub fn rgb(&mut self, value: u32) {
        const DIGITS: &[u8; 16] = b"0123456789ABCDEF";
        if value > 0x00FF_FFFF {
            self.ok = false;
            return;
        }
        self.append(b',');
        for shift in [20, 16, 12, 8, 4, 0] {
            self.append(DIGITS[((value >> shift) & 0x0F) as usize]);
        }
    }

    /// Appends `,` and 6 uppercase hex digits, or only `,` for `None`.
    pub fn optional_rgb(&mut self, value: Option<u32>) {
        match value {
            Some(value) => self.rgb(value),
            None => self.append(b','),
        }
    }

    /// Marks the line invalid, for a caller that finds a bad value.
    pub fn fail(&mut self) {
        self.ok = false;
    }

    /// Appends the checksum. Returns the line's length, or `None` if anything
    /// was invalid or didn't fit.
    #[must_use]
    pub fn finish(self) -> Option<usize> {
        if !self.ok {
            return None;
        }
        let checksum = write_checksum(&self.buffer[..self.length]);
        self.buffer[self.length..self.length + CHECKSUM_LENGTH].copy_from_slice(&checksum);
        Some(self.length + CHECKSUM_LENGTH)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{MAX_REPLY_LENGTH, MAX_REQUEST_LENGTH};

    fn written(buffer: &[u8], length: Option<usize>) -> &str {
        core::str::from_utf8(&buffer[..length.expect("line written")]).unwrap()
    }

    #[test]
    fn writes_fields_and_checksum() {
        let mut buffer = [0u8; 64];
        let mut line = LineWriter::new(&mut buffer, MAX_REQUEST_LENGTH, true);
        line.field("*");
        line.field("WHO?");
        line.number(7);
        let length = line.finish();
        assert_eq!(written(&buffer, length), "CAPI,*,WHO?,7*62");

        let mut buffer = [0u8; 180];
        let mut line = LineWriter::new(&mut buffer, MAX_REPLY_LENGTH, false);
        line.hex(0x1F);
        line.hex(0);
        line.optional_number(None);
        line.optional_number(Some(4_294_967_295));
        line.signed_number(i32::MIN);
        line.optional_signed_number(None);
        line.optional_signed_number(Some(42));
        line.rgb(0x00_0F_A0);
        line.optional_rgb(None);
        line.free_text("a, b");
        line.field("*ON");
        let length = line.finish();
        assert!(
            written(&buffer, length).starts_with("CAPI,1F,0,,4294967295,-2147483648,,42,000FA0,,a, b,*ON*")
        );
    }

    #[test]
    fn refuses_bad_fields() {
        let mut buffer = [0u8; 64];
        let cases: [fn(&mut LineWriter); 6] = [
            |line| line.field("a,b"),
            |line| line.field("\t"),
            |line| line.field("a*"),
            |line| line.free_text("\t"),
            |line| line.rgb(0x0100_0000),
            |line| line.fail(),
        ];
        for case in cases {
            let mut line = LineWriter::new(&mut buffer, MAX_REQUEST_LENGTH, true);
            case(&mut line);
            assert_eq!(line.finish(), None);
        }
    }

    #[test]
    fn stops_at_the_limit() {
        // "CAPI" + ",ABCD" fills 9 of a 12-character line.
        let mut buffer = [0u8; 64];
        let mut line = LineWriter::new(&mut buffer, 12, false);
        line.field("ABCD");
        assert_eq!(line.finish(), Some(12));
        let mut line = LineWriter::new(&mut buffer, 12, false);
        line.field("ABCDE");
        assert_eq!(line.finish(), None);
        // The buffer limits it too.
        let mut small = [0u8; 8];
        let mut line = LineWriter::new(&mut small, MAX_REPLY_LENGTH, false);
        line.field("A");
        assert_eq!(line.finish(), None);
        let mut tiny = [0u8; 3];
        assert_eq!(LineWriter::new(&mut tiny, MAX_REPLY_LENGTH, false).finish(), None);
    }
}
