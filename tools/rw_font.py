#!/usr/bin/env python3
"""Puts fonts into a C source file, with only the characters an application uses.

Normally run by the CMake function rw_embed_font(). It reads the application's sources (and the
headers they include with quotes), collects every character found in string literals, and writes an
`rw_font_data` that has them. If none of the fonts has one of them, the build fails and names the
place.

Bitmap fonts: .hex (GNU Unifont), .bdf, both optionally gzipped, and the text format of
tools/fonts/block.txt. They extend the built-in font, so only what that lacks is taken from them.

Vector fonts: .ttf, .otf, and .ttc, where "#2" after the name selects the third font of a
collection. fontTools reduces them to what is needed (`pip install fonttools`). Without it they are
embedded as they are.

The built-in font is made with:

  tools/rw_font.py --builtin rwi_font_block --font tools/fonts/block.txt --out src/text/font_block.c
"""

import argparse
import gzip
import os
import re
import struct
import sys

ASCII = range(0x20, 0x7F)

BUILTIN_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "fonts", "block.txt")

# Size of a pixel of the built-in font in logical pixels. Those of other bitmap fonts are 1.
BUILTIN_PIXEL = 2

VECTOR = (".ttf", ".otf", ".ttc", ".otc")
# What the library itself writes, if the fonts have it.
OPTIONAL = {0x2026, 0x2022, 0x2013, 0x2014, 0x2018, 0x2019, 0x201C, 0x201D}
# What text is shaped with, see src/text/shape.c.
FEATURES = """ccmp locl rlig calt clig liga rclt kern mark mkmk curs dist abvm blwm
    isol fina fin2 fin3 medi med2 init ljmo vjmo tjmo stch mset rtlm rtla ltra ltrm
    nukt akhn rphf rkrf pref blwf abvf half pstf vatu cjct cfar pres abvs blws psts haln""".split()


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
        sys.exit("error: %s: unknown font format, expected .ttf, .otf, .ttc, .hex or .bdf" % path)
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


# ---- Vector fonts ----


def split_index(path):
    name, _, index = path.rpartition("#")
    return (name, int(index)) if name and index.isdigit() else (path, 0)


def is_vector(path):
    return split_index(path)[0].lower().endswith(VECTOR)


