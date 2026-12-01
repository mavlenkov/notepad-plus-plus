use std::ffi::{CStr, CString, OsStr, c_char, c_void};
use std::fs;
use std::io::ErrorKind;
use std::os::unix::ffi::OsStrExt;
use std::path::Path;
use std::ptr;
use std::slice;

#[allow(dead_code)]
mod messages {
    include!(concat!(env!("PREVIEW_BUILD_DIR"), "/messages.rs"));
}
use messages::*;
mod encoding;
mod search;
mod search_results;
mod sort_lines;
mod summary;
use encoding::Encoding;

type View = *mut c_void;
type Search =
    extern "C" fn(View, u32, u32, u32, *const c_char, *const c_char, *mut isize) -> *const c_char;
type Load = extern "C" fn(View, *const c_char, *mut DocumentInfo) -> *const c_char;
type Restore =
    extern "C" fn(View, *const u8, usize, Encoding, u32, *mut DocumentInfo) -> *const c_char;
type Save = extern "C" fn(View, *mut c_void, *mut DocumentInfo, bool) -> *const c_char;
type SortLines = unsafe extern "C" fn(
    *const *const c_char,
    *const usize,
    usize,
    u32,
    bool,
    usize,
    usize,
    *mut usize,
) -> isize;

#[repr(C)]
struct DocumentInfo {
    endings: *const c_char,
    encoding: Encoding,
    digest: [u8; 32],
}

unsafe extern "C" {
    fn open_window(
        argc: i32,
        argv: *mut *mut c_char,
        load: Load,
        restore: Restore,
        save: Save,
        search: Search,
        matches: search_results::FindMatches,
        stats: extern "C" fn(View, *mut summary::DocumentStats) -> bool,
        sort: SortLines,
    ) -> i32;
    fn send_message(view: View, id: u32, value: usize, data: isize) -> isize;
    fn install_document(view: View, bytes: *const u8, length: usize) -> bool;
    fn commit_bytes(
        file: *mut c_void,
        bytes: *const u8,
        length: usize,
        prefix: *const u8,
        prefix_length: usize,
    ) -> bool;
    fn hash_file_bytes(
        prefix: *const u8,
        prefix_length: usize,
        bytes: *const u8,
        length: usize,
        digest: *mut u8,
    );
}

fn file_digest(prefix: &[u8], bytes: &[u8]) -> [u8; 32] {
    let mut digest = [0; 32];
    unsafe {
        hash_file_bytes(
            prefix.as_ptr(),
            prefix.len(),
            bytes.as_ptr(),
            bytes.len(),
            digest.as_mut_ptr(),
        )
    }
    digest
}

fn line_endings(text: &[u8], default_mode: u32) -> (u32, &'static CStr) {
    let mut bytes = text.iter().copied().peekable();
    let mut first = None;
    while let Some(byte) = bytes.next() {
        let mode = match byte {
            b'\r' if bytes.next_if_eq(&b'\n').is_some() => SC_EOL_CRLF,
            b'\r' => SC_EOL_CR,
            b'\n' => SC_EOL_LF,
            _ => continue,
        };
        let first_mode = *first.get_or_insert(mode);
        if first_mode != mode {
            return (first_mode, c"mixed");
        }
    }
    match first {
        Some(SC_EOL_CRLF) => (SC_EOL_CRLF, c"CRLF"),
        Some(SC_EOL_CR) => (SC_EOL_CR, c"CR"),
        Some(_) => (SC_EOL_LF, c"LF"),
        None => match default_mode {
            SC_EOL_CRLF => (SC_EOL_CRLF, c"CRLF-input"),
            SC_EOL_CR => (SC_EOL_CR, c"CR-input"),
            _ => (SC_EOL_LF, c"LF-input"),
        },
    }
}

fn read_error(error: std::io::Error) -> &'static CStr {
    match error.kind() {
        ErrorKind::NotFound => c"io.file-not-found",
        ErrorKind::PermissionDenied => c"io.read-permission",
        _ => c"io.read-file",
    }
}

fn read_file(path: &Path) -> Result<Vec<u8>, &'static CStr> {
    if !fs::metadata(path).map_err(read_error)?.is_file() {
        return Err(c"io.regular-file");
    }
    fs::read(path).map_err(read_error)
}

// A null path opens the embedded sample. An empty path starts a blank tab.
extern "C" fn load_document(
    view: View,
    path: *const c_char,
    info: *mut DocumentInfo,
) -> *const c_char {
    let source = if path.is_null() {
        None
    } else {
        Some(unsafe { CStr::from_ptr(path) }.to_bytes())
    };
    let data = match source {
        None => include_str!("пример.rs")
            .replace("\r\n", "\n")
            .replace('\n', "\r\n")
            .into_bytes(),
        Some(b"") => Vec::new(),
        Some(bytes) => match read_file(Path::new(OsStr::from_bytes(bytes))) {
            Ok(bytes) => bytes,
            Err(reason) => return reason.as_ptr(),
        },
    };
    let (encoding, text) = match Encoding::decode(&data) {
        Ok(decoded) => decoded,
        Err(reason) => return reason.as_ptr(),
    };
    let error = install_text(view, text.as_bytes(), encoding, SC_EOL_LF, info);
    if error.is_null() && source.is_some_and(|path| !path.is_empty()) {
        unsafe { (*info).digest = file_digest(&[], &data) };
    }
    error
}

extern "C" fn restore_document(
    view: View,
    bytes: *const u8,
    length: usize,
    encoding: Encoding,
    mode: u32,
    info: *mut DocumentInfo,
) -> *const c_char {
    let text = if length == 0 {
        &[]
    } else {
        unsafe { slice::from_raw_parts(bytes, length) }
    };
    if std::str::from_utf8(text).is_err() {
        return c"io.backup-utf8".as_ptr();
    }
    install_text(view, text, encoding, mode, info)
}

