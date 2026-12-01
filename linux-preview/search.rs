use super::{View, messages::*, send_message};
use std::borrow::Cow;
use std::ffi::{CStr, c_char};
use std::ops::Range;

// These values cross the Qt bridge and correspond to FindDialog's Action, Mode and Flag.
const NEXT: u32 = 0;
const PREVIOUS: u32 = 1;
const REPLACE: u32 = 2;
const REPLACE_ALL: u32 = 3;
const COUNT: u32 = 4;
const EXTENDED: u32 = 1;
const REGEX: u32 = 2;
const WHOLE_WORD: u32 = 1;
const MATCH_CASE: u32 = 2;
const WRAP: u32 = 4;
const DOT_NEWLINE: u32 = 8;
const IN_SELECTION: u32 = 16;
const BACKWARDS: u32 = 32;

// Notepad++'s extended mode interprets numeric escapes as UTF-16 code units.
fn extended(text: &str) -> Vec<u8> {
    let input: Vec<_> = text.encode_utf16().collect();
    let mut output = Vec::with_capacity(input.len());
    let mut pos = 0;
    while pos < input.len() {
        let ch = input[pos];
        pos += 1;
        if ch != u16::from(b'\\') || pos == input.len() {
            output.push(ch);
            continue;
        }
        let escaped = input[pos];
        pos += 1;
        let code = match u8::try_from(escaped) {
            Ok(b'n') => Some(10),
            Ok(b'r') => Some(13),
            Ok(b't') => Some(9),
            Ok(b'0') => Some(0),
            Ok(b'\\') => Some(u16::from(b'\\')),
            Ok(ch @ (b'b' | b'o' | b'd' | b'x' | b'u')) => {
                let (base, width) = match ch {
                    b'b' => (2, 8),
                    b'o' => (8, 3),
                    b'd' => (10, 3),
                    b'x' => (16, 2),
                    _ => (16, 4),
                };
                input.get(pos..pos + width).and_then(|digits| {
                    let value = digits.iter().try_fold(0, |value, &digit| {
                        Some(value * base + char::from_u32(u32::from(digit))?.to_digit(base)?)
                    })?;
                    pos += width;
                    Some(value as u16)
                })
            }
            _ => None,
        };
        if let Some(code) = code {
            output.push(code);
        } else {
            output.extend([u16::from(b'\\'), escaped]);
        }
    }
    String::from_utf16_lossy(&output).into_bytes()
}

fn input(mode: u32, value: &CStr) -> Cow<'_, [u8]> {
    if mode == EXTENDED {
        Cow::Owned(extended(&value.to_string_lossy()))
    } else {
        Cow::Borrowed(value.to_bytes())
    }
}

struct Query<'a> {
    view: View,
    pattern: Cow<'a, [u8]>,
    replacement: Cow<'a, [u8]>,
    mode: u32,
    options: u32,
}

type SearchResult<T> = Result<T, &'static CStr>;

