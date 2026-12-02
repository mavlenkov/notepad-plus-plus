use std::borrow::Cow;
use std::collections::HashMap;
use std::sync::{Mutex, OnceLock};
use std::ffi::{CStr, CString, OsStr, c_char, c_void};
use std::fs;
use std::io::{self, ErrorKind, Read};
use std::os::fd::FromRawFd;
use std::os::unix::ffi::OsStrExt;
use std::os::unix::fs::MetadataExt;
use std::path::Path;
use std::ptr;
use std::slice;

#[allow(dead_code)]
mod messages {
    include!(concat!(env!("PREVIEW_BUILD_DIR"), "/messages.rs"));
}
use messages::*;
mod encoding;
mod legacy;
mod search;
mod search_results;
mod sort_lines;
mod summary;
use encoding::Encoding;

type View = *mut c_void;
type Search =
    extern "C" fn(View, u32, u32, u32, *const c_char, *const c_char, *mut isize) -> *const c_char;
type Load = extern "C" fn(View, *const c_char, FileReadOptions, *mut DocumentInfo) -> *const c_char;
type Restore =
    extern "C" fn(View, *const u8, usize, Encoding, u32, *const c_char, *const u8, usize, *mut DocumentInfo) -> *const c_char;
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

// New-document preferences are captured on the GUI thread before a background read.
#[repr(C)]
#[derive(Clone, Copy)]
struct FileReadOptions {
    requested: i32,
    default_eol: u32,
    ansi_codepage: i32,
    open_ansi_as_utf8: bool,
    need_digest: bool,
}

impl Default for FileReadOptions {
    fn default() -> Self {
        Self {
            requested: encoding::AUTO,
            default_eol: SC_EOL_CRLF,
            ansi_codepage: -1,
            open_ansi_as_utf8: true,
            need_digest: false,
        }
    }
}

#[repr(C)]
struct DocumentInfo {
    endings: *const c_char,
    encoding: Encoding,
    digest: [u8; 32],
    non_roundtrip_encoding: u32,
    detected_ansi: bool,
    // Metadata of the read inode, captured on the same file descriptor after the
    // read. Zeros when the document does not come from a file snapshot.
    device: u64,
    inode: u64,
    size: u64,
    mtime_sec: i64,
    mtime_nsec: i64,
    ctime_sec: i64,
    ctime_nsec: i64,
}

#[repr(C)]
struct FileIdentity {
    device: u64,
    inode: u64,
}

// prepare transfers one owned snapshot to C++. install borrows it on the GUI
// thread. A discarded or installed snapshot can be released on any thread.
#[repr(C)]
struct FileLoader {
    prepare: extern "C" fn(
        *const c_char,
        *const FileIdentity,
        *const c_void,
        FileReadOptions,
        *mut *mut c_void,
    ) -> *const c_char,
    install: extern "C" fn(View, *const c_void, *mut DocumentInfo, bool) -> *const c_char,
    release: extern "C" fn(*mut c_void),
}

unsafe extern "C" {
    fn open_window(
        argc: i32,
        argv: *mut *mut c_char,
        track: extern "C" fn(isize, isize, isize, isize, bool, u32),
        editor_gone: extern "C" fn(isize),
        forget: extern "C" fn(isize),
        export_spellings: extern "C" fn(isize, *mut usize) -> *const u8,
        load: Load,
        restore: Restore,
        save: Save,
        search: Search,
        matches: search_results::FindMatches,
        stats: extern "C" fn(View, *mut summary::DocumentStats) -> bool,
        sort: SortLines,
        files: FileLoader,
    ) -> i32;
    fn search_read_cancelled(token: *const c_void) -> bool;
    fn open_read_nonblocking(path: *const c_char) -> i32;
    fn declared_legacy_encoding(path: *const c_char, bytes: *const u8, length: usize) -> i32;
    fn detect_legacy_encoding(bytes: *const u8, length: usize) -> i32;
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

// A cancelled directory search can leave its current read waiting on the kernel.
// Once that read returns, avoid reading or decoding the rest of the file.
fn read_up_to(
    reader: &mut impl Read,
    mut remaining: u64,
    data: &mut Vec<u8>,
    stop_search: Option<&dyn Fn() -> bool>,
) -> Result<(), &'static CStr> {
    while remaining > 0 {
        if stop_search.is_some_and(|stop| stop()) {
            return Err(c"io.read-file");
        }
        let chunk = if stop_search.is_some() {
            remaining.min(1024 * 1024)
        } else {
            remaining
        };
        let read = reader.take(chunk).read_to_end(data).map_err(read_error)? as u64;
        if read < chunk {
            break;
        }
        remaining -= read;
    }
    Ok(())
}

fn read_snapshot(
    file: &fs::File,
    size: u64,
    stop_search: Option<&dyn Fn() -> bool>,
) -> Result<Vec<u8>, &'static CStr> {
    let mut reader = file;
    let mut data = Vec::new();
    if size == 0 {
        // procfs can report zero even when it has text. A regular log that grew
        // since fstat instead gets its new bytes with the next snapshot.
        read_up_to(&mut reader, 8192, &mut data, stop_search)?;
        if !data.is_empty() {
            if file.metadata().map_err(read_error)?.len() != 0 {
                return Ok(Vec::new());
            }
            read_up_to(&mut reader, u64::MAX, &mut data, stop_search)?;
        }
    } else {
        let capacity = usize::try_from(size).map_err(|_| c"io.read-file")?;
        data.try_reserve_exact(capacity)
            .map_err(|_| c"io.read-file")?;
        read_up_to(&mut reader, size, &mut data, stop_search)?;
    }
    Ok(data)
}

