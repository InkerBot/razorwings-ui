#!/usr/bin/env python3
"""Writes src/text/unicode_data.c from the files of the Unicode Character Database.

Only needed for a new version of Unicode:

  base=https://www.unicode.org/Public/16.0.0/ucd
  curl --remote-name-all $base/{UnicodeData,Scripts,BidiMirroring,BidiBrackets}.txt \\
    $base/{IndicSyllabicCategory,IndicPositionalCategory,DerivedCoreProperties}.txt \\
    $base/{CompositionExclusions,PropertyValueAliases}.txt \\
    $base/auxiliary/GraphemeBreakProperty.txt $base/emoji/emoji-data.txt \\
    $base/extracted/DerivedBidiClass.txt $base/extracted/DerivedJoiningType.txt
  tools/rw_unicode.py <directory> src/text/unicode_data.c

The names in the lists below are those of the enums in src/text/unicode.h, in the same order.
"""

import os
import re
import sys

LAST = 0x110000
PAGE = 256

BIDI = "L R AL EN ES ET AN CS NSM BN B S WS ON LRE LRO RLE RLO PDF LRI RLI FSI PDI".split()
GCB = ("Other CR LF Control Extend ZWJ Regional_Indicator Prepend SpacingMark L V T LV LVT").split()
JOINING = "U R L D C T".split()
SYLLABIC = ("Other Bindu Visarga Avagraha Nukta Virama Pure_Killer Invisible_Stacker Vowel_Independent "
            "Vowel_Dependent Vowel Consonant_Placeholder Consonant Consonant_Dead "
            "Consonant_With_Stacker Consonant_Prefixed Consonant_Preceding_Repha "
            "Consonant_Initial_Postfixed Consonant_Succeeding_Repha Consonant_Subjoined "
            "Consonant_Medial Consonant_Final Consonant_Head_Letter Modifying_Letter Tone_Letter "
            "Tone_Mark Gemination_Mark Cantillation_Mark Register_Shifter Syllable_Modifier "
            "Consonant_Killer Non_Joiner Joiner Number_Joiner Number Brahmi_Joining_Number "
            "Reordering_Killer").split()
POSITIONAL = ("NA Right Left Visual_Order_Left Left_And_Right Top Bottom Top_And_Bottom "
              "Top_And_Right Top_And_Left Top_And_Left_And_Right Bottom_And_Right Bottom_And_Left "
              "Top_And_Bottom_And_Right Top_And_Bottom_And_Left Overstruck").split()
# Flags
PICTOGRAPH, LINKER, CONJUNCT, MARK, IGNORABLE, COMPOSED = 1, 2, 4, 8, 16, 32

# Scripts whose syllables have to be taken apart; nobody asks about those of the others.
SYLLABLES = ("Devanagari Bengali Gurmukhi Gujarati Oriya Tamil Telugu Kannada Malayalam Sinhala "
             "Khmer Myanmar Tibetan Javanese Balinese").split()

# OpenType has tags of its own for some scripts.
TAGS = {"Zyyy": "DFLT", "Zinh": "DFLT", "Zzzz": "DFLT", "Laoo": "lao ", "Yiii": "yi  ",
        "Nkoo": "nko ", "Vaii": "vai ", "Hira": "kana"}


