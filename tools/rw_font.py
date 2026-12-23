#!/usr/bin/env python3
"""Turns bitmap fonts into C source with only the characters an application uses.

Normally run by the CMake function rw_embed_font(). It reads the application's sources (and the
headers they include with quotes), collects every character found in string literals that the
built-in font lacks, and writes an `rw_font` with exactly these glyphs. If the fonts lack one of
them, the build fails and names the place.

Font formats: .hex (GNU Unifont), .bdf, both optionally gzipped, and the text format of
tools/fonts/block.txt. The built-in font is made with:

  tools/rw_font.py --builtin rw_font_block --font tools/fonts/block.txt --out src/core/font_block.c
"""

import argparse
import gzip
import os
import re
import sys

ASCII = range(0x20, 0x7F)

BUILTIN = "rw_font_block"
BUILTIN_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fonts", "block.txt")

# See rw_font in font.h. Embedded fonts share the metrics of the built-in one, but have full
# resolution: one of their pixels is one logical pixel.
BUILTIN_PIXEL, ASCENT, SPACING = 2, 14, 2


class Glyph:
    """rows: list of '#'/'.' strings; top: rows from the baseline to the first row, negative = up."""

    def __init__(self, rows, left, top, advance, trim_columns=True):
        first = next((i for i, r in enumerate(rows) if "#" in r), None)
        if first is None:
            self.rows, self.left, self.top, self.advance = [], 0, 0, advance
            return
        last = max(i for i, r in enumerate(rows) if "#" in r)
        rows, top = rows[first : last + 1], top + first
        if trim_columns:
            a = min(r.index("#") for r in rows if "#" in r)
            b = max(r.rindex("#") for r in rows if "#" in r) + 1
            rows, left = [r[a:b] for r in rows], left + a
        self.rows, self.left, self.top, self.advance = rows, left, top, advance

    @property
    def width(self):
        return len(self.rows[0]) if self.rows else 0

    def data(self):
        out = bytearray()
        for row in self.rows:
            padded = row.ljust((len(row) + 7) // 8 * 8, ".")
            for i in range(0, len(padded), 8):
                out.append(int(padded[i : i + 8].replace("#", "1").replace(".", "0"), 2))
        return bytes(out)


def hex_rows(digits, width, height):
    per_row = len(digits) // height
    rows = []
    for y in range(height):
        bits = bin(int(digits[y * per_row : (y + 1) * per_row], 16))[2:].zfill(per_row * 4)
        rows.append(bits[:width].ljust(width, "0").replace("1", "#").replace("0", "."))
    return rows


def read_hex(lines, wanted):
    for line in lines:
        code, _, digits = line.strip().partition(":")
        if digits and (wanted is None or int(code, 16) in wanted):
            width = len(digits) // 4
            yield int(code, 16), Glyph(hex_rows(digits, width, 16), 0, -14, width)


def read_bdf(lines, wanted):
    lines = iter(lines)
    for line in lines:
        if not line.startswith("STARTCHAR"):
            continue
        code, advance, box = -1, None, (0, 0, 0, 0)
        for line in lines:
            word, *args = line.split()
            if word == "ENCODING":
                code = int(args[0])
            elif word == "DWIDTH":
                advance = int(args[0])
            elif word == "BBX":
                box = tuple(int(a) for a in args[:4])
            elif word in ("BITMAP", "ENDCHAR"):
                break
        rows = []
        for line in lines:
            if line.startswith("ENDCHAR"):
                break
            rows.append(line.strip())
        if code < 0 or (wanted is not None and code not in wanted):
            continue
        w, h, x, y = box
        bitmap = hex_rows("".join(rows), w, h) if rows and w and h else []
        yield code, Glyph(bitmap, x, -(y + h), advance or w)


def read_art(lines, wanted):
    lines = [l.rstrip("\n") for l in lines if not l.startswith("//")]
    head = dict(p.split("=") for p in lines[0].split()[1:])
    ascent = int(head["ascent"])
    for block in "\n".join(lines[1:]).split("\n\n"):
        block = [l.split() for l in block.split("\n") if l.strip()]
        if not block:
            continue
        for i, name in enumerate(block[0]):
            code = 0x20 if name == "SPACE" else ord(name)
            rows = [row[i] for row in block[1:]]
            if len({len(r) for r in rows}) != 1:
                sys.exit("error: uneven rows in glyph %r" % name)
            if wanted is None or code in wanted:
                yield code, Glyph(rows, 0, -ascent, len(rows[0]), trim_columns=False)


def read_font(path, wanted):
    opener = gzip.open if path.endswith(".gz") else open
    kind = os.path.splitext(path[:-3] if path.endswith(".gz") else path)[1]
    reader = {".hex": read_hex, ".bdf": read_bdf, ".txt": read_art}.get(kind)
    if not reader:
        sys.exit("error: %s: unknown font format, expected .hex, .bdf or .txt" % path)
    with opener(path, "rt", encoding="utf-8", errors="replace") as f:
        return dict(reader(f, wanted))


# ---- Characters used by the sources ----

TOKEN = re.compile(
    r"""//[^\n]*|/\*.*?\*/"""
    r"""|(?P<raw>R"(?P<tag>[^()\\\s]{0,16})\((?P<body>.*?)\)(?P=tag)")"""
    r"""|"(?P<str>(?:\\.|[^"\\\n])*)"|'(?:\\.|[^'\\\n])*'""",
    re.S,
)
ESCAPE = re.compile(
    r"\\(?:u(?P<u>[0-9a-fA-F]{4})|U(?P<U>[0-9a-fA-F]{8})|x(?P<x>[0-9a-fA-F]+)|(?P<o>[0-7]{1,3})|(?P<c>.))",
    re.S,
)
INCLUDE = re.compile(r'^[ \t]*#[ \t]*include[ \t]*"([^"\n]+)"', re.M)


def unescape(literal):
    def value(m):
        if m["u"] or m["U"]:
            return chr(int(m["u"] or m["U"], 16)).encode("utf-8", "ignore")
        if m["x"] or m["o"]:
            return bytes([int(m["x"] or m["o"], 16 if m["x"] else 8) & 0xFF])
        return b" "

    out, pos = b"", 0
    for m in ESCAPE.finditer(literal):
        out += literal[pos : m.start()].encode("utf-8", "ignore") + value(m)
        pos = m.end()
    return (out + literal[pos:].encode("utf-8", "ignore")).decode("utf-8", "ignore")


def collect_sources(paths, include_dirs, used):
    """Adds {code point: "file:line"} for all string literals. Returns the files read."""
    todo, seen = [os.path.abspath(p) for p in paths], []
    while todo:
        path = todo.pop(0)
        if path in seen or not os.path.isfile(path):
            continue
        seen.append(path)
        with open(path, encoding="utf-8", errors="replace") as f:
            text = f.read()
        for m in TOKEN.finditer(text):
            chars = m["body"] if m["raw"] else unescape(m["str"]) if m["str"] else ""
            for c in chars:
                if ord(c) >= 0x7F and ord(c) not in used:
                    used[ord(c)] = "%s:%d" % (path, text.count("\n", 0, m.start()) + 1)
        for name in INCLUDE.findall(text):
            for base in [os.path.dirname(path)] + include_dirs:
                if os.path.isfile(os.path.join(base, name)):
                    todo.append(os.path.abspath(os.path.join(base, name)))
                    break
    return seen


def charset(name):
    """Characters of a legacy encoding, for text that is not known at build time."""
    if name == "latin1":
        return range(0xA0, 0x100)
    if name in ("gb2312", "gb2312-1"):  # -1: symbols and the 3755 most common characters
        last = 0xD7 if name == "gb2312-1" else 0xF7
        rows = [b for b in range(0xA1, last + 1) if b < 0xAA or b >= 0xB0]
        cells = (bytes([hi, lo]).decode("gb2312", "ignore") for hi in rows for lo in range(0xA1, 0xFF))
        return [ord(c) for c in cells if c]
    if name in ("gbk", "big5"):
        cells = (bytes([hi, lo]).decode(name, "ignore")
                 for hi in range(0x81, 0xFF) for lo in range(0x40, 0xFF))
        return [ord(c) for c in cells if len(c) == 1 and ord(c) >= 0x80]
    sys.exit("error: unknown charset %r, expected latin1, gb2312-1, gb2312, gbk, big5 or all" % name)


# ---- Output ----


def write_font(out, name, glyphs, fallback):
    data, table = bytearray(), []
    for code in sorted(glyphs):
        g = glyphs[code]
        table.append(
            "    {0x%04x, %d, %d, %d, %d, %d, %d, 0},"
            % (code, g.advance, len(data), g.width, g.left, g.top, len(g.rows))
        )
        data += g.data()
    lines = [
        "/* Generated by tools/rw_font.py; do not edit. %d glyphs, %d bytes. */"
        % (len(table), 12 * len(table) + len(data)),
        "#include <razorwings/font.h>",
        "",
        "/* code point, advance, offset, width, x, y, height */",
        "static const rw_font_glyph glyphs[] = {",
        *(table or ["    {0, 0, 0, 0, 0, 0, 0, 0},"]),
        "};",
        "",
        "static const uint8_t bits[] = {",
        *(
            "    " + " ".join("0x%02x," % b for b in data[i : i + 16])
            for i in range(0, max(len(data), 1), 16)
        ),
        *([] if data else ["    0,"]),
        "};",
        "",
        "const rw_font %s = {" % name,
        "    .glyphs = glyphs,",
        "    .bits = bits,",
        "    .count = %d," % len(table),
        "    .pixel = %d," % (1 if fallback else BUILTIN_PIXEL),
        "    .ascent = %d," % ASCENT,
        "    .spacing = %d," % SPACING,
        "    .shadow = true,",
        "    .fallback = %s," % ("&" + fallback if fallback else "NULL"),
        "};",
    ]
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    return 12 * len(table) + len(data)


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--name", default="app_font")
    p.add_argument("--builtin", metavar="NAME", help="write all glyphs, without a base font")
    p.add_argument("--font", action="append", required=True, help="earlier ones take precedence")
    p.add_argument("--charset", action="append", default=[])
    p.add_argument("--text", action="append", default=[], help="file whose whole content counts")
    p.add_argument("--include-dir", action="append", default=[])
    p.add_argument("--allow-missing", action="store_true")
    p.add_argument("--depfile")
    p.add_argument("--out", required=True)
    p.add_argument("sources", nargs="*")
    a = p.parse_args()

    if a.builtin:
        glyphs = read_font(a.font[0], None)
        missing = [chr(c) for c in ASCII if c not in glyphs]
        if missing:
            sys.exit("error: %s lacks %s" % (a.font[0], " ".join(missing)))
        write_font(a.out, a.builtin, glyphs, None)
        return

    used = {}
    files = collect_sources(a.sources, a.include_dir, used)
    for path in a.text:
        with open(path, encoding="utf-8") as f:
            for c in f.read():
                if ord(c) >= 0x7F:
                    used.setdefault(ord(c), path)
    required = dict(used)
    for name in a.charset:
        if name != "all":
            for c in charset(name):
                used.setdefault(c, "")

    builtin = read_font(BUILTIN_FILE, None)
    for c in builtin:
        used.pop(c, None)
        required.pop(c, None)

    glyphs = {}
    for path in a.font:
        wanted = None if "all" in a.charset else used.keys() - glyphs.keys()
        for code, g in read_font(path, wanted).items():
            if code not in builtin:
                glyphs.setdefault(code, g)
    missing = sorted(c for c in required if c not in glyphs)
    for c in missing:
        print(
            "%s: %s: no glyph for %s (U+%04X)"
            % (required[c], "warning" if a.allow_missing else "error", chr(c), c),
            file=sys.stderr,
        )
    if missing and not a.allow_missing:
        sys.exit(1)

    size = write_font(a.out, a.name, glyphs, BUILTIN)
    if a.depfile:
        escape = lambda s: s.replace("\\", "/").replace(" ", "\\ ")
        with open(a.depfile, "w", encoding="utf-8") as f:
            f.write("%s: %s\n" % (escape(a.out), " ".join(escape(x) for x in [BUILTIN_FILE] + files + a.text + a.font)))
    print("%s: %d glyphs, %.1f KB" % (a.name, len(glyphs), size / 1024))


if __name__ == "__main__":
    main()