impl Query<'_> {
    fn send(&self, id: u32, value: isize, data: isize) -> isize {
        unsafe { send_message(self.view, id, value as usize, data) }
    }

    fn selection(&self) -> Range<isize> {
        self.send(SCI_GETSELECTIONSTART, 0, 0)..self.send(SCI_GETSELECTIONEND, 0, 0)
    }

    fn select(&self, range: &Range<isize>) {
        for position in [range.start, range.end] {
            let line = self.send(SCI_LINEFROMPOSITION, position, 0);
            self.send(SCI_ENSUREVISIBLE, line, 0);
        }
        self.send(SCI_SETSEL, range.start, range.end);
        self.send(SCI_SCROLLCARET, 0, 0);
        self.send(SCI_CHOOSECARETX, 0, 0);
    }

    fn flags(&self, empty_matches: u32) -> u32 {
        let mut flags = 0;
        if self.options & MATCH_CASE != 0 {
            flags |= SCFIND_MATCHCASE;
        }
        if self.mode == REGEX {
            flags |= SCFIND_REGEXP | SCFIND_POSIX | SCFIND_REGEXP_SKIPCRLFASONE | empty_matches;
            if self.options & DOT_NEWLINE != 0 {
                flags |= SCFIND_REGEXP_DOTMATCHESNL;
            }
        } else if self.options & WHOLE_WORD != 0 {
            flags |= SCFIND_WHOLEWORD;
        }
        flags
    }

    fn find(&self, start: isize, end: isize) -> SearchResult<Option<Range<isize>>> {
        self.send(SCI_SETTARGETRANGE, start, end);
        let position = self.send(
            SCI_SEARCHINTARGET,
            self.pattern.len() as isize,
            self.pattern.as_ptr() as isize,
        );
        match position {
            -1 => Ok(None),
            -2 => Err(c"Поиск: Недопустимое регулярное выражение"),
            ..0 => Err(c"Поиск: Ошибка поиска"),
            _ => Ok(Some(position..self.send(SCI_GETTARGETEND, 0, 0))),
        }
    }

    fn find_and_select(
        &self,
        start: isize,
        backwards: bool,
        empty_matches: u32,
    ) -> SearchResult<Option<(Range<isize>, bool)>> {
        let length = self.send(SCI_GETLENGTH, 0, 0);
        let (begin, end) = if backwards { (length, 0) } else { (0, length) };
        self.send(SCI_SETSEARCHFLAGS, self.flags(empty_matches) as isize, 0);
        let mut found = self.find(start, end)?;
        let mut wrapped = false;
        if found.is_none() && self.options & WRAP != 0 {
            found = self.find(begin, end)?;
            wrapped = true;
        }
        if let Some(range) = found {
            self.select(&range);
            Ok(Some((range, wrapped)))
        } else {
            Ok(None)
        }
    }

    fn replace_target(&self) -> SearchResult<isize> {
        let operation = if self.mode == REGEX {
            SCI_REPLACETARGETRE
        } else {
            SCI_REPLACETARGET
        };
        let bytes = self.send(
            operation,
            self.replacement.len() as isize,
            self.replacement.as_ptr() as isize,
        );
        if bytes < 0 {
            Err(c"Не удалось выполнить замену.")
        } else {
            Ok(bytes)
        }
    }

    fn single(&self, action: u32) -> SearchResult<&'static CStr> {
        let selection = self.selection();
        let replacing = action == REPLACE;
        let backwards = action == PREVIOUS || (replacing && self.options & BACKWARDS != 0);
        if backwards && self.mode == REGEX {
            return Err(c"Обратный поиск регулярных выражений отключен");
        }
        let (start, flags) = if replacing {
            let start = if backwards {
                selection.end
            } else {
                selection.start
            };
            (
                start,
                SCFIND_REGEXP_EMPTYMATCH_ALL | SCFIND_REGEXP_EMPTYMATCH_ALLOWATSTART,
            )
        } else {
            let start = if backwards {
                // The previous result may overlap the selection, as in "ana" in "banana".
                self.send(SCI_POSITIONBEFORE, selection.end, 0)
            } else {
                selection.end
            };
            (start, SCFIND_REGEXP_EMPTYMATCH_ALL)
        };
        let Some((found, wrapped)) = self.find_and_select(start, backwards, flags)? else {
            return Ok(if replacing {
                c"Замена: совпадений не найдено"
            } else {
                c"Поиск: Не удается найти текст \"$STR_REPLACE$\""
            });
        };
        if replacing && found == selection {
            let after = found.start + self.replace_target()?;
            self.select(&(after..after));
            let next_start = if backwards { found.start } else { after };
            let next = self.find_and_select(
                next_start,
                backwards,
                SCFIND_REGEXP_EMPTYMATCH_NOTAFTERMATCH,
            )?;
            return Ok(match next {
                Some((_, true)) if backwards => {
                    c"Замена: Достигнуто начало. Заменено последнее верхнее совпадение."
                }
                Some((_, true)) => {
                    c"Замена: Достигнут конец. Заменено последнее нижнее совпадение."
                }
                Some(_) => c"Замена: заменено 1 совпадение. Найдено следующее совпадение.",
                None => c"Замена: заменено 1 совпадение. Совпадений больше нет.",
            });
        }
        Ok(match (wrapped, backwards) {
            (true, true) => c"Поиск: Достигнуто начало. Найдено первое совпадение снизу.",
            (true, false) => c"Поиск: Достигнут конец. Найдено первое совпадение сверху.",
            _ => c"",
        })
    }

    fn all(
        &self,
        replacing: bool,
        count: &mut isize,
        mut visit: impl FnMut(Range<isize>) -> SearchResult<()>,
    ) -> SearchResult<()> {
        let selection = self.selection();
        let length = self.send(SCI_GETLENGTH, 0, 0);
        let in_selection = self.options & IN_SELECTION != 0;
        let mut scope = if in_selection {
            selection.clone()
        } else if self.options & WRAP != 0 {
            0..length
        } else if self.options & BACKWARDS != 0 {
            0..selection.end
        } else {
            selection.start..length
        };
        if scope.is_empty() {
            return Ok(());
        }
        // An earlier Find or Count may have ended exactly where this independent scan begins.
        let flags = self.flags(SCFIND_REGEXP_EMPTYMATCH_NOTAFTERMATCH);
        let first_flags = self
            .flags(SCFIND_REGEXP_EMPTYMATCH_NOTAFTERMATCH | SCFIND_REGEXP_EMPTYMATCH_ALLOWATSTART);
        self.send(SCI_SETSEARCHFLAGS, first_flags as isize, 0);
        while let Some(found) = self.find(scope.start, scope.end)? {
            if found.end > scope.end {
                break;
            }
            visit(found.clone())?;
            let last = found.end == scope.end;
            let matched = found.end - found.start;
            let inserted = if replacing {
                self.replace_target()?
            } else {
                matched
            };
            *count += 1;
            if last {
                break;
            }
            scope.end += inserted - matched;
            scope.start = found.start + inserted;
            if matched == 0 {
                // Advance over one original character, even when the replacement also matches.
                scope.start = self.send(SCI_POSITIONAFTER, scope.start, 0);
                if self.send(SCI_GETCHARAT, scope.start - 1, 0) == 13
                    && self.send(SCI_GETCHARAT, scope.start, 0) == 10
                {
                    scope.start += 1;
                }
            }
            self.send(SCI_SETSEARCHFLAGS, flags as isize, 0);
        }
        if replacing && in_selection && *count > 0 {
            let end = selection.end + (self.send(SCI_GETLENGTH, 0, 0) - length);
            self.send(SCI_SETSELECTION, end, selection.start);
            self.send(SCI_SCROLLRANGE, selection.start, end);
        }
        Ok(())
    }
}