class Vector:
    """What has to be known about a vector font to choose characters: these few tables are read
    here, so that fontTools is not needed for it."""

    def __init__(self, path):
        self.path = path
        self.file, self.index = split_index(path)
        with open(self.file, "rb") as f:
            self.data = f.read()
        start = 0
        if self.data[:4] == b"ttcf":
            count = self.u32(8)
            if self.index >= count:
                sys.exit("error: %s: there are only %d fonts in it" % (path, count))
            start = self.u32(12 + 4 * self.index)
        if self.data[start : start + 4] not in (b"\0\1\0\0", b"OTTO", b"true"):
            sys.exit("error: %s: not a TrueType or OpenType font" % path)
        self.tables = {}
        for i in range(self.u16(start + 4)):
            at = start + 12 + 16 * i
            self.tables[self.data[at : at + 4]] = self.u32(at + 8)
        os2, head = self.tables.get(b"OS/2"), self.tables.get(b"head")
        self.weight = self.u16(os2 + 4) if os2 else 400
        self.italic = bool(self.u16(head + 44) & 2) if head else False
        self.characters = self.read_cmap()

    def u16(self, at):
        return struct.unpack_from(">H", self.data, at)[0]

    def u32(self, at):
        return struct.unpack_from(">I", self.data, at)[0]

    def read_cmap(self):
        cmap = self.tables.get(b"cmap")
        if cmap is None:
            sys.exit("error: %s: has no characters" % self.path)
        found = set()
        for i in range(self.u16(cmap + 2)):
            platform, encoding = self.u16(cmap + 4 + 8 * i), self.u16(cmap + 6 + 8 * i)
            at = cmap + self.u32(cmap + 8 + 8 * i)
            if (platform, encoding) not in ((3, 1), (3, 10)) and platform != 0:
                continue
            kind = self.u16(at)
            if kind == 4:
                n = self.u16(at + 6) // 2
                for k in range(n):
                    last = self.u16(at + 14 + 2 * k)
                    first = self.u16(at + 16 + 2 * n + 2 * k)
                    delta = self.u16(at + 16 + 4 * n + 2 * k)
                    place = at + 16 + 6 * n + 2 * k
                    offset = self.u16(place)
                    for c in range(first, last + 1):
                        glyph = self.u16(place + offset + 2 * (c - first)) if offset else c
                        if c != 0xFFFF and glyph and (glyph + delta) & 0xFFFF:
                            found.add(c)
            elif kind == 12:
                for k in range(self.u32(at + 12)):
                    first, last, glyph = struct.unpack_from(">III", self.data, at + 16 + 12 * k)
                    found.update(range(first + (glyph == 0), last + 1))
        return found

    def subset(self, wanted):
        try:
            from fontTools import subset, ttLib
        except ImportError:
            print(
                "%s: embedded as a whole, %.1f MB; `pip install fonttools` to have only the "
                "characters in it that are used" % (self.file, len(self.data) / 1e6),
                file=sys.stderr,
            )
            if self.data[:4] == b"ttcf" and self.index:
                sys.exit("error: %s: fontTools is needed to take a font out of a collection" % self.path)
            return self.data
        import io
        import logging

        logging.getLogger("fontTools").setLevel(logging.ERROR)
        o = subset.Options()
        o.layout_features = FEATURES
        o.hinting = False
        o.legacy_kern = True
        o.notdef_outline = True
        o.name_IDs = [1, 2, 16, 17]
        o.name_languages = [0x409]
        o.drop_tables += ["DSIG", "STAT", "MVAR", "meta", "VORG", "vhea", "vmtx", "VVAR", "BASE"]
        o.ignore_missing_unicodes = True
        font = ttLib.TTFont(io.BytesIO(self.data), fontNumber=self.index, lazy=True)
        font.recalcTimestamp = False  # the same input gives the same output
        s = subset.Subsetter(o)
        s.populate(unicodes=wanted)
        s.subset(font)
        out = io.BytesIO()
        font.save(out)
        return out.getvalue()


# ---- Output ----


def height_of(glyphs, letter, otherwise):
    g = glyphs.get(ord(letter))
    return -g.top if g and g.rows and g.top < 0 else otherwise


def pack(glyphs, pixel):
    """The format of src/text/bitmap.c."""
    bits, table = bytearray(), bytearray()
    for code in sorted(glyphs):
        g = glyphs[code]
        table += struct.pack(
            ">IIbbBB", code << 8 | min(g.advance, 255), len(bits) << 8 | g.width, g.left, g.top,
            len(g.rows), 0)
        bits += g.data()
    if len(bits) >= 1 << 24:
        sys.exit("error: more than 16 MB of glyphs")
    head = struct.pack(">4sIBBBBI", b"RWB1", len(glyphs), pixel, height_of(glyphs, "H", 10),
                       height_of(glyphs, "x", 7), 1, 0)
    return bytes(head + table + bits)


