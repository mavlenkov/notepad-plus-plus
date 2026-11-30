use std::cmp::{Ordering, Reverse};

const DASH: u16 = b'-' as u16;
const ZERO: u16 = b'0' as u16;

// Sorters.h indexes std::wstring in Windows UTF-16 code units, even when a
// rectangular selection ends in the middle of a surrogate pair.
fn key(line: &str, (from, to): (usize, usize)) -> impl Iterator<Item = u16> + '_ {
    let start = if to == 0 { 0 } else { from };
    let width = if from < to { to - from } else { usize::MAX };
    line.encode_utf16().skip(start).take(width)
}

fn digit(unit: u16) -> bool {
    (ZERO..=b'9' as u16).contains(&unit)
}

fn number_start(text: &[u16]) -> bool {
    digit(text[0]) || (text[0] == DASH && text.get(1).is_some_and(|&c| digit(c)))
}

fn number_run<'a>(text: &mut &'a [u16]) -> (&'a [u16], usize) {
    let digits = text.strip_prefix(&[DASH]).unwrap_or(text);
    let end = digits
        .iter()
        .position(|&c| !digit(c))
        .unwrap_or(digits.len());
    let (run, tail) = digits.split_at(end);
    let zeros = run.iter().take_while(|&&c| c == ZERO).count();
    *text = tail;
    (&run[zeros..], zeros)
}

fn text_run<'a>(text: &mut &'a [u16]) -> &'a [u16] {
    // IntegerSorter skips one nonnumeric hyphen before each text chunk.
    let body = text.strip_prefix(&[DASH]).unwrap_or(text);
    let end = body
        .iter()
        .position(|&c| digit(c) || c == DASH)
        .unwrap_or(body.len());
    let (run, tail) = body.split_at(end);
    *text = tail;
    run
}

fn natural_compare(mut a: &[u16], mut b: &[u16]) -> Ordering {
    while !a.is_empty() && !b.is_empty() {
        let result = match (number_start(a), number_start(b)) {
            (true, true) => {
                let negative = a[0] == DASH;
                let other_negative = b[0] == DASH;
                if negative != other_negative {
                    return other_negative.cmp(&negative);
                }
                let (left, left_zeros) = number_run(&mut a);
                let (right, right_zeros) = number_run(&mut b);
                let magnitude = left.len().cmp(&right.len()).then_with(|| left.cmp(right));
                let signed = if negative {
                    magnitude.reverse()
                } else {
                    magnitude
                };
                signed.then_with(|| right_zeros.cmp(&left_zeros))
            }
            (false, false) => text_run(&mut a).cmp(text_run(&mut b)),
            _ => {
                let unit = a[0].cmp(&b[0]);
                a = &a[1..];
                b = &b[1..];
                unit
            }
        };
        if result != Ordering::Equal {
            return result;
        }
    }
    a.cmp(b)
}

fn sort_naturally(indices: &mut Vec<usize>, keys: &[Vec<u16>], descending: bool) {
    let before = |i: usize, j: usize| {
        let result = natural_compare(&keys[i], &keys[j]);
        if descending {
            result.is_gt()
        } else {
            result.is_lt()
        }
    };
    // The upstream pairs "-b" > "a", "a" > "0", "0" > "-b" form a cycle.
    // MSVC's sort and stable_sort both use insertion for up to 32 items.
    // Larger runs merge explicitly because slice::sort_by requires a total order.
    const RUN: usize = 32;
    for run in indices.chunks_mut(RUN) {
        for end in 1..run.len() {
            let item = run[end];
            let start = if before(item, run[0]) {
                0
            } else {
                run[..end]
                    .iter()
                    .rposition(|&i| !before(item, i))
                    .map_or(0, |i| i + 1)
            };
            run[start..=end].rotate_right(1);
        }
    }
    if indices.len() <= RUN {
        return;
    }
    let mut scratch = indices.clone();
    let mut width = RUN;
    while width < indices.len() {
        for (input, output) in indices.chunks(2 * width).zip(scratch.chunks_mut(2 * width)) {
            let (mut left, mut right) = input.split_at(width.min(input.len()));
            for slot in output {
                let run = if !right.is_empty() && (left.is_empty() || before(right[0], left[0])) {
                    &mut right
                } else {
                    &mut left
                };
                *slot = run[0];
                *run = &run[1..];
            }
        }
        std::mem::swap(indices, &mut scratch);
        width *= 2;
    }
}

