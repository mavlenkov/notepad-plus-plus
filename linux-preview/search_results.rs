use super::{View, messages::*, search, send_message};
use std::ffi::{CStr, c_char, c_void};
use std::ops::Range;
use std::ptr;

// The buffer is borrowed only for the synchronous callback. Offsets and lengths
// use Scintilla's UTF-8 bytes, regardless of the document's on-disk encoding.
#[repr(C)]
#[derive(Default)]
pub(super) struct SearchHit {
    pub start: isize,
    pub end: isize,
    pub line: isize,
    pub text: *const u8,
    pub text_size: usize,
    pub mark_start: usize,
    pub mark_end: usize,
    pub clipped: u32,
}

pub(super) type Receive = extern "C" fn(*mut c_void, *const SearchHit);
pub(super) type FindMatches =
    extern "C" fn(View, u32, u32, *const c_char, bool, *mut c_void, Receive) -> *const c_char;

fn report(
    view: View,
    found: Range<isize>,
    context: *mut c_void,
    receive: Receive,
) -> Result<(), &'static CStr> {
    let send = |id, value: isize, data| unsafe { send_message(view, id, value as usize, data) };
    let line = send(SCI_LINEFROMPOSITION, found.start, 0);
    let line_start = send(SCI_POSITIONFROMLINE, line, 0);
    let line_end = send(SCI_GETLINEENDPOSITION, line, 0);
    // Limit excerpts even for one-line documents that are hundreds of MB long.
    let mut start = line_start.max(found.start.min(line_end) - 96);
    let mut end = line_end.min(start.saturating_add(384));
    let continuation = |pos| send(SCI_GETCHARAT, pos, 0) & 0xc0 == 0x80;
    while start < line_end && continuation(start) {
        start += 1;
    }
    while end > start && end < line_end && continuation(end) {
        end -= 1;
    }
    let size = (end - start) as usize;
    let text = if size == 0 {
        b"".as_ptr()
    } else {
        let ptr = send(SCI_GETRANGEPOINTER, start, end - start) as *const u8;
        if ptr.is_null() {
            return Err(c"Не удалось прочитать строку для результатов поиска.");
        }
        ptr
    };
    let hit = SearchHit {
        start: found.start,
        end: found.end,
        line: line + 1,
        text,
        text_size: size,
        mark_start: (found.start.clamp(start, end) - start) as usize,
        mark_end: (found.end.clamp(start, end) - start) as usize,
        clipped: u32::from(start > line_start) | (u32::from(end < line_end) << 1),
    };
    receive(context, &hit);
    Ok(())
}

pub(super) extern "C" fn enumerate(
    view: View,
    mode: u32,
    options: u32,
    pattern: *const c_char,
    include_excerpt: bool,
    context: *mut c_void,
    receive: Receive,
) -> *const c_char {
    let pattern = unsafe { CStr::from_ptr(pattern) };
    match search::for_each_match(view, mode, options, pattern, |found| {
        if include_excerpt {
            report(view, found, context, receive)
        } else {
            let hit = SearchHit {
                start: found.start,
                end: found.end,
                ..SearchHit::default()
            };
            receive(context, &hit);
            Ok(())
        }
    }) {
        Ok(()) => ptr::null(),
        Err(error) => error.as_ptr(),
    }
}