fn open_file(
    path: &CStr,
    expected: Option<(u64, u64)>,
) -> Result<Option<(fs::File, u64)>, &'static CStr> {
    let name = Path::new(OsStr::from_bytes(path.to_bytes()));
    let changed = |m: &fs::Metadata| expected.is_some_and(|id| id != (m.dev(), m.ino()));
    let named = fs::metadata(name).map_err(read_error)?;
    if changed(&named) {
        return Ok(None);
    }
    if !named.is_file() {
        return Err(c"io.regular-file");
    }
    // Check the opened inode too. If the writer replaced the name with a FIFO
    // after the first check, a blocking open would wait for another writer.
    let fd = unsafe { open_read_nonblocking(path.as_ptr()) };
    if fd < 0 {
        return Err(read_error(io::Error::last_os_error()));
    }
    let file = unsafe { fs::File::from_raw_fd(fd) };
    let metadata = file.metadata().map_err(read_error)?;
    if changed(&metadata) {
        return Ok(None);
    }
    if !metadata.is_file() {
        return Err(c"io.regular-file");
    }
    Ok(Some((file, metadata.len())))
}

// Remembered original byte spellings of ambiguous multibyte characters, keyed
// by the Scintilla document pointer so that the two views of a shared buffer
// and every save path of the same document agree. `tags` marks the UTF-8 byte
// position of each ambiguous character with its index into `variants`; it is
// maintained across edits by preview_track_edit. `reference` keeps the original
// legacy bytes as a content-alignment fallback when positional tracking is
// unavailable or was invalidated outside the tracked editor.
struct SpellingEntry {
    /// Original encoding of the document the spellings belong to. Saving in a
    /// different encoding is a conversion and needs no spellings.
    page: u32,
    tags: Option<Vec<u16>>,
    reference: Vec<u8>,
    /// Mirror of the Scintilla undo/redo history restricted to spelling
    /// metadata: every user edit pushes its inverse action, undo pops into the
    /// redo stack and redo pops back, so a replayed insertion restores exactly
    /// the tags of the operation it reverts - never a look-alike older one.
    /// The stacks grow with the genuine Scintilla undo depth - there is no
    /// artificial cap that would desynchronize the two histories while undo is
    /// still available to the user.
    undo: Vec<HistAction>,
    redo: Vec<HistAction>,
    /// The view whose modification copies are authoritative for this document.
    /// A shared document reports every edit once per view, so exactly one
    /// elected source is processed; zero means no election yet. Cleared through
    /// preview_editor_destroyed, so the raw handle is never dereferenced after
    /// the widget is gone.
    source: isize,
}

/// Tags of one deleted span. Most editing never touches ambiguous characters,
/// so all-zero spans are stored as their length alone and expand on use.
enum Segment {
    Zeros(usize),
    Tags(Vec<u16>),
}

impl Segment {
    fn capture(tags: Vec<u16>) -> Segment {
        if tags.iter().all(|&tag| tag == 0) {
            Segment::Zeros(tags.len())
        } else {
            Segment::Tags(tags)
        }
    }

    fn expand(&self) -> Vec<u16> {
        match self {
            Segment::Zeros(len) => vec![0u16; *len],
            Segment::Tags(tags) => tags.clone(),
        }
    }
}

/// Inverse edit metadata of one history step. A deletion carries the tags it
/// removed; an insertion starts empty and captures the tags it had when it was
/// undone, so redoing it reproduces the same spellings again.
enum HistAction {
    Delete { pos: usize, len: usize, segment: Segment },
    Insert { pos: usize, len: usize, segment: Option<Segment> },
}


impl HistAction {
    fn at(&self) -> (usize, usize) {
        match self {
            HistAction::Delete { pos, len, .. } | HistAction::Insert { pos, len, .. } => (*pos, *len),
        }
    }
}

// Scintilla coalesces runs of typed characters and repeated deletions into one
// history step, so a single undo/redo event can cover several mirrored elementary
// actions. Pop as many top actions of the wanted kind as tile the event span
// exactly, in text order. Returns None when the top of the stack cannot explain
// the event, which the caller treats as a desynchronization.
fn pop_covering(stack: &mut Vec<HistAction>, pos: usize, len: usize, want_delete: bool) -> Option<Vec<HistAction>> {
    let kind = |a: &HistAction| matches!(a, HistAction::Delete { .. }) == want_delete;
    if len == 0 {
        return None;
    }
    let end = pos + len;
    let mut picked: Vec<HistAction> = Vec::new();
    let mut covered = vec![false; len];
    let mut depth = 0;
    loop {
        let Some(top) = stack.iter().rev().nth(depth) else { break };
        if !kind(top) {
            break;
        }
        let (at, n) = top.at();
        if n == 0 || at < pos || at + n > end {
            break;
        }
        let start = at - pos;
        if covered[start..start + n].iter().any(|&c| c) {
            break;
        }
        for c in covered[start..start + n].iter_mut() {
            *c = true;
        }
        depth += 1;
        if covered.iter().all(|&c| c) {
            break;
        }
    }
    if !covered.iter().all(|&c| c) {
        return None;
    }
    // The topmost `depth` actions are exactly the covering ones (contiguous
    // kinds), but some of them may sit beneath an unused action of the same
    // kind; depth counting above only entered same-kind tops, so this is exact.
    for _ in 0..depth {
        if let Some(action) = stack.pop() {
            picked.push(action);
        }
    }
    // Order by text position so segments concatenate in document order.
    picked.sort_by_key(|a| a.at().0);
    Some(picked)
}


