use std::borrow::Cow;
use std::ffi::CStr;

use crate::{FileReadOptions, legacy};

pub(crate) const AUTO: i32 = -1;
pub(crate) const STRICT_UNICODE: i32 = -2;

// Foreign callers can supply any integer. Unknown values are rejected before use.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(transparent)]
pub(crate) struct Encoding(pub(crate) u32);

pub(crate) struct Decoded<'a> {
    pub(crate) encoding: Encoding,
    pub(crate) text: Cow<'a, str>,
    pub(crate) ambiguous: bool,
    pub(crate) detected_ansi: bool,
}

impl<'a> Decoded<'a> {
    fn utf8(text: &'a str) -> Self {
        Self {
            encoding: Encoding::UTF8,
            text: Cow::Borrowed(text),
            ambiguous: false,
            detected_ansi: false,
        }
    }
}

impl Encoding {
    pub(crate) const UTF8: Self = Self(0);
    pub(crate) const UTF8_BOM: Self = Self(1);
    pub(crate) const UTF16_LE: Self = Self(2);
    pub(crate) const UTF16_BE: Self = Self(3);

    pub(crate) fn supported(self) -> bool {
        self.0 <= Self::UTF16_BE.0 || legacy::supported(self.0)
    }

    fn detected(value: i32) -> Option<Self> {
        if value == 65001 {
            Some(Self::UTF8)
        } else {
            let page = u32::try_from(value).ok()?;
            legacy::supported(page).then_some(Self(page))
        }
    }