fn install_text(
    view: View,
    text: &[u8],
    encoding: Encoding,
    default_mode: u32,
    info: *mut DocumentInfo,
) -> *const c_char {
    let (eol, endings) = line_endings(text, default_mode);
    if !unsafe { install_document(view, text.as_ptr(), text.len()) } {
        return c"io.create-document".as_ptr();
    }

    let send = |id, value, data| unsafe { send_message(view, id, value, data) };
    send(SCI_SETCODEPAGE, SC_CP_UTF8 as usize, 0);
    send(SCI_SETEOLMODE, eol as usize, 0);
    send(SCI_SETUNDOCOLLECTION, 1, 0);
    send(SCI_SETSAVEPOINT, 0, 0);
    send(SCI_GOTOPOS, 0, 0);
    unsafe {
        *info = DocumentInfo {
            endings: endings.as_ptr(),
            encoding,
            digest: [0; 32],
        }
    };
    ptr::null()
}

extern "C" fn save_document(
    view: View,
    file: *mut c_void,
    info: *mut DocumentInfo,
    mark_saved: bool,
) -> *const c_char {
    let send = |id, value, data| unsafe { send_message(view, id, value, data) };
    let Ok(length) = usize::try_from(send(SCI_GETLENGTH, 0, 0)) else {
        return c"io.document-size".as_ptr();
    };
    let default_mode = send(SCI_GETEOLMODE, 0, 0) as u32;
    // Scintilla owns this buffer. Read it synchronously before sending another message.
    let text = if length == 0 {
        &[][..]
    } else {
        let data = send(SCI_GETCHARACTERPOINTER, 0, 0) as *const u8;
        if data.is_null() {
            return c"io.read-editor".as_ptr();
        }
        unsafe { slice::from_raw_parts(data, length) }
    };
    let Ok(source) = std::str::from_utf8(text) else {
        return c"io.buffer-utf8".as_ptr();
    };
    let info = unsafe { &mut *info };
    let bytes = info.encoding.encode(source);
    let prefix = info.encoding.prefix();
    if !unsafe {
        commit_bytes(
            file,
            bytes.as_ptr(),
            bytes.len(),
            prefix.as_ptr(),
            prefix.len(),
        )
    } {
        return c"io.write-document".as_ptr();
    }
    if mark_saved {
        info.digest = file_digest(prefix, &bytes);
        let (eol, endings) = line_endings(text, default_mode);
        info.endings = endings.as_ptr();
        send(SCI_SETEOLMODE, eol as usize, 0);
        send(SCI_SETSAVEPOINT, 0, 0);
    }
    ptr::null()
}

// C++ owns all slices for the duration of the call. Return an index for each
// output line, or the zero-based input line that could not be sorted.
unsafe extern "C" fn sort_line_order(
    data: *const *const c_char,
    lengths: *const usize,
    count: usize,
    kind: u32,
    descending: bool,
    first_column: usize,
    last_column: usize,
    output: *mut usize,
) -> isize {
    if count == 0 {
        return -1;
    }
    let data = unsafe { slice::from_raw_parts(data, count) };
    let lengths = unsafe { slice::from_raw_parts(lengths, count) };
    let mut lines = Vec::with_capacity(count);
    for (i, (&ptr, &len)) in data.iter().zip(lengths).enumerate() {
        let bytes = if len == 0 {
            &[]
        } else {
            unsafe { slice::from_raw_parts(ptr.cast::<u8>(), len) }
        };
        match std::str::from_utf8(bytes) {
            Ok(text) => lines.push(text),
            Err(_) => return i as isize,
        }
    }
    match sort_lines::order(&lines, kind, descending, (first_column, last_column)) {
        Ok(order) => {
            unsafe { slice::from_raw_parts_mut(output, count) }.copy_from_slice(&order);
            -1
        }
        Err(line) => line as isize,
    }
}

fn main() {
    let mut args: Vec<_> = std::env::args_os()
        .map(|value| {
            CString::new(value.as_bytes())
                .expect("Unix argument")
                .into_bytes_with_nul()
        })
        .collect();
    let mut argv: Vec<_> = args
        .iter_mut()
        .map(|value| value.as_mut_ptr().cast())
        .collect();
    argv.push(ptr::null_mut());
    std::process::exit(unsafe {
        open_window(
            args.len() as i32,
            argv.as_mut_ptr(),
            load_document,
            restore_document,
            save_document,
            search::execute,
            search_results::enumerate,
            summary::collect,
            sort_line_order,
        )
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reports_the_file_endings_and_uses_the_first_for_new_lines() {
        assert_eq!(line_endings(b"a\rb\r", SC_EOL_LF), (SC_EOL_CR, c"CR"));
        assert_eq!(line_endings(b"a\nb\n", SC_EOL_LF), (SC_EOL_LF, c"LF"));
        assert_eq!(
            line_endings(b"a\r\nb\r\n", SC_EOL_LF),
            (SC_EOL_CRLF, c"CRLF")
        );
        assert_eq!(
            line_endings(b"a\r\nb\nc", SC_EOL_LF),
            (SC_EOL_CRLF, c"mixed")
        );
        assert_eq!(line_endings(b"a\nb\rc", SC_EOL_LF), (SC_EOL_LF, c"mixed"));
        assert_eq!(
            line_endings(b"one line", SC_EOL_LF),
            (SC_EOL_LF, c"LF-input")
        );
        assert_eq!(line_endings(b"", SC_EOL_CRLF), (SC_EOL_CRLF, c"CRLF-input"));
    }
}