static SPELLINGS: OnceLock<Mutex<HashMap<isize, SpellingEntry>>> = OnceLock::new();

fn spellings() -> &'static Mutex<HashMap<isize, SpellingEntry>> {
    SPELLINGS.get_or_init(|| Mutex::new(HashMap::new()))
}

// Called from the GUI thread for every text insertion and deletion in a tracked
// or untracked editor. `flags` are the Scintilla modification flags, so undo and
// redo operations are told apart from ordinary typing; `view` identifies the
// notifying widget, because a document shared between the two views reports the
// same edit once per view while two genuine identical edits in a row come from
// the same view.
#[unsafe(no_mangle)]
extern "C" fn preview_track_edit(
    document: isize,
    view: isize,
    position: isize,
    length: isize,
    inserted: bool,
    flags: u32,
) {
    const SC_PERFORMED_UNDO: u32 = 0x20;
    const SC_PERFORMED_REDO: u32 = 0x40;
    if document == 0 || position < 0 || length < 0 {
        return;
    }
    // Documents without remembered spellings need no bookkeeping at all.
    let Ok(mut map) = spellings().lock() else {
        return;
    };
    let Some(entry) = map.get_mut(&document) else {
        return;
    };
    // A document shared between the two views reports every edit once per
    // view, always through all of them. Exactly-once processing therefore
    // needs no content heuristics: one elected source view per document, kept
    // inside the entry itself so it dies with the spellings. The election is
    // validated live - a source whose widget was destroyed is zeroed through
    // preview_editor_destroyed before any use, and a live source that no
    // longer shows this document (tab moved or closed elsewhere) is replaced
    // by the current notifier - so it survives tab drags and closes in either
    // area without ever dereferencing a dead widget.
    if entry.source != view {
        let still = entry.source != 0
            && unsafe { send_message(entry.source as View, SCI_GETDOCPOINTER, 0, 0) } == document;
        if still {
            return;
        }
        entry.source = view;
    }
    let Some(tags) = entry.tags.as_mut() else {
        return;
    };
    let (pos, len) = (position as usize, length as usize);
    // A mismatch between the mirrored history and the event stream means the
    // tags can no longer prove their correspondence to the text. Drop them:
    // saving falls back to provable content alignment or a protective refusal
    // instead of risking silently wrong bytes.
    let mut desync = false;
    let undoing = flags & SC_PERFORMED_UNDO != 0;
    let redoing = flags & SC_PERFORMED_REDO != 0;
    if inserted && pos <= tags.len() {
        let segment = if undoing {
            // Undo of a deletion: the mirrored inverse actions restore their tags.
            match pop_covering(&mut entry.undo, pos, len, true) {
                Some(actions) => {
                    let mut segment = Vec::with_capacity(len);
                    for action in actions {
                        if let HistAction::Delete { segment: piece, .. } = &action {
                            segment.extend_from_slice(&piece.expand());
                        }
                        entry.redo.push(action);
                    }
                    segment
                }
                None => {
                    desync = true;
                    vec![0u16; len]
                }
            }
        } else if redoing {
            // Redo of an insertion: restore the tags it carried when undone.
            match pop_covering(&mut entry.redo, pos, len, false) {
                Some(actions) => {
                    let mut segment = Vec::with_capacity(len);
                    for action in actions {
                        if let HistAction::Insert { pos: at, len: n, segment: piece } = action {
                            segment.extend_from_slice(&piece.map_or_else(|| vec![0u16; n], |piece| piece.expand()));
                            entry.undo.push(HistAction::Insert { pos: at, len: n, segment: None });
                        }
                    }
                    segment
                }
                None => {
                    desync = true;
                    vec![0u16; len]
                }
            }
        } else {
            // Plain typing at any position is new canonical text.
            entry.redo.clear();
            entry.undo.push(HistAction::Insert { pos, len, segment: None });
            vec![0u16; len]
        };
        let segment = if segment.len() == len { segment } else { vec![0u16; len] };
        tags.splice(pos..pos, segment);
    } else if !inserted && pos + len <= tags.len() {
        let segment: Vec<u16> = tags.drain(pos..pos + len).collect();
        if undoing {
            // Undo of an insertion: capture the tags it had for a later redo.
            match pop_covering(&mut entry.undo, pos, len, false) {
                Some(actions) if actions.iter().all(|a| matches!(a, HistAction::Insert { segment: None, .. })) => {
                    entry.redo.push(HistAction::Insert { pos, len, segment: Some(Segment::capture(segment)) });
                }
                Some(mut actions) => {
                    actions.reverse();
                    entry.undo.append(&mut actions);
                    desync = true;
                }
                None => desync = true,
            }
        } else if redoing {
            // Redo of a deletion: the drained text is the same the action removed.
            match pop_covering(&mut entry.redo, pos, len, true) {
                Some(actions) => {
                    for action in actions {
                        entry.undo.push(action);
                    }
                }
                None => desync = true,
            }
        } else {
            entry.redo.clear();
            entry.undo.push(HistAction::Delete { pos, len, segment: Segment::capture(segment) });
        }
    }
    if desync {
        entry.tags = None;
    }
}

