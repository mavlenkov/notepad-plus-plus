use super::{View, messages::*, send_message};
use std::slice;

#[repr(C)]
#[derive(Default)]
pub(super) struct DocumentStats {
    bytes: usize,
    lines: usize,
    characters: usize,
    words: usize,
    selected_bytes: usize,
    selected_characters: usize,
    selected_ranges: usize,
}

fn count_text(text: &[u8]) -> (usize, usize) {
    // The negated character class in Notepad_plus::wordCount uses ASCII separators.
    const SEPARATORS: &[u8] = b" \t\\.,;:!?()+\r\n-*/=][{}&~\"'`|@$%<>^";
    let mut characters = 0;
    let mut words = 0;
    let mut in_word = false;
    for &byte in text {
        if byte & 0xc0 == 0x80 {
            continue;
        }
        characters += usize::from(!matches!(byte, b'\r' | b'\n'));
        let word = !SEPARATORS.contains(&byte);
        words += usize::from(word && !in_word);
        in_word = word;
    }
    (characters, words)
}

pub(super) extern "C" fn collect(view: View, output: *mut DocumentStats) -> bool {
    let send = |id, value, data| unsafe { send_message(view, id, value, data) };
    let bytes = send(SCI_GETLENGTH, 0, 0) as usize;
    let mut stats = DocumentStats {
        bytes,
        lines: send(SCI_GETLINECOUNT, 0, 0) as usize,
        ..Default::default()
    };
    if bytes > 0 {
        // Consume the borrowed buffer before making another Scintilla call.
        let ptr = send(SCI_GETCHARACTERPOINTER, 0, 0) as *const u8;
        if ptr.is_null() {
            return false;
        }
        (stats.characters, stats.words) = count_text(unsafe { slice::from_raw_parts(ptr, bytes) });
    }
    let selections = send(SCI_GETSELECTIONS, 0, 0) as usize;
    for index in 0..selections {
        let start = send(SCI_GETSELECTIONNSTART, index, 0);
        let end = send(SCI_GETSELECTIONNEND, index, 0);
        stats.selected_bytes += (end - start) as usize;
        stats.selected_characters += send(SCI_COUNTCHARACTERS, start as usize, end) as usize;
    }
    stats.selected_ranges = if selections == 1 {
        usize::from(stats.selected_bytes > 0)
    } else if send(SCI_SELECTIONISRECTANGLE, 0, 0) != 0 {
        1
    } else {
        selections
    };
    unsafe { *output = stats };
    true
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn counts_unicode_without_line_endings_and_splits_on_upstream_delimiters() {
        assert_eq!(count_text(b""), (0, 0));
        assert_eq!(count_text("ёлка🌲\r\nfoo_bar#2 / 3+4".as_bytes()), (20, 4));
        assert_eq!(count_text(b"\r\n\r\t.,\\\"@"), (6, 0));
    }
}