// stringTakeWhileAdmissable accepts digits, the chosen separator, '-' and four
// ASCII whitespace characters. stodLocale consumes just the first decimal number.
fn decimal_key(units: impl Iterator<Item = u16>, separator: u16) -> Result<Option<f64>, ()> {
    let mut token = String::new();
    let mut point = false;
    let mut nonzero = false;
    for c in units.skip_while(|&c| matches!(c, 9 | 10 | 13 | 32)) {
        if digit(c) {
            token.push(char::from(c as u8));
            nonzero |= c != ZERO;
        } else if c == separator && !point {
            token.push('.');
            point = true;
        } else if c == DASH && token.is_empty() {
            token.push('-');
        } else {
            break;
        }
    }
    if token.is_empty() {
        return Ok(None);
    }
    let value = token.parse::<f64>().map_err(|_| ())?;
    if !value.is_finite() || (value == 0.0 && nonzero) {
        return Err(());
    }
    Ok(Some(value))
}

fn by_key<T: Ord>(indices: &mut [usize], descending: bool, make_key: impl Fn(usize) -> T) {
    if descending {
        indices.sort_by_cached_key(|&i| Reverse(make_key(i)));
    } else {
        indices.sort_by_cached_key(|&i| make_key(i));
    }
}

pub(super) fn order(
    lines: &[&str],
    kind: u32,
    descending: bool,
    columns: (usize, usize),
) -> Result<Vec<usize>, usize> {
    let mut indices: Vec<_> = (0..lines.len()).collect();
    match kind {
        0 => by_key(&mut indices, descending, |i| {
            key(lines[i], columns).collect::<Vec<_>>()
        }),
        1 => by_key(&mut indices, descending, |i| {
            // _wcsicmp stops at NUL and folds ASCII in Notepad++'s C locale.
            key(lines[i], columns)
                .take_while(|&c| c != 0)
                .map(|c| {
                    if (b'A' as u16..=b'Z' as u16).contains(&c) {
                        c + 32
                    } else {
                        c
                    }
                })
                .collect::<Vec<_>>()
        }),
        2 => {
            let keys = lines
                .iter()
                .map(|line| key(line, columns).collect())
                .collect::<Vec<_>>();
            sort_naturally(&mut indices, &keys, descending);
        }
        3 | 4 => {
            let separator = if kind == 3 { b',' } else { b'.' } as u16;
            let keys = lines
                .iter()
                .enumerate()
                .map(|(i, line)| decimal_key(key(line, columns), separator).map_err(|()| i))
                .collect::<Result<Vec<_>, _>>()?;
            indices.sort_by(|&a, &b| {
                // All accepted numbers are finite, and signed zeros compare equal.
                let result = keys[a].partial_cmp(&keys[b]).unwrap();
                if descending { result.reverse() } else { result }
            });
        }
        5 => by_key(&mut indices, descending, |i| key(lines[i], columns).count()),
        6 => indices.reverse(),
        // The native caller handles random order with the upstream std::shuffle.
        _ => return Err(0),
    }
    Ok(indices)
}

#[cfg(test)]
mod tests {
    use super::{natural_compare, order};
    use std::cmp::Ordering::{Equal, Greater, Less};

    const ALL: (usize, usize) = (0, 0);

    #[test]
    fn ordinal_uses_utf16_and_keeps_embedded_nuls() {
        let lines = ["\u{e000}", "💡", "\u{d7ff}", "x\0C", "x\0A", "x"];
        assert_eq!(order(&lines, 0, false, ALL), Ok(vec![5, 4, 3, 2, 1, 0]));
        assert_eq!(order(&lines, 0, true, ALL), Ok(vec![0, 1, 2, 3, 4, 5]));
    }

