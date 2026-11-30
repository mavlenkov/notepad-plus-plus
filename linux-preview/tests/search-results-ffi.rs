use std::ffi::{c_char, c_void};

type View = *mut c_void;

#[allow(dead_code)]
mod messages {
    include!(concat!(env!("PREVIEW_BUILD_DIR"), "/messages.rs"));
}
unsafe extern "C" {
    fn send_message(view: View, id: u32, value: usize, data: isize) -> isize;
}

#[path = "../search.rs"]
mod search;
#[path = "../search_results.rs"]
mod search_results;

#[unsafe(no_mangle)]
extern "C" fn test_enumerator() -> search_results::FindMatches {
    search_results::enumerate
}

#[unsafe(no_mangle)]
extern "C" fn test_action(view: View, action: u32, mode: u32, pattern: *const c_char, count: *mut isize) -> *const c_char {
    search::execute(view, action, mode, 4, pattern, c"replaced".as_ptr(), count)
}