    pub(crate) fn prefix(self) -> &'static [u8] {
        match self {
            Self::UTF8_BOM => b"\xef\xbb\xbf",
            Self::UTF16_LE => b"\xff\xfe",
            Self::UTF16_BE => b"\xfe\xff",
            _ => b"",
        }
    }

    pub(crate) fn decode(
        bytes: &[u8],
        options: FileReadOptions,
        declaration: impl FnOnce(&[u8]) -> i32,
        detect: impl FnOnce(&[u8]) -> i32,
    ) -> Result<Decoded<'_>, &'static CStr> {
        for encoding in [Self::UTF8_BOM, Self::UTF16_LE, Self::UTF16_BE] {
            if let Some(body) = bytes.strip_prefix(encoding.prefix()) {
                return encoding.decode_body(body);
            }
        }
        if options.requested >= 0 {
            return Self(options.requested as u32).decode_body(bytes);
        }
        if options.requested == STRICT_UNICODE {
            return Self::UTF8.decode_body(bytes);
        }
        if options.requested != AUTO {
            return Err(c"io.unknown-encoding");
        }
        if let Some(encoding) = Self::detected(declaration(bytes)) {
            return encoding.decode_body(bytes);
        }
        let utf8 = std::str::from_utf8(bytes).ok();
        if let Some(text) = utf8.filter(|s| !s.is_ascii()) {
            return Ok(Decoded::utf8(text));
        }
        if !bytes.is_empty()
            && let Some(page) = Self::detected(detect(bytes))
        {
            match page.decode_body(bytes) {
                // A detector can identify the initial block and miss a bad sequence later.
                Err(error) if error == c"io.invalid-codepage" || error == c"io.invalid-utf8" => {}
                result => return result,
            }
        }
        let system_ansi = u32::try_from(options.ansi_codepage)
            .ok()
            .filter(|&page| legacy::supported(page))
            .map(Self);
        // Utf8_16_Read excludes NUL from 7-bit text on legacy ANSI systems.
        // In a UTF-8 Linux locale, keep valid text with embedded NUL editable as UTF-8.
        if let Some(text) = utf8
            && (system_ansi.is_none() || (options.open_ansi_as_utf8 && !bytes.contains(&0)))
        {
            return Ok(Decoded::utf8(text));
        }
        let fallback = system_ansi.unwrap_or(Self(1252));
        match fallback.decode_body(bytes) {
            Ok(mut decoded) => {
                decoded.detected_ansi = system_ansi.is_some();
                Ok(decoded)
            }
            // Keep even an incomplete multibyte file accessible, without claiming
            // it uses the system page when only the single-byte fallback worked.
            Err(error) if fallback != Self(1252) && error == c"io.invalid-codepage" => {
                Self(1252).decode_body(bytes)
            }
            result => result,
        }
    }

    fn decode_body(self, body: &[u8]) -> Result<Decoded<'_>, &'static CStr> {
        let (text, ambiguous) = match self {
            Self::UTF8 | Self::UTF8_BOM => (
                Cow::Borrowed(std::str::from_utf8(body).map_err(|_| c"io.invalid-utf8")?),
                false,
            ),
            Self::UTF16_LE | Self::UTF16_BE => {
                let error = c"io.invalid-utf16";
                let units = body.chunks_exact(2);
                if !units.remainder().is_empty() {
                    return Err(error);
                }
                let chars = char::decode_utf16(units.map(|pair| {
                    let pair = [pair[0], pair[1]];
                    if self == Self::UTF16_LE {
                        u16::from_le_bytes(pair)
                    } else {
                        u16::from_be_bytes(pair)
                    }
                }));
                (
                    Cow::Owned(chars.collect::<Result<String, _>>().map_err(|_| error)?),
                    false,
                )
            }
            _ if body.is_ascii() && legacy::supported(self.0) => {
                (Cow::Borrowed(std::str::from_utf8(body).unwrap()), false)
            }
            _ => {
                let (text, ambiguous) = legacy::decode(self.0, body)?;
                (Cow::Owned(text), ambiguous)
            }
        };
        Ok(Decoded {
            encoding: self,
            text,
            ambiguous,
            detected_ansi: false,
        })
    }

    pub(crate) fn encode(self, text: &str) -> Result<Cow<'_, [u8]>, &'static CStr> {
        Ok(match self {
            Self::UTF8 | Self::UTF8_BOM => Cow::Borrowed(text.as_bytes()),
            Self::UTF16_LE => Cow::Owned(text.encode_utf16().flat_map(u16::to_le_bytes).collect()),
            Self::UTF16_BE => Cow::Owned(text.encode_utf16().flat_map(u16::to_be_bytes).collect()),
            _ if text.is_ascii() && legacy::supported(self.0) => Cow::Borrowed(text.as_bytes()),
            _ => Cow::Owned(legacy::encode(self.0, text)?),
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn options(requested: i32) -> FileReadOptions {
        FileReadOptions {
            requested,
            ..FileReadOptions::default()
        }
    }

    #[test]
    fn preserves_order_bom_and_utf16_surrogate_pairs() {
        for encoding in [
            Encoding::UTF8,
            Encoding::UTF8_BOM,
            Encoding::UTF16_LE,
            Encoding::UTF16_BE,
        ] {
            for source in ["", "я🌍\0\r\n", "\u{feff}x"] {
                let bytes = [encoding.prefix(), &encoding.encode(source).unwrap()].concat();
                let d = Encoding::decode(&bytes, options(STRICT_UNICODE), |_| -1, |_| -1).unwrap();
                assert_eq!(
                    [d.encoding.prefix(), &d.encoding.encode(&d.text).unwrap()].concat(),
                    bytes
                );
                if encoding != Encoding::UTF8 || !source.starts_with('\u{feff}') {
                    assert_eq!(d.encoding, encoding);
                    assert_eq!(d.text, source);
                }
            }
        }
        for bad in [&b"\xff"[..], b"\xff\xfe\x01", b"\xfe\xff\xd8\x00"] {
            assert!(Encoding::decode(bad, options(STRICT_UNICODE), |_| -1, |_| -1).is_err());
        }
    }

    #[test]
    fn selects_bom_then_explicit_or_declared_then_utf8_detector_and_ansi_fallback() {
        let decode = |data: &[u8], requested, declared, detected| {
            Encoding::decode(data, options(requested), |_| declared, |_| detected)
                .map(|d| (d.encoding, d.text.into_owned()))
        };
        assert_eq!(
            decode(b"\xff\xfe\x2f\x04", 1252, 1253, 1251).unwrap(),
            (Encoding::UTF16_LE, "Я".into())
        );
        assert_eq!(
            decode(b"\xe0", 1251, 1252, 1250).unwrap(),
            (Encoding(1251), "а".into())
        );
        assert_eq!(
            decode(b"\xc3\xa9", AUTO, 1252, 1253).unwrap(),
            (Encoding(1252), "Ã©".into())
        );
        assert_eq!(
            decode(b"\xc3\xa9", AUTO, -1, 1251).unwrap(),
            (Encoding::UTF8, "é".into())
        );
        assert_eq!(
            decode(b"\x9f", AUTO, -1, 866).unwrap(),
            (Encoding(866), "Я".into())
        );
        assert_eq!(
            decode(b"\xe9", AUTO, -1, -1).unwrap(),
            (Encoding(1252), "é".into())
        );
        assert!(decode(b"\x9f", STRICT_UNICODE, -1, 866).is_err());
        assert!(decode(b"", 99999, -1, -1).is_err());
        assert_eq!(
            decode(b"\x82", AUTO, -1, 932).unwrap(),
            (Encoding(1252), "‚".into())
        );
        assert!(decode(b"\x82", 932, -1, -1).is_err());
        assert!(decode(b"\x82", AUTO, 932, -1).is_err());
    }

    #[test]
    fn applies_ansi_preference_to_undecided_seven_bit_and_empty_files() {
        for ansi_codepage in [-1, 1251] {
            for open_ansi_as_utf8 in [true, false] {
                let read = FileReadOptions {
                    ansi_codepage,
                    open_ansi_as_utf8,
                    ..options(AUTO)
                };
                for raw in [&b""[..], b"plain ASCII", b"a\t b\r\n"] {
                    let decoded = Encoding::decode(raw, read, |_| -1, |_| -1).unwrap();
                    let ansi = ansi_codepage == 1251 && !open_ansi_as_utf8;
                    assert_eq!(decoded.detected_ansi, ansi);
                    assert_eq!(
                        decoded.encoding,
                        if ansi { Encoding(1251) } else { Encoding::UTF8 }
                    );
                    assert_eq!(
                        decoded.encoding.encode(&decoded.text).unwrap().as_ref(),
                        raw
                    );
                }
                let binary = Encoding::decode(b"a\0x", read, |_| -1, |_| -1).unwrap();
                assert_eq!(binary.detected_ansi, ansi_codepage == 1251);
                assert_eq!(
                    binary.encoding,
                    if ansi_codepage == 1251 {
                        Encoding(1251)
                    } else {
                        Encoding::UTF8
                    }
                );
                assert_eq!(binary.text.as_bytes(), b"a\0x");
            }
        }
    }

    #[test]
    fn valid_utf8_with_nul_can_accept_new_unicode_text_on_a_utf8_system() {
        for open_ansi_as_utf8 in [true, false] {
            let read = FileReadOptions {
                ansi_codepage: -1,
                open_ansi_as_utf8,
                ..options(AUTO)
            };
            let original = b"ID\0value";
            let mut file = Encoding::decode(original, read, |_| -1, |_| -1).unwrap();
            file.text.to_mut().push_str(" Я🌍");
            assert_eq!(
                file.encoding.encode(&file.text).unwrap().as_ref(),
                [original.as_slice(), " Я🌍".as_bytes()].concat()
            );
        }
    }

    #[test]
    fn ansi_fallback_is_distinct_from_declared_detected_and_explicit_system_page() {
        let raw = &[0xdf]; // Я in Windows-1251
        for open_ansi_as_utf8 in [false, true] {
            let read = FileReadOptions {
                ansi_codepage: 1251,
                open_ansi_as_utf8,
                ..options(AUTO)
            };
            let ansi = Encoding::decode(raw, read, |_| -1, |_| -1).unwrap();
            assert_eq!(
                (ansi.encoding, ansi.text.as_ref(), ansi.detected_ansi),
                (Encoding(1251), "Я", true)
            );
            for (requested, declared, guessed) in
                [(AUTO, 1251, -1), (AUTO, -1, 1251), (1251, -1, -1)]
            {
                for input in [&raw[..], &b"x"[..]] {
                    let known = Encoding::decode(
                        input,
                        FileReadOptions { requested, ..read },
                        |_| declared,
                        |_| guessed,
                    )
                    .unwrap();
                    assert_eq!(
                        (known.encoding, known.detected_ansi),
                        (Encoding(1251), false)
                    );
                }
            }
            for (input, expected) in [
                ("Я".as_bytes(), Encoding::UTF8),
                (&b"\xef\xbb\xbfA"[..], Encoding::UTF8_BOM),
            ] {
                let unicode = Encoding::decode(input, read, |_| -1, |_| 1251).unwrap();
                assert_eq!((unicode.encoding, unicode.detected_ansi), (expected, false));
            }
            let garbled = Encoding::decode(
                &[0x82],
                FileReadOptions {
                    ansi_codepage: 932,
                    ..read
                },
                |_| -1,
                |_| -1,
            )
            .unwrap();
            assert_eq!(
                (garbled.encoding, garbled.detected_ansi),
                (Encoding(1252), false)
            );
        }
    }

    #[test]
    fn strict_monitoring_keeps_unicode_across_ansi_preference_changes() {
        let read = FileReadOptions {
            ansi_codepage: 1251,
            open_ansi_as_utf8: false,
            ..options(STRICT_UNICODE)
        };
        let skip = |_: &[u8]| unreachable!("strict monitoring must not run an encoding detector");
        let ascii = Encoding::decode(b"ASCII", read, skip, skip).unwrap();
        assert_eq!(
            (ascii.encoding, ascii.detected_ansi),
            (Encoding::UTF8, false)
        );
        assert!(Encoding::decode(&[0xd0], read, skip, skip).is_err());
        for (input, expected) in [
            (&b"\xef\xbb\xbf"[..], Encoding::UTF8_BOM),
            (b"\xff\xfeA\0", Encoding::UTF16_LE),
        ] {
            let bom = Encoding::decode(input, read, skip, skip).unwrap();
            assert_eq!((bom.encoding, bom.detected_ansi), (expected, false));
        }
    }
}