fn remember_spellings(view: View, entry: Option<SpellingEntry>) {
    let document = unsafe { send_message(view, SCI_GETDOCPOINTER, 0, 0) };
    if document == 0 {
        return;
    }
    if let Ok(mut map) = spellings().lock() {
        match entry {
            Some(entry) => {
                map.insert(document, entry);
            }
            // A reinstalled or reusing document must not inherit stale spellings.
            None => {
                map.remove(&document);
            }
        }
    }
}

// Forget every remembered spelling of a document whose last view closed.
// Without this the registry would accumulate dead entries for the process
// lifetime, and a recycled document pointer could inherit foreign spellings.
// Called from the GUI thread when an editor widget is destroyed, so no entry
// keeps electing a dead view: the source is only ever dereferenced while the
// widget is verifiably alive.
#[unsafe(no_mangle)]
extern "C" fn preview_editor_destroyed(view: isize) {
    if view != 0
        && let Ok(mut map) = spellings().lock()
    {
        for entry in map.values_mut() {
            if entry.source == view {
                entry.source = 0;
            }
        }
    }
}

#[unsafe(no_mangle)]
extern "C" fn preview_forget_document(document: isize) {
    if document != 0
        && let Ok(mut map) = spellings().lock()
    {
        map.remove(&document);
    }
}

thread_local! {
    static EXPORT_BUFFER: std::cell::RefCell<Vec<u8>> = const { std::cell::RefCell::new(Vec::new()) };
}

// Serialize the nonzero spelling tags of a document as NPS1 + u32le count +
// (u32le position + u16le tag) entries into a thread-local buffer, returning
// its pointer and length. The pointer is valid until the next export on this
// thread; the GUI copies the bytes synchronously. Null when nothing is tracked.
#[unsafe(no_mangle)]
extern "C" fn preview_export_spellings(document: isize, length: *mut usize) -> *const u8 {
    if !length.is_null() {
        unsafe { *length = 0 };
    }
    if document == 0 {
        return ptr::null();
    }
    let serialized = spellings().lock().ok().and_then(|map| {
        let entry = map.get(&document)?;
        let tags = entry.tags.as_ref()?;
        let nonzero: Vec<(u32, u16)> = tags
            .iter()
            .enumerate()
            .filter(|&(_, &tag)| tag != 0)
            .map(|(pos, &tag)| (pos as u32, tag))
            .collect();
        // An explicitly empty set is a meaningful answer - every ambiguous
        // character was edited away and canonical encoding is exact - and must
        // not collapse into the "no data" of an untracked document.
        let mut out = Vec::with_capacity(8 + nonzero.len() * 6);
        out.extend_from_slice(b"NPS1");
        out.extend_from_slice(&(nonzero.len() as u32).to_le_bytes());
        for (pos, tag) in nonzero {
            out.extend_from_slice(&pos.to_le_bytes());
            out.extend_from_slice(&tag.to_le_bytes());
        }
        Some(out)
    });
    let Some(bytes) = serialized else {
        return ptr::null();
    };
    EXPORT_BUFFER.with(|buffer| {
        let mut buffer = buffer.borrow_mut();
        *buffer = bytes;
        if !length.is_null() {
            unsafe { *length = buffer.len() };
        }
        buffer.as_ptr()
    })
}

// Parse an exported spelling blob into a dense per-byte tag vector sized for
// the restored text. Invalid or inconsistent blobs yield no tags at all.
fn parse_spellings(blob: &[u8], text_len: usize) -> Option<Vec<u16>> {
    if blob.len() < 8 || &blob[..4] != b"NPS1" {
        return None;
    }
    let count = u32::from_le_bytes(blob[4..8].try_into().ok()?) as usize;
    if blob.len() != 8 + count * 6 {
        return None;
    }
    let mut tags = vec![0u16; text_len];
    for i in 0..count {
        let at = 8 + i * 6;
        let pos = u32::from_le_bytes(blob[at..at + 4].try_into().ok()?) as usize;
        let tag = u16::from_le_bytes(blob[at + 4..at + 6].try_into().ok()?);
        if pos >= text_len || tag == 0 {
            return None;
        }
        tags[pos] = tag;
    }
    Some(tags)
}

struct PreparedDocument {
    data: Vec<u8>,
    start: usize,
    encoding: Encoding,
    eol: (u32, &'static CStr),
    digest: [u8; 32],
    non_roundtrip_encoding: u32,
    detected_ansi: bool,
    stat: Option<(u64, u64, u64, i64, i64, i64, i64)>,
    spellings: Option<SpellingEntry>,
}

impl PreparedDocument {
    fn decode(data: Vec<u8>, digest: [u8; 32]) -> Result<Self, &'static CStr> {
        let options = FileReadOptions {
            requested: encoding::STRICT_UNICODE,
            ..FileReadOptions::default()
        };
        Self::decode_requested(data, digest, options, |_| -1, |_| -1)
    }