    #[test]
    fn case_insensitive_uses_c_locale_and_stops_at_nul() {
        let lines = ["я", "Я", "a\0z", "A\0A", "B", "[", "a"];
        assert_eq!(order(&lines, 1, false, ALL), Ok(vec![5, 2, 3, 6, 4, 1, 0]));
        assert_eq!(order(&lines, 1, true, ALL), Ok(vec![0, 1, 4, 2, 3, 6, 5]));
        assert_eq!(order(&["\0Azz", "\0aaa"], 1, false, (1, 1)), Ok(vec![1, 0]));
    }

    #[test]
    fn rectangular_keys_truncate_in_utf16_and_keep_ties_in_both_directions() {
        let lines = ["😀x", "😁x", "z!", "a", "x\0", "a!xyz"];
        assert_eq!(order(&lines, 0, false, (1, 2)), Ok(vec![3, 4, 2, 5, 0, 1]));
        assert_eq!(order(&lines, 0, true, (1, 2)), Ok(vec![1, 0, 2, 5, 4, 3]));
        assert_eq!(order(&lines, 5, false, (1, 2)), Ok(vec![3, 0, 1, 2, 4, 5]));
        assert_eq!(order(&lines, 5, true, (1, 1)), Ok(vec![5, 0, 1, 2, 4, 3]));
        assert_eq!(order(&lines, 0, false, (99, 101)), Ok((0..6).collect()));
    }

    #[test]
    fn length_counts_every_utf16_code_unit() {
        let lines = ["🐈", "", "Я\0", "A", "e\u{301}", "abc"];
        assert_eq!(order(&lines, 5, false, ALL), Ok(vec![1, 3, 0, 2, 4, 5]));
        assert_eq!(order(&lines, 5, true, ALL), Ok(vec![5, 0, 2, 4, 3, 1]));
    }

    #[test]
    fn natural_compares_signed_runs_arbitrary_magnitudes_and_leading_zeros() {
        let lines = [
            "a2z",
            "a10",
            "a-2",
            "a-10",
            "a02",
            "a-02",
            "a0",
            "a-0",
            "a002",
            "a999999999999999999999999999999",
            "a000",
            "a2a",
            "a2\0",
        ];
        let ascending = vec![3, 5, 2, 7, 10, 6, 8, 4, 12, 11, 0, 1, 9];
        assert_eq!(order(&lines, 2, false, ALL), Ok(ascending.clone()));
        assert_eq!(
            order(&lines, 2, true, ALL),
            Ok(ascending.into_iter().rev().collect())
        );
        let lines = ["p12a", "r2", "q02", "t2"];
        assert_eq!(order(&lines, 2, false, (1, 1)), Ok(vec![2, 1, 3, 0]));
    }

    #[test]
    fn natural_keeps_the_original_hyphen_comparisons_and_terminates_on_cycles() {
        let cmp = |a: &str, b: &str| {
            natural_compare(
                &a.encode_utf16().collect::<Vec<_>>(),
                &b.encode_utf16().collect::<Vec<_>>(),
            )
        };
        assert_eq!(cmp("0-0", "0-"), Greater);
        assert_eq!(cmp("a-b", "a--b"), Greater);
        assert_eq!(cmp("-abc", "abc"), Equal);
        assert_eq!(cmp("--", "-"), Greater);
        assert_eq!(cmp("-b", "a"), Greater);
        assert_eq!(cmp("a", "0"), Greater);
        assert_eq!(cmp("-b", "0"), Less);
        assert_eq!(
            order(&["-b", "a", "0", "-a"], 2, false, ALL),
            Ok(vec![3, 2, 1, 0])
        );
        let lines = ["-b", "a", "0", "-", "--", "0-0", "0-", "-a", "a-"].repeat(25);
        for descending in [false, true] {
            let mut indices = order(&lines, 2, descending, ALL).unwrap();
            indices.sort_unstable();
            assert_eq!(indices, (0..lines.len()).collect::<Vec<_>>());
        }
    }

