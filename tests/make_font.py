#!/usr/bin/env python3
"""Makes the fonts that test_shape.c uses, so that it needs no installed ones: boxes of known sizes,
with one example of everything that shaping has to do. Needs fontTools.

  tests/make_font.py > tests/shape_font.h
"""

import io
import sys

from fontTools.feaLib.builder import addOpenTypeFeaturesFromString
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.t2CharStringPen import T2CharStringPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib.tables.TupleVariation import TupleVariation

# Name: (character, advance, box). The order is the number, see the enum in test_shape.c.
GLYPHS = {
    ".notdef": (None, 500, (50, 0, 450, 700)),
    "space": (0x20, 250, None),
    "A": (0x41, 600, (0, 0, 600, 700)),
    "V": (0x56, 600, (0, 0, 600, 700)),
    "f": (0x66, 300, (0, 0, 300, 700)),
    "i": (0x69, 200, (0, 0, 200, 700)),
    "f_i": (None, 450, (0, 0, 450, 700)),
    "e": (0x65, 500, (0, 0, 500, 500)),
    "acute": (0x301, 0, (-100, 550, 100, 700)),
    "eacute": (0xE9, 500, (0, 0, 500, 700)),
    "x": (0x78, 500, (0, 0, 500, 500)),
    "round": (0x6F, 800, "round"),
    "alef": (0x5D0, 500, (0, 0, 500, 600)),
    "bet": (0x5D1, 450, (0, 0, 450, 600)),
    "beh": (0x628, 700, (0, 0, 700, 300)),
    "beh.init": (None, 300, (0, 0, 300, 300)),
    "beh.medi": (None, 350, (0, 0, 350, 300)),
    "beh.fina": (None, 650, (0, 0, 650, 300)),
    "lam": (0x644, 600, (0, 0, 600, 700)),
    "lam.init": (None, 250, (0, 0, 250, 700)),
    "arabicalef": (0x627, 200, (0, 0, 200, 700)),
    "arabicalef.fina": (None, 220, (0, 0, 220, 700)),
    "lam_alef": (None, 400, (0, 0, 400, 700)),
    "fatha": (0x64E, 0, (-50, 750, 50, 800)),
    "ka": (0x915, 700, (0, 0, 700, 600)),
    "ssa": (0x937, 650, (0, 0, 650, 600)),
    "virama": (0x94D, 0, (-100, -100, 0, 0)),
    "k_ssa": (None, 900, (0, 0, 900, 600)),
    "isign": (0x93F, 260, (0, 0, 260, 800)),
}

FEATURES = """
languagesystem DFLT dflt;
languagesystem latn dflt;
languagesystem arab dflt;
languagesystem dev2 dflt;
feature liga { sub f i by f_i; } liga;
feature init { sub beh by beh.init; sub lam by lam.init; } init;
feature medi { sub beh by beh.medi; } medi;
feature fina { sub beh by beh.fina; sub arabicalef by arabicalef.fina; } fina;
feature rlig { lookupflag IgnoreMarks; sub lam.init arabicalef.fina by lam_alef; } rlig;
feature akhn { script dev2; sub ka virama ssa by k_ssa; } akhn;
feature kern { pos A V -80; pos V A -70; } kern;
markClass acute <anchor 0 500> @TOP;
markClass fatha <anchor 0 700> @TOP;
feature mark {
  pos base [e x] <anchor 250 520> mark @TOP;
  pos base [beh] <anchor 350 320> mark @TOP;
  pos ligature lam_alef <anchor 300 720> mark @TOP ligComponent <anchor 100 720> mark @TOP;
} mark;
table GDEF {
  GlyphClassDef [A V f i e eacute x beh lam ka ssa], [f_i lam_alef k_ssa], [acute fatha virama], ;
} GDEF;
"""


def draw(pen, shape):
    if shape == "round":  # a diamond with round sides
        pen.moveTo((400, 0))
        if isinstance(pen, TTGlyphPen):
            for a, b in (((800, 0), (800, 400)), ((800, 800), (400, 800)), ((0, 800), (0, 400)),
                         ((0, 0), (400, 0))):
                pen.qCurveTo(a, b)
        else:
            k = 221  # nearly a circle
            pen.curveTo((400 + k, 0), (800, 400 - k), (800, 400))
            pen.curveTo((800, 400 + k), (400 + k, 800), (400, 800))
            pen.curveTo((400 - k, 800), (0, 400 + k), (0, 400))
            pen.curveTo((0, 400 - k), (400 - k, 0), (400, 0))
        pen.closePath()
    elif shape:
        x0, y0, x1, y1 = shape
        pen.moveTo((x0, y0))
        for p in (x0, y1), (x1, y1), (x1, y0):
            pen.lineTo(p)
        pen.closePath()


def make(cff):
    b = FontBuilder(1000, isTTF=not cff)
    b.setupGlyphOrder(list(GLYPHS))
    b.setupCharacterMap({c: name for name, (c, _, _) in GLYPHS.items() if c})
    shapes = {}
    for name, (_, advance, shape) in GLYPHS.items():
        pen = T2CharStringPen(advance, None) if cff else TTGlyphPen(None)
        draw(pen, shape)
        shapes[name] = pen.getCharString() if cff else pen.glyph()
    if cff:
        b.setupCFF("Boxes", {}, shapes, {})
    else:
        b.setupGlyf(shapes)
    b.setupHorizontalMetrics({n: (a, s[0] if isinstance(s, tuple) else 0)
                              for n, (_, a, s) in GLYPHS.items()})
    b.setupHorizontalHeader(ascent=800, descent=-200)
    family = "RazorWings Boxes" + (" CFF" if cff else "")
    b.setupNameTable({"familyName": family, "styleName": "Regular"})
    b.setupOS2(sTypoAscender=800, usWeightClass=400, sCapHeight=700, sxHeight=500)
    b.setupPost()
    addOpenTypeFeaturesFromString(b.font, FEATURES)
    if not cff:  # bold makes x 200 units wider
        b.setupFvar([("wght", 400, 400, 700, "Weight")], [])
        b.setupGvar({"x": [TupleVariation({"wght": (0, 1, 1)}, [(0, 0), (0, 0), (200, 0), (200, 0),
                                                               (0, 0), (200, 0), (0, 0), (0, 0)])]})
    b.font.recalcTimestamp = False
    b.font["head"].created = b.font["head"].modified = 0
    out = io.BytesIO()
    b.save(out)
    return out.getvalue()


def main():
    print("/* Generated by tests/make_font.py; do not edit. */")
    print("/* clang-format off */")
    for name, cff in ("boxes", False), ("boxes_cff", True):
        data = make(cff)
        print("#ifdef __GNUC__\n__attribute__((unused))\n#endif")
        print(f"static const unsigned char {name}[{len(data)}] = {{")
        for i in range(0, len(data), 24):
            print("  " + ",".join(str(v) for v in data[i : i + 24]) + ",")
        print("};")
    print("/* clang-format on */")


if __name__ == "__main__":
    sys.exit(main())
