use std::borrow::Cow;
use std::ffi::CStr;

#[derive(Clone, Copy, Debug, PartialEq)]
#[repr(u32)]
pub(crate) enum Encoding {
    Utf8,
    Utf8Bom,
    Utf16Le,
    Utf16Be,
}

impl Encoding {
    pub(crate) fn prefix(self) -> &'static [u8] {
        match self {
            Self::Utf8 => b"",
            Self::Utf8Bom => b"\xef\xbb\xbf",
            Self::Utf16Le => b"\xff\xfe",
            Self::Utf16Be => b"\xfe\xff",
        }
    }

    pub(crate) fn decode(bytes: &[u8]) -> Result<(Self, Cow<'_, str>), &'static CStr> {
        for encoding in [Self::Utf8Bom, Self::Utf16Le, Self::Utf16Be, Self::Utf8] {
            let Some(body) = bytes.strip_prefix(encoding.prefix()) else {
                continue;
            };
            let text = match encoding {
                Self::Utf8 | Self::Utf8Bom => Cow::Borrowed(
                    std::str::from_utf8(body)
                        .map_err(|_| c"Некорректный UTF-8. Для UTF-16 нужна метка BOM.")?,
                ),
                Self::Utf16Le | Self::Utf16Be => {
                    let error = c"Некорректный текст UTF-16.";
                    let units = body.chunks_exact(2);
                    if !units.remainder().is_empty() {
                        return Err(error);
                    }
                    let chars = char::decode_utf16(units.map(|pair| {
                        let pair = [pair[0], pair[1]];
                        if encoding == Self::Utf16Le {
                            u16::from_le_bytes(pair)
                        } else {
                            u16::from_be_bytes(pair)
                        }
                    }));
                    Cow::Owned(chars.collect::<Result<String, _>>().map_err(|_| error)?)
                }
            };
            return Ok((encoding, text));
        }
        unreachable!("UTF-8 has an empty prefix")
    }

    pub(crate) fn encode(self, text: &str) -> Cow<'_, [u8]> {
        match self {
            Self::Utf8 | Self::Utf8Bom => Cow::Borrowed(text.as_bytes()),
            Self::Utf16Le => Cow::Owned(text.encode_utf16().flat_map(u16::to_le_bytes).collect()),
            Self::Utf16Be => Cow::Owned(text.encode_utf16().flat_map(u16::to_be_bytes).collect()),
        }
    }
}

#[cfg(test)]
mod tests {
    use super::Encoding;
    #[test]
    fn preserves_order_bom_and_utf16_surrogate_pairs() {
        for encoding in [
            Encoding::Utf8,
            Encoding::Utf8Bom,
            Encoding::Utf16Le,
            Encoding::Utf16Be,
        ] {
            for source in ["", "я🌍\0\r\n", "\u{feff}x"] {
                let bytes = [encoding.prefix(), &encoding.encode(source)].concat();
                let (decoded, text) = Encoding::decode(&bytes).unwrap();
                // A leading literal U+FEFF also constitutes the signature of a UTF-8 file.
                assert_eq!([decoded.prefix(), &decoded.encode(&text)].concat(), bytes);
                if encoding != Encoding::Utf8 || !source.starts_with('\u{feff}') {
                    assert_eq!(decoded, encoding);
                    assert_eq!(text, source);
                }
            }
        }
        for bad in [&b"\xff"[..], b"\xff\xfe\x01", b"\xfe\xff\xd8\x00"] {
            assert!(Encoding::decode(bad).is_err());
        }
    }
}