    fn decode_requested(
        data: Vec<u8>,
        digest: [u8; 32],
        options: FileReadOptions,
        declaration: impl FnOnce(&[u8]) -> i32,
        detect: impl FnOnce(&[u8]) -> i32,
    ) -> Result<Self, &'static CStr> {
        let encoding::Decoded {
            encoding,
            text,
            ambiguous,
            detected_ansi,
        } = Encoding::decode(&data, options, declaration, detect)?;
        let eol = line_endings(text.as_bytes(), options.default_eol);
        // Legacy multibyte bodies decode into an owned UTF-8 string; capture the
        // original byte spellings before the file bytes are dropped.
        let spellings = if ambiguous {
            legacy::spelling_map(encoding.0, &data, &text).map(|tags| SpellingEntry {
                page: encoding.0,
                tags: Some(tags),
                reference: data.clone(),
                undo: Vec::new(),
            redo: Vec::new(),
            source: 0,
            })
        } else {
            None
        };
        // Keep the original UTF-8 allocation, including any BOM before start.
        let (data, start) = match text {
            Cow::Borrowed(text) => {
                let start = data.len() - text.len();
                (data, start)
            }
            Cow::Owned(text) => (text.into_bytes(), 0),
        };
        Ok(Self {
            data,
            start,
            encoding,
            eol,
            digest,
            non_roundtrip_encoding: if ambiguous { encoding.0 } else { 0 },
            spellings,
            detected_ansi,
            stat: None,
        })
    }

    fn from_file(
        (file, size): (fs::File, u64),
        path: &CStr,
        options: FileReadOptions,
        stop_search: Option<&dyn Fn() -> bool>,
    ) -> Result<Self, &'static CStr> {
        // Bind the metadata before reading: the snapshot is bounded to this length,
        // so the stamp and the digest describe the same bytes even when a concurrent
        // writer appends to the inode while it is being read. A stat taken after the
        // read would already describe the appended content and break the binding.
        let before = file.metadata().ok();
        let size = before.as_ref().map(|m| m.len()).unwrap_or(size);
        let data = read_snapshot(&file, size, stop_search)?;
        // The descriptor still names the inode that was read even when an atomic
        // replacement already published a different file at the same path.
        let stat = before.map(|m| {
            (
                m.dev(),
                m.ino(),
                m.len(),
                m.mtime(),
                m.mtime_nsec(),
                m.ctime(),
                m.ctime_nsec(),
            )
        });
        if stop_search.is_some_and(|stop| stop()) {
            return Err(c"io.read-file");
        }
        // Editable documents, monitored snapshots and batch replacements need an
        // on-disk revision. The hash runs on this worker thread over the exact
        // bytes that were read, so the interface never blocks on it.
        let digest = if stop_search.is_some() && !options.need_digest {
            [0; 32]
        } else {
            file_digest(&[], &data)
        };
        let mut decoded = Self::decode_requested(
            data,
            digest,
            options,
            |raw| unsafe { declared_legacy_encoding(path.as_ptr(), raw.as_ptr(), raw.len()) },
            |raw| unsafe { detect_legacy_encoding(raw.as_ptr(), raw.len()) },
        )?;
        decoded.stat = stat;
        Ok(decoded)
    }

    fn info(&self) -> DocumentInfo {
        let (device, inode, size, mtime_sec, mtime_nsec, ctime_sec, ctime_nsec) =
            self.stat.unwrap_or_default();
        DocumentInfo {
            endings: self.eol.1.as_ptr(),
            encoding: self.encoding,
            digest: self.digest,
            non_roundtrip_encoding: self.non_roundtrip_encoding,
            detected_ansi: self.detected_ansi,
            device,
            inode,
            size,
            mtime_sec,
            mtime_nsec,
            ctime_sec,
            ctime_nsec,
        }
    }

    fn install(&self, view: View, info: *mut DocumentInfo) -> *const c_char {
        install_text(
            view,
            &self.data[self.start..],
            self.eol.0,
            self.info(),
            info,
            self.spellings.as_ref().map(|entry| SpellingEntry {
                page: entry.page,
                tags: entry.tags.clone(),
                reference: entry.reference.clone(),
                undo: Vec::new(),
            redo: Vec::new(),
            source: 0,
            }),
        )
    }
}

extern "C" fn prepare_file(
    path: *const c_char,
    identity: *const FileIdentity,
    search_token: *const c_void,
    options: FileReadOptions,
    out: *mut *mut c_void,
) -> *const c_char {
    if out.is_null() {
        return c"io.read-file".as_ptr();
    }
    unsafe { *out = ptr::null_mut() };
    if path.is_null() {
        return c"io.read-file".as_ptr();
    }
    let path = unsafe { CStr::from_ptr(path) };
    let expected = unsafe { identity.as_ref() }.map(|id| (id.device, id.inode));
    let cancelled = || unsafe { search_read_cancelled(search_token) };
    let stop = (!search_token.is_null()).then_some(&cancelled as &dyn Fn() -> bool);
    let prepared = open_file(path, expected).and_then(|file| {
        file.map(|f| PreparedDocument::from_file(f, path, options, stop))
            .transpose()
    });
    match prepared {
        Ok(Some(document)) => {
            unsafe { *out = Box::into_raw(Box::new(document)).cast() };
            ptr::null()
        }
        Ok(None) => ptr::null(),
        Err(reason) => reason.as_ptr(),
    }
}