def write_fonts(out, name, fonts, internal=False):
    """`fonts`: pairs of a description and the bytes. All but the first one have private names."""
    lines = ["/* Generated by tools/rw_font.py; do not edit. */", "#include <razorwings/font.h>"]
    for i in reversed(range(len(fonts))):
        about, data = fonts[i]
        lines += ["", "/* %s, %d bytes */" % (about.replace("*/", ""), len(data))]
        lines.append("static const uint8_t bytes_%d[] = {" % i)
        lines += ["    " + ",".join(map(str, data[k : k + 24])) + ","
                  for k in range(0, len(data), 24)]
        lines.append("};")
        after = "&font_%d" % (i + 1) if i + 1 < len(fonts) else "NULL"
        value = "{bytes_%d, sizeof(bytes_%d), %s};" % (i, i, after)
        if i:
            lines.append("static const rw_font_data font_%d = %s" % (i, value))
        else:
            if internal:
                lines.append("extern const rw_font_data %s;" % name)
            lines.append("const rw_font_data %s = %s" % (name, value))
    with open(out, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")


def main():
    p = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    p.add_argument("--name", default="app_font")
    p.add_argument("--builtin", metavar="NAME", help="write all glyphs, for the library itself")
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
        about = "%d glyphs" % len(glyphs)
        write_fonts(a.out, a.builtin, [(about, pack(glyphs, BUILTIN_PIXEL))], internal=True)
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
    everything = "all" in a.charset

    # With a vector font first, that one also has the Latin letters. Otherwise the built-in one does.
    vectors = [Vector(path) for path in a.font if is_vector(path)]
    pixel = not is_vector(a.font[0])
    builtin = read_font(BUILTIN_FILE, None)
    covered = set(builtin) if pixel else set()
    fonts, count, glyphs = [], 0, {}
    for path in a.font:
        if is_vector(path):
            continue
        wanted = None if everything else used.keys() - glyphs.keys()
        for code, g in read_font(path, wanted).items():
            if code not in builtin:
                glyphs.setdefault(code, g)
    if glyphs:
        fonts.append(("%d glyphs of %s" % (len(glyphs), ", ".join(
            os.path.basename(p) for p in a.font if not is_vector(p))), pack(glyphs, 1)))
        count += len(glyphs)
        covered |= glyphs.keys()

    styles = {}  # what earlier fonts of the same weight have
    for v in vectors:
        style = styles.setdefault((v.weight, v.italic), set(covered) if pixel else set())
        wanted = set(v.characters) if everything else v.characters & (
            used.keys() | set(ASCII) | {0xA0} | OPTIONAL)
        wanted -= style
        if not wanted & (used.keys() | set(ASCII)):
            print("%s: has nothing that is needed" % v.path, file=sys.stderr)
            continue
        style |= wanted
        covered |= wanted
        # The marks that shaping looks for on its own.
        joiners = {0x200C, 0x200D, 0x25CC} & v.characters
        fonts.append(("%d characters of %s" % (len(wanted), os.path.basename(v.path)),
                      v.subset(wanted | joiners)))
        count += len(wanted)
    fonts.sort(key=lambda f: f[1][:4] == b"RWB1" and not pixel)

    ignorable = {0x00AD, 0x061C, 0xFEFF, *range(0x200B, 0x2010), *range(0x202A, 0x202F),
                 *range(0x2060, 0x2070), *range(0xFE00, 0xFE10), *range(0xE0100, 0xE01F0)}
    missing = sorted(c for c in required if c not in covered and c not in ignorable)
    for c in missing:
        print(
            "%s: %s: no glyph for %s (U+%04X)"
            % (required[c], "warning" if a.allow_missing else "error", chr(c), c),
            file=sys.stderr,
        )
    if missing and not a.allow_missing:
        sys.exit(1)

    if not fonts:
        fonts.append(("nothing that the built-in font lacks", pack({0x20: builtin[0x20]}, 1)))
    write_fonts(a.out, a.name, fonts)
    if a.depfile:
        inputs = [BUILTIN_FILE] + files + a.text + [split_index(f)[0] for f in a.font]
        escape = lambda s: s.replace("\\", "/").replace(" ", "\\ ")
        with open(a.depfile, "w", encoding="utf-8") as f:
            f.write("%s: %s\n" % (escape(a.out), " ".join(escape(x) for x in inputs)))
    print("%s: %d characters, %.1f KB" % (a.name, count, sum(len(f[1]) for f in fonts) / 1024))


if __name__ == "__main__":
    main()