    #[test]
    fn natural_keeps_equal_column_keys_in_order_across_merge_runs() {
        let value = |i: usize| (i * 41 % 23) as i32 - 11;
        let text: Vec<_> = (0..173).map(|i| format!("{i:03}#{}", value(i))).collect();
        let lines: Vec<_> = text.iter().map(String::as_str).collect();
        for descending in [false, true] {
            let mut expected: Vec<_> = (0..lines.len()).collect();
            expected.sort_by_key(|&i| if descending { -value(i) } else { value(i) });
            assert_eq!(order(&lines, 2, descending, (4, 4)), Ok(expected));
        }
    }

    #[test]
    fn decimal_sorts_numeric_prefixes_and_empty_keys_stably() {
        let lines = [
            "2.6", "2,5", "text", " +7", " -0.5", "-0,6", "  ", "1e9", "10-4", "2..4x",
        ];
        assert_eq!(
            order(&lines, 4, false, ALL),
            Ok(vec![2, 3, 6, 4, 5, 7, 1, 9, 0, 8])
        );
        assert_eq!(
            order(&lines, 3, false, ALL),
            Ok(vec![2, 3, 6, 5, 4, 7, 0, 9, 1, 8])
        );
        assert_eq!(
            order(&lines, 3, true, ALL),
            Ok(vec![8, 1, 0, 9, 7, 4, 5, 2, 3, 6])
        );
        let lines = ["p,5", "q-", "r0", "s!"];
        assert_eq!(order(&lines, 3, false, (2, 2)), Ok(vec![1, 2, 3, 0]));
    }

    #[test]
    fn decimal_distinguishes_inadmissible_prefixes_from_invalid_numbers() {
        let lines = [
            "\0-1",
            " \t+5",
            "nan",
            "∞",
            "\u{b}2",
            "2\0-3",
            " \t\r\n.5",
            "2.-3",
        ];
        assert_eq!(
            order(&lines, 4, true, ALL),
            Ok(vec![5, 7, 6, 0, 1, 2, 3, 4])
        );
        for bad in ["-", "-\0", ".", "\t-.", "--1", "- 1", ".-7"] {
            assert_eq!(
                order(&["abc", "-1.", bad, ".bad"], 4, false, ALL),
                Err(2),
                "{bad:?}"
            );
        }
        assert_eq!(order(&[".", ",x"], 3, false, ALL), Err(1));
        assert_eq!(order(&[".-", "--"], 3, false, ALL), Err(1));
        assert_eq!(order(&[".@", "!.bad"], 4, false, (1, 2)), Err(1));
    }

    #[test]
    fn decimal_checks_range_and_keeps_equal_f64_values_in_order() {
        let overflow = "9".repeat(309);
        let underflow = format!("0.{}1", "0".repeat(330));
        let subnormal = format!("0.{}5", "0".repeat(323));
        assert_eq!(order(&["", &overflow], 4, false, ALL), Err(1));
        assert_eq!(order(&["a", &underflow], 4, false, ALL), Err(1));
        let lines = [
            "9007199254740993",
            "-0",
            &subnormal,
            "0.0",
            "9007199254740992",
        ];
        assert_eq!(order(&lines, 4, false, ALL), Ok(vec![1, 3, 2, 0, 4]));
        assert_eq!(order(&lines, 4, true, ALL), Ok(vec![0, 4, 2, 1, 3]));
    }

    #[test]
    fn reverse_ignores_direction_and_columns_and_other_sorts_handle_short_input() {
        let lines = ["", "🐈", "\0", "-"];
        assert_eq!(order(&lines, 6, true, (5, 9)), Ok(vec![3, 2, 1, 0]));
        for kind in 0..=6 {
            assert_eq!(order(&[], kind, false, ALL), Ok(vec![]));
            assert_eq!(order(&["1"], kind, false, ALL), Ok(vec![0]));
        }
    }
}