extern "C" fn install_prepared(
    view: View,
    prepared: *const c_void,
    info: *mut DocumentInfo,
    append_log: bool,
) -> *const c_char {
    let Some(document) = (unsafe { prepared.cast::<PreparedDocument>().as_ref() }) else {
        return c"io.create-document".as_ptr();
    };
    if append_log
        && !view.is_null()
        && !info.is_null()
        && append_monitored_text(view, &document.data[document.start..])
    {
        finish_install(view, document.eol.0, document.info(), info);
        ptr::null()
    } else {
        document.install(view, info)
    }
}

fn append_monitored_text(view: View, text: &[u8]) -> bool {
    let send = |id, value, data| unsafe { send_message(view, id, value, data) };
    let Ok(old_len) = usize::try_from(send(SCI_GETLENGTH, 0, 0)) else {
        return false;
    };
    if old_len >= text.len()
        || (old_len <= i32::MAX as usize && text.len() > i32::MAX as usize)
        || send(SCI_GETREADONLY, 0, 0) == 0
        || send(SCI_GETMODIFY, 0, 0) != 0
    {
        return false;
    }
    if old_len != 0 {
        let ptr = send(SCI_GETCHARACTERPOINTER, 0, 0) as *const u8;
        if ptr.is_null() || unsafe { slice::from_raw_parts(ptr, old_len) } != &text[..old_len] {
            return false;
        }
    }
    // No slice into Scintilla survives mutation. APPENDTEXT does not report the inserted length.
    let tail = &text[old_len..];
    let undo = send(SCI_GETUNDOCOLLECTION, 0, 0);
    send(SCI_SETSTATUS, 0, 0);
    send(SCI_SETUNDOCOLLECTION, 0, 0);
    send(SCI_SETREADONLY, 0, 0);
    send(SCI_APPENDTEXT, tail.len(), tail.as_ptr() as isize);
    let length = send(SCI_GETLENGTH, 0, 0);
    let inserted = length == text.len() as isize && send(SCI_GETSTATUS, 0, 0) == 0 && {
        let ptr = send(SCI_GETRANGEPOINTER, old_len, tail.len() as isize) as *const u8;
        !ptr.is_null() && unsafe { slice::from_raw_parts(ptr, tail.len()) } == tail
    };
    if !inserted && length > old_len as isize {
        send(SCI_DELETERANGE, old_len, length - old_len as isize);
    }
    send(SCI_SETREADONLY, 1, 0);
    if inserted {
        send(SCI_EMPTYUNDOBUFFER, 0, 0);
    } else {
        send(SCI_SETUNDOCOLLECTION, undo as usize, 0);
    }
    inserted
}

extern "C" fn release_prepared(prepared: *mut c_void) {
    if !prepared.is_null() {
        drop(unsafe { Box::from_raw(prepared.cast::<PreparedDocument>()) });
    }
}

// A null path opens the embedded sample. An empty path starts a blank tab.
extern "C" fn load_document(
    view: View,
    path: *const c_char,
    options: FileReadOptions,
    info: *mut DocumentInfo,
) -> *const c_char {
    let prepared = if path.is_null() {
        let sample = include_str!("пример.rs")
            .replace("\r\n", "\n")
            .replace('\n', "\r\n");
        PreparedDocument::decode(sample.into_bytes(), [0; 32])
    } else {
        let path = unsafe { CStr::from_ptr(path) };
        if path.is_empty() {
            PreparedDocument::decode_requested(Vec::new(), [0; 32], options, |_| -1, |_| -1)
        } else {
            open_file(path, None).and_then(|file| {
                PreparedDocument::from_file(file.ok_or(c"io.read-file")?, path, options, None)
            })
        }
    };
    match prepared {
        Ok(document) => document.install(view, info),
        Err(reason) => reason.as_ptr(),
    }
}

extern "C" fn restore_document(
    view: View,
    bytes: *const u8,
    length: usize,
    encoding: Encoding,
    mode: u32,
    path: *const c_char,
    spellings_blob: *const u8,
    spellings_len: usize,
    info: *mut DocumentInfo,
) -> *const c_char {
    if !encoding.supported() {
        return c"io.unknown-encoding".as_ptr();
    }
    let text = if length == 0 {
        &[]
    } else {
        unsafe { slice::from_raw_parts(bytes, length) }
    };
    if std::str::from_utf8(text).is_err() {
        return c"io.backup-utf8".as_ptr();
    }
    let (eol, endings) = line_endings(text, mode);
    let restored = DocumentInfo {
        endings: endings.as_ptr(),
        encoding,
        digest: [0; 32],
        non_roundtrip_encoding: 0,
        detected_ansi: false,
        device: 0,
        inode: 0,
        size: 0,
        mtime_sec: 0,
        mtime_nsec: 0,
        ctime_sec: 0,
        ctime_nsec: 0,
    };
    // Exact spellings travel inside the backup since this version. Without
    // them, a recovered legacy document can still recover positional spellings
    // from the disk body when the backup matches it exactly; otherwise only the
    // reference survives and saving in the original encoding stays refused.
    let blob_tags = if !spellings_blob.is_null() && spellings_len != 0 {
        let blob = unsafe { slice::from_raw_parts(spellings_blob, spellings_len) };
        parse_spellings(blob, text.len())
    } else {
        None
    };
    let reference = if !path.is_null() && encoding.0 > 4 {
        let name = unsafe { CStr::from_ptr(path) };
        fs::read(OsStr::from_bytes(name.to_bytes())).ok()
    } else {
        None
    };
    let spellings = if blob_tags.is_some() || reference.is_some() {
        let positional = blob_tags.or_else(|| {
            reference.as_ref().and_then(|body| {
                let (disk, ambiguous) = legacy::decode(encoding.0, body).ok()?;
                (ambiguous && disk.as_bytes() == text)
                    .then(|| legacy::spelling_map(encoding.0, body, &disk))
                    .flatten()
            })
        });
        Some(SpellingEntry {
            page: encoding.0,
            tags: positional,
            reference: reference.unwrap_or_default(),
            undo: Vec::new(),
            redo: Vec::new(),
            source: 0,
        })
    } else {
        None
    };
    install_text(view, text, eol, restored, info, spellings)
}