def main():
    folder, out = sys.argv[1:]

    def lines(name):
        with open(os.path.join(folder, name), encoding="utf-8") as f:
            for line in f:
                line = line.split("#")[0].strip()
                if line:
                    yield [field.strip() for field in line.split(";")]

    def ranges(name, default, pick=lambda fields: fields[1]):
        values = [default] * LAST
        for fields in lines(name):
            value = pick(fields)
            if value is None:
                continue
            first, _, last = fields[0].partition("..")
            for c in range(int(first, 16), int(last or first, 16) + 1):
                values[c] = value
        return values

    aliases = {f[2]: f[1] for f in lines("PropertyValueAliases.txt") if f[0] == "sc"}
    script = ranges("Scripts.txt", "Unknown")
    scripts = ["Common", "Inherited", "Unknown"]
    scripts += sorted(set(script) - set(scripts))
    grapheme = ranges("GraphemeBreakProperty.txt", "Other")
    joining = ranges("DerivedJoiningType.txt", "U")
    syllabic = ranges("IndicSyllabicCategory.txt", "Other")
    positional = ranges("IndicPositionalCategory.txt", "NA")
    pictograph = ranges("emoji-data.txt", False,
                        lambda f: True if f[1] == "Extended_Pictographic" else None)
    conjunct = ranges("DerivedCoreProperties.txt", "", lambda f: f[2] if f[1] == "InCB" else None)
    ignorable = ranges("DerivedCoreProperties.txt", False,
                       lambda f: True if f[1] == "Default_Ignorable_Code_Point" else None)

    # Characters that are not assigned have a direction as well; the file says so in comments.
    bidi = ["L"] * LAST
    short = {f[2]: f[1] for f in lines("PropertyValueAliases.txt") if f[0] == "bc"}
    with open(os.path.join(folder, "DerivedBidiClass.txt"), encoding="utf-8") as f:
        for m in re.finditer(r"^# @missing: (\w+)\.\.(\w+); (\w+)", f.read(), re.M):
            bidi[int(m[1], 16) : int(m[2], 16) + 1] = [short[m[3]]] * (
                int(m[2], 16) - int(m[1], 16) + 1)
    for f in lines("DerivedBidiClass.txt"):
        first, _, last = f[0].partition("..")
        for c in range(int(first, 16), int(last or first, 16) + 1):
            bidi[c] = f[1]

    combining, category, compose, apart = [0] * LAST, ["Cn"] * LAST, [], []
    excluded = {int(f[0], 16) for f in lines("CompositionExclusions.txt")}
    start = None
    for f in lines("UnicodeData.txt"):
        c = int(f[0], 16)
        if f[1].endswith("First>"):
            start = c
            continue
        for k in range(start if start is not None else c, c + 1):
            combining[k], category[k] = int(f[3]), f[2]
        start = None
        parts = f[5].split()
        if len(parts) == 2 and not f[5].startswith("<") and c < 0x10000:
            (apart if c in excluded else compose).append((int(parts[0], 16), int(parts[1], 16), c))
    apart += [t for t in compose if combining[t[0]] or combining[t[2]]]
    compose = sorted(set(compose) - set(apart))
    composed = {t[2] for t in compose + apart}

    records, index = {}, []
    for c in range(LAST):
        flags = (PICTOGRAPH * pictograph[c] | LINKER * (conjunct[c] == "Linker")
                 | CONJUNCT * (conjunct[c] == "Consonant") | MARK * category[c].startswith("M")
                 | IGNORABLE * ignorable[c] | COMPOSED * (c in composed))
        r = (BIDI.index(bidi[c]), GCB.index(grapheme[c]), scripts.index(script[c]),
             JOINING.index(joining[c]), combining[c],
             SYLLABIC.index(syllabic[c]) if script[c] in SYLLABLES + ["Common", "Inherited"] else 0,
             POSITIONAL.index(positional[c]) if script[c] in SYLLABLES else 0, flags)
        index.append(records.setdefault(r, len(records)))

    # Pages of runs: where each run begins in its page, and what its characters are like. Pages that
    # are alike are stored once.
    pages, first, starts, kinds_of = {}, [], [], []
    for c in range(0, LAST, PAGE):
        page = tuple(index[c : c + PAGE])
        if page not in pages:
            pages[page] = len(pages)
            first.append(len(starts))
            for i, record in enumerate(page):
                if i == 0 or page[i - 1] != record:
                    starts.append(i)
                    kinds_of.append(record)
    first.append(len(starts))
    assert len(pages) <= 256
    page_of = [pages[tuple(index[c : c + PAGE])] for c in range(0, LAST, PAGE)]

    mirror = []
    kinds = {int(f[0], 16): f[2] for f in lines("BidiBrackets.txt")}
    for f in lines("BidiMirroring.txt"):
        c = int(f[0], 16)
        mirror.append((c, int(f[1], 16), {"o": 1, "c": 2}.get(kinds.get(c), 0)))

    def table(kind, name, values, fmt, per_line):
        yield "%s %s[%d] = {" % (kind, name, len(values))
        for i in range(0, len(values), per_line):
            yield "    " + " ".join(fmt(v) + "," for v in values[i : i + per_line])
        yield "};"
        yield ""

    size = 8 * len(records) + 3 * len(starts) + 2 * len(first) + len(page_of)
    size += 8 * len(mirror) + 6 * len(compose + apart) + 4 * len(scripts)
    text = ["/* Generated by tools/rw_unicode.py from Unicode 16.0; do not edit. %d bytes. */" % size,
            '#include "unicode.h"', ""]
    text += table("const rwi_char_info", "rwi_char_infos", list(records),
                  lambda r: "{%s}" % ", ".join(map(str, r)), 3)
    text += table("const uint8_t", "rwi_char_pages", page_of, str, 24)
    text += table("const uint16_t", "rwi_page_runs", first, str, 16)
    text += table("const uint8_t", "rwi_run_starts", starts, str, 20)
    text += table("const uint16_t", "rwi_run_infos", kinds_of, str, 20)
    text += table("const rwi_mirrored", "rwi_mirror_pairs", mirror,
                  lambda m: "{0x%04x, 0x%04x, %d}" % m, 4)
    text += ["const int rwi_mirror_count = %d;" % len(mirror), ""]
    # Those that are only taken apart, never put together, come last.
    text += table("const rwi_composed", "rwi_compositions", compose + sorted(apart),
                  lambda t: "{0x%04x, 0x%04x, 0x%04x}" % t, 3)
    text += ["const int rwi_composition_count = %d;" % len(compose),
             "const int rwi_decomposition_count = %d;" % len(compose + apart), ""]
    text += table("const char", "rwi_script_tags", [TAGS.get(aliases[s], aliases[s].lower())
                                                    for s in scripts],
                  lambda t: "{%s}" % ", ".join("'%s'" % c for c in t), 4)
    text = "\n".join(text).replace("rwi_script_tags[%d]" % len(scripts),
                                   "rwi_script_tags[%d][4]" % len(scripts))
    with open(out, "w", encoding="utf-8") as f:
        f.write(text)

    with open(os.path.join(os.path.dirname(out), "scripts.h"), "w", encoding="utf-8") as f:
        f.write("/* Generated by tools/rw_unicode.py from Unicode 16.0; do not edit. */\n"
                "#ifndef RWI_SCRIPTS_H\n#define RWI_SCRIPTS_H\n\ntypedef enum rwi_script {\n")
        f.write("".join("  RWI_SCRIPT_%s,\n" % s.upper() for s in scripts))
        f.write("  RWI_SCRIPT_COUNT\n} rwi_script;\n\n#endif /* RWI_SCRIPTS_H */\n")
    print("%d kinds, %d pages, %d runs, %d compositions, %d scripts, %d bytes"
          % (len(records), len(pages), len(starts), len(compose), len(scripts), size))


if __name__ == "__main__":
    main()
