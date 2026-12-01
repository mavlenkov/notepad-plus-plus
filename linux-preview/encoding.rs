use std::borrow::Cow;
use std::ffi::CStr;

use crate::legacy;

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
        requested: i32,
        declaration: impl FnOnce(&[u8]) -> i32,
        detect: impl FnOnce(&[u8]) -> i32,
    ) -> Result<Decoded<'_>, &'static CStr> {
        for encoding in [Self::UTF8_BOM, Self::UTF16_LE, Self::UTF16_BE] {
            if let Some(body) = bytes.strip_prefix(encoding.prefix()) {
                return encoding.decode_body(body);
            }
        }
        if requested >= 0 {
            return Self(requested as u32).decode_body(bytes);
        }
        if requested == STRICT_UNICODE {
            return Self::UTF8.decode_body(bytes);
        }
        if requested != AUTO {
            return Err(c"io.unknown-encoding");
        }
        if let Some(encoding) = Self::detected(declaration(bytes)) {
            return encoding.decode_body(bytes);
        }
        if let Ok(text) = std::str::from_utf8(bytes) {
            return Ok(Decoded {
                encoding: Self::UTF8,
                text: Cow::Borrowed(text),
                ambiguous: false,
            });
        }
        let page = Self::detected(detect(bytes))
            .filter(|page| *page != Self::UTF8)
            .unwrap_or(Self(1252));
        match page.decode_body(bytes) {
            Err(error) if error == c"io.invalid-codepage" => Self(1252).decode_body(bytes),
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
                let d = Encoding::decode(&bytes, STRICT_UNICODE, |_| -1, |_| -1).unwrap();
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
            assert!(Encoding::decode(bad, STRICT_UNICODE, |_| -1, |_| -1).is_err());
        }
    }

    #[test]
    fn selects_bom_then_explicit_or_declared_then_utf8_detector_and_ansi_fallback() {
        let decode = |data: &[u8], requested, declared, detected| {
            Encoding::decode(data, requested, |_| declared, |_| detected)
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
}