fn install_text(
    view: View,
    text: &[u8],
    eol: u32,
    metadata: DocumentInfo,
    info: *mut DocumentInfo,
    spellings: Option<SpellingEntry>,
) -> *const c_char {
    if view.is_null()
        || info.is_null()
        || !unsafe { install_document(view, text.as_ptr(), text.len()) }
    {
        return c"io.create-document".as_ptr();
    }

    remember_spellings(view, spellings);
    finish_install(view, eol, metadata, info);
    unsafe { send_message(view, SCI_GOTOPOS, 0, 0) };
    ptr::null()
}

fn finish_install(view: View, eol: u32, metadata: DocumentInfo, info: *mut DocumentInfo) {
    let send = |id, value, data| unsafe { send_message(view, id, value, data) };
    send(SCI_SETCODEPAGE, SC_CP_UTF8 as usize, 0);
    send(SCI_SETEOLMODE, eol as usize, 0);
    send(SCI_SETUNDOCOLLECTION, 1, 0);
    send(SCI_SETSAVEPOINT, 0, 0);
    unsafe { *info = metadata };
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
    // Characters the encoding cannot represent at all are still rejected with
    // the disk untouched. Unchanged characters of an ambiguous source keep their
    // original byte spellings through position-tracked tags or provable content
    // alignment. When neither can prove the correspondence, the write in the
    // original encoding is refused rather than silently canonicalized; an
    // explicit conversion to another encoding remains the safe escape.
    let document = send(SCI_GETDOCPOINTER, 0, 0);
    let snapshot = (document != 0)
        .then(|| {
            spellings().lock().ok().map(|map| {
                map.get(&document).map(|entry| {
                    (entry.page, entry.tags.clone(), entry.reference.clone())
                })
            })
        })
        .flatten()
        .flatten();
    let mut spelled = None;
    let mut unprovable = false;
    if let Some((page, tags, reference)) = snapshot {
        if page == info.encoding.0 {
            // The tags are authoritative even when the text coincides with
            // the initial content: a manual retype of the same Unicode text is
            // new canonical input, not the original bytes. Only undo-restored
            // spellings bring the original bytes back, so undo-then-save still
            // reproduces the initial file exactly.
            if let Some(tags) = tags
            {
                match legacy::encode_tagged(info.encoding.0, text, &tags) {
                    Ok(Some(bytes)) => spelled = Some(Ok(bytes)),
                    Ok(None) => (),
                    Err(error) => spelled = Some(Err(error)),
                }
            }
            if spelled.is_none()
                && let Ok(Some(bytes)) = legacy::encode_aligned(info.encoding.0, source, &reference)
            {
                spelled = Some(Ok(bytes));
            }
            if spelled.is_none() {
                unprovable = true;
            }
        }
    } else if info.non_roundtrip_encoding != 0 && info.non_roundtrip_encoding == info.encoding.0 {
        // Restored from a session of an older version without spelling data:
        // the original bytes cannot be proven, so protect the source.
        unprovable = true;
    }
    if unprovable {
        return c"io.non-roundtrip-source".as_ptr();
    }
    let bytes = match spelled {
        Some(Ok(bytes)) => Cow::Owned(bytes),
        Some(Err(error)) => return error.as_ptr(),
        None => match info.encoding.encode(source) {
            Ok(bytes) => bytes,
            Err(error) => return error.as_ptr(),
        },
    };
    let bytes: &[u8] = &bytes;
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
        info.non_roundtrip_encoding = 0;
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

include!(concat!(env!("PREVIEW_BUILD_DIR"), "/version.rs"));

// The same text the Command Line Arguments dialog shows, from help-text.txt.
const HELP_TEXT: &str = include_str!("help-text.txt");

fn main() {
    // --version prints and exits only before the `--` separator; everything
    // after `--` is a literal file name, even one called exactly `--version`.
    // --help is answered here, before the Qt application and its platform
    // plugin even exist: asking for help must also work on a headless terminal.
    let mut literal = false;
    for arg in std::env::args_os().skip(1) {
        if !literal && arg == "--" {
            literal = true;
        } else if !literal && arg == "--version" {
            println!("Notepad++ Linux preview {VERSION_TEXT}");
            return;
        } else if !literal && arg == "--help" {
            print!("{HELP_TEXT}");
            return;
        }
    }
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
            preview_track_edit,
            preview_editor_destroyed,
            preview_forget_document,
            preview_export_spellings,
            load_document,
            restore_document,
            save_document,
            search::execute,
            search_results::enumerate,
            summary::collect,
            sort_line_order,
            FileLoader {
                prepare: prepare_file,
                install: install_prepared,
                release: release_prepared,
            },
        )
    });
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn preparing_utf8_reuses_the_file_bytes_with_or_without_a_bom() {
        for encoding in [Encoding::UTF8, Encoding::UTF8_BOM] {
            let data = [encoding.prefix(), "текст\0\r\n".as_bytes()].concat();
            let allocation = data.as_ptr();
            let document = PreparedDocument::decode(data, [42; 32]).unwrap();
            assert_eq!(document.data.as_ptr(), allocation);
            assert_eq!(&document.data[document.start..], "текст\0\r\n".as_bytes());
            assert_eq!(document.encoding, encoding);
            assert_eq!(document.eol, (SC_EOL_CRLF, c"CRLF"));
            assert_eq!(document.digest, [42; 32]);
        }
    }

    #[test]
    fn preparing_utf16_checks_complete_characters_before_installation() {
        for encoding in [Encoding::UTF16_BE, Encoding::UTF16_LE] {
            let text = "🌍\r\nЯ\n";
            let bytes = [encoding.prefix(), &encoding.encode(text).unwrap()].concat();
            assert!(PreparedDocument::decode(bytes[..bytes.len() - 1].to_vec(), [0; 32]).is_err());
            let document = PreparedDocument::decode(bytes, [0; 32]).unwrap();
            assert_eq!(&document.data[document.start..], text.as_bytes());
            assert_eq!(document.encoding, encoding);
            assert_eq!(document.eol, (SC_EOL_CRLF, c"mixed"));
        }
    }

    #[test]
    fn cancelled_search_stops_after_the_current_read_chunk() {
        let data = vec![b'x'; 2 * 1024 * 1024];
        let mut source = &data[..];
        let polls = std::cell::Cell::new(0);
        let stop = || {
            polls.set(polls.get() + 1);
            polls.get() > 1
        };
        let mut read = Vec::new();
        assert!(read_up_to(&mut source, data.len() as u64, &mut read, Some(&stop)).is_err());
        assert_eq!(read.len(), 1024 * 1024);
        assert_eq!(source.len(), data.len() - read.len());
    }

    #[test]
    fn reading_stops_at_the_observed_size_even_if_more_bytes_are_available() {
        let path = std::env::current_exe().unwrap();
        let mut prefix = [0; 11];
        fs::File::open(&path)
            .unwrap()
            .read_exact(&mut prefix)
            .unwrap();
        let read = |length| read_snapshot(&fs::File::open(&path).unwrap(), length, None).unwrap();
        assert_eq!(read(prefix.len() as u64), prefix);
        assert!(read(0).is_empty());
    }

    #[test]
    fn reads_regular_procfs_content_despite_its_zero_reported_size() {
        let path = "/proc/self/cmdline";
        let file = fs::File::open(path).unwrap();
        let size = file.metadata().unwrap().len();
        assert_eq!(size, 0);
        let bytes = read_snapshot(&file, size, None).unwrap();
        assert!(!bytes.is_empty());
        assert_eq!(bytes, fs::read(path).unwrap());
    }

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

    #[test]
    fn uses_new_document_eol_only_when_the_loaded_text_contains_no_line_break() {
        for (default_eol, input_label) in [
            (SC_EOL_CRLF, c"CRLF-input"),
            (SC_EOL_CR, c"CR-input"),
            (SC_EOL_LF, c"LF-input"),
        ] {
            let read = FileReadOptions {
                default_eol,
                ..FileReadOptions::default()
            };
            let prepare = |bytes: &[u8], requested| {
                PreparedDocument::decode_requested(
                    bytes.to_vec(),
                    [1; 32],
                    FileReadOptions { requested, ..read },
                    |_| -1,
                    |_| -1,
                )
                .unwrap()
            };
            for encoding in [
                Encoding::UTF8,
                Encoding::UTF8_BOM,
                Encoding::UTF16_LE,
                Encoding::UTF16_BE,
                Encoding(1251),
            ] {
                let empty = prepare(b"", encoding.0 as i32);
                assert_eq!(empty.encoding, encoding);
                assert_eq!(empty.eol, (default_eol, input_label));
                assert!(!empty.detected_ansi);
            }
            for (source, expected) in [
                ("одна строка", (default_eol, input_label)),
                ("a\rb", (SC_EOL_CR, c"CR")),
                ("a\r\nb\nc", (SC_EOL_CRLF, c"mixed")),
                ("\nabc", (SC_EOL_LF, c"LF")),
            ] {
                for encoding in [Encoding::UTF8_BOM, Encoding::UTF16_LE, Encoding::UTF16_BE] {
                    let bytes = [encoding.prefix(), &encoding.encode(source).unwrap()].concat();
                    let document = prepare(&bytes, encoding::AUTO);
                    assert_eq!(document.encoding, encoding);
                    assert_eq!(document.eol, expected);
                    assert_eq!(&document.data[document.start..], source.as_bytes());
                }
            }
        }
    }
}
