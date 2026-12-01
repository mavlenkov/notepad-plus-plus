"""Build the Windows single-byte mappings from the standard Python codecs."""

import re
from pathlib import Path


MAPPER = Path(__file__).resolve().parents[1] / "PowerEditor/src/EncodingMapper.cpp"
DBCS = {932, 936, 949, 950, 51949}

# Windows NLS maps unassigned slots to distinct C1 or private-use characters.
# Each list gives the source bytes in order from its first private-use value.
PRIVATE = {
    857: (0xF8BB, "d5 e7 f2"),
    874: (0xF8C1, "db dc dd de fc fd fe ff"),
    1253: (0xF8F9, "aa d2 ff"),
    1255: (0xF88D, "d9 da db dc dd de df fb fc ff"),
    1257: (0xF8FC, "a1 a5"),
    28593: (0xF7F5, "a5 ae be c3 d0 e3 f0"),
    28596: (0xF7C8, "a1 a2 a3 a5 a6 a7 a8 a9 aa ab ae af b0 b1 b2 b3 b4 b5 b6 b7 b8 b9 ba bc bd be c0 db dc dd de df f3 f4 f5 f6 f7 f8 f9 fa fb fc fd fe ff"),
    28597: (0xF7C2, "a4 a5 aa ae d2 ff"),
    28598: (0xF79C, "a1 bf c0 c1 c2 c3 c4 c5 c6 c7 c8 c9 ca cb cc cd ce cf d0 d1 d2 d3 d4 d5 d6 d7 d8 d9 da db dc dd de fb fc fd fe ff"),
}

# Other differences between the Windows code pages and the system codec tables.
OVERRIDES = {
    1255: {0xCA: 0x05BA},
    10007: {0xA2: 0x00A2, 0xB6: 0x2202, 0xFF: 0x00A4},
    21866: {0xAE: 0x045E, 0xBE: 0x040E},
    28597: {0xA1: 0x02BD, 0xA2: 0x02BC},
    28598: {0xAF: 0x203E},
}


def high_table(cp):
    codec = {10007: "mac_cyrillic", 20866: "koi8_r", 21866: "koi8_u"}.get(cp, f"cp{cp}")
    if 28591 <= cp <= 28605:
        codec = f"iso8859_{cp - 28590}"
    differences = dict(OVERRIDES.get(cp, {}))
    if cp in PRIVATE:
        first, slots = PRIVATE[cp]
        differences.update((b, first + index) for index, b in enumerate(bytes.fromhex(slots)))
    table = []
    for b in range(128, 256):
        if b in differences:
            val = differences[b]
        else:
            try:
                val = ord(bytes([b]).decode(codec))
            except UnicodeDecodeError:
                if b > 0x9F:
                    raise
                val = b
        table.append(val)
    if min(table) < 128 or len(set(table)) != 128:
        raise ValueError(f"Ambiguous single-byte mapping for {cp}")
    return table


pages = sorted(int(n) for n in re.findall(r'^\s*\{(\d+),\s*"[^"]*"\}', MAPPER.read_text(), re.M)
               if int(n) and int(n) not in DBCS)
if len(pages) != 41:
    raise ValueError("Unexpected single-byte encoding list in EncodingMapper.cpp")
print("const SINGLE_BYTE: &[(u32, [u16; 128])] = &[")
for page in pages:
    data = high_table(page)
    print(f"    ({page}, [")
    for i in range(0, len(data), 16):
        print("        " + " ".join(f"0x{x:04x}," for x in data[i:i + 16]))
    print("    ]),")
print("];")


def windows_extensions(page):
    """Windows NLS byte positions that GNU iconv leaves unassigned."""
    entries = {}

    def block(first, leads, trails):
        for lead in leads:
            for trail in trails:
                entries[lead << 8 | trail] = first
                first += 1

    if page == 932:
        entries.update({0x80: 0x0080, 0xA0: 0xF8F0, 0xFD: 0xF8F1, 0xFE: 0xF8F2, 0xFF: 0xF8F3})
    elif page == 936:
        block(0xE000, range(0xAA, 0xB0), range(0xA1, 0xFF))
        block(0xE234, range(0xF8, 0xFF), range(0xA1, 0xFF))
        block(0xE4C6, range(0xA1, 0xA8), [*range(0x40, 0x7F), *range(0x80, 0xA1)])
        # Remaining consecutive private-use characters occupy gaps in the GBK table.
        first = 0xE766
        for start, end in [
            (0xA2AB, 0xA2B0), (0xA2E3, 0xA2E4), (0xA2EF, 0xA2F0), (0xA2FD, 0xA2FE),
            (0xA4F4, 0xA4FE), (0xA5F7, 0xA5FE), (0xA6B9, 0xA6C0), (0xA6D9, 0xA6DF),
            (0xA6EC, 0xA6ED), (0xA6F3, 0xA6F3), (0xA6F6, 0xA6FE), (0xA7C2, 0xA7D0),
            (0xA7F2, 0xA7FE), (0xA896, 0xA8A0), (0xA8BC, 0xA8BC), (0xA8BF, 0xA8BF),
            (0xA8C1, 0xA8C4), (0xA8EA, 0xA8FE), (0xA958, 0xA958), (0xA95B, 0xA95B),
            (0xA95D, 0xA95F), (0xA989, 0xA995), (0xA997, 0xA9A3), (0xA9F0, 0xA9FE),
            (0xD7FA, 0xD7FE), (0xFE50, 0xFE7E), (0xFE80, 0xFEA0),
        ]:
            for code in range(start, end + 1):
                entries[code] = first
                first += 1
        entries[0xFF] = 0xF8F5
    elif page == 949:
        block(0xE000, [0xC9, 0xFE], range(0xA1, 0xFF))
        entries.update({0x80: 0x0080, 0xFF: 0xF8F7})
    elif page == 950:
        trails = [*range(0x40, 0x7F), *range(0xA1, 0xFF)]
        block(0xE000, range(0xFA, 0xFF), trails)
        block(0xE311, range(0x8E, 0xA1), trails)
        block(0xEEB8, range(0x81, 0x8E), trails)
        entries[0xFF] = 0xF8F8
    return entries


print("fn extensions(page: u32) -> &'static [(u16, u16, u16)] { match page {")
for page in sorted(DBCS - {51949}):
    ranges = []
    for code, value in sorted(windows_extensions(page).items()):
        if ranges and code == ranges[-1][1] + 1 and value == ranges[-1][2] + code - ranges[-1][0]:
            ranges[-1][1] = code
        else:
            ranges.append([code, code, value])
    print(f"    {page} => &[")
    for start, end, value in ranges:
        print(f"        (0x{start:04x}, 0x{end:04x}, 0x{value:04x}),")
    print("    ],")
print("    _ => &[],\n}}")