pub(super) fn for_each_match(
    view: View,
    mode: u32,
    options: u32,
    pattern: &CStr,
    visit: impl FnMut(Range<isize>) -> SearchResult<()>,
) -> SearchResult<()> {
    if pattern.is_empty() {
        return Ok(());
    }
    let query = Query {
        view,
        mode,
        options,
        pattern: input(mode, pattern),
        replacement: Cow::Borrowed(&[]),
    };
    let start = query.send(SCI_GETTARGETSTART, 0, 0);
    let end = query.send(SCI_GETTARGETEND, 0, 0);
    let flags = query.send(SCI_GETSEARCHFLAGS, 0, 0);
    let result = query.all(false, &mut 0, visit);
    query.send(SCI_SETTARGETRANGE, start, end);
    query.send(SCI_SETSEARCHFLAGS, flags, 0);
    result
}

pub(super) extern "C" fn execute(
    view: View,
    action: u32,
    mode: u32,
    options: u32,
    pattern: *const c_char,
    replacement: *const c_char,
    count: *mut isize,
) -> *const c_char {
    let pattern = unsafe { CStr::from_ptr(pattern) };
    let replacement = unsafe { CStr::from_ptr(replacement) };
    let count = unsafe { &mut *count };
    *count = 0;
    if pattern.is_empty() {
        return c"".as_ptr();
    }
    let query = Query {
        view,
        mode,
        options,
        pattern: input(mode, pattern),
        replacement: input(mode, replacement),
    };
    let result = match action {
        REPLACE_ALL if query.send(SCI_GETREADONLY, 0, 0) != 0 => Err(
            c"Замена всех: Невозможно заменить текст. Текущий документ доступен только для чтения.",
        ),
        REPLACE if query.send(SCI_GETREADONLY, 0, 0) != 0 => {
            Err(c"Замена: Невозможно заменить текст. Текущий документ доступен только для чтения.")
        }
        NEXT | PREVIOUS | REPLACE => query.single(action),
        COUNT => query.all(false, count, |_| Ok(())).map(|()| {
            if *count == 1 {
                c"Подсчёт: 1 совпадение"
            } else {
                c"Подсчёт: $INT_REPLACE$ совпадений"
            }
        }),
        REPLACE_ALL => {
            query.send(SCI_BEGINUNDOACTION, 0, 0);
            let result = query.all(true, count, |_| Ok(()));
            query.send(SCI_ENDUNDOACTION, 0, 0);
            result.map(|()| {
                if *count == 1 {
                    c"Замена всех: заменено 1 совпадение"
                } else {
                    c"Замена всех: заменено $INT_REPLACE$ совпадений"
                }
            })
        }
        _ => Err(c"Поиск: Ошибка поиска"),
    };
    match result {
        Ok(message) => message.as_ptr(),
        Err(error) => {
            *count = -1;
            error.as_ptr()
        }
    }
}

#[cfg(test)]
mod tests {
    use super::extended;

    #[test]
    fn converts_extended_patterns_and_replacements() {
        assert_eq!(
            extended(r"я\r\n\t\0\\\b01000001\o102\d067\x44\u0414"),
            "я\r\n\t\0\\ABCDД".as_bytes()
        );
        assert_eq!(extended(r"\uD83D\uDE80"), "🚀".as_bytes());
        assert_eq!(extended(r"\q\xQ1\u12\"), br"\q\xQ1\u12\");
    }
}
