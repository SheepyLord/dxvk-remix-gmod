"""Rebuilds the CJK fonts in i18n/fonts from the full Noto Sans fonts (SIL Open Font License 1.1).

The menus draw Latin and Cyrillic with NVIDIA Sans; Chinese, Japanese and Korean need these fonts.
Each one keeps a common character set of its language (so most edits to a .po file need no new
glyphs) plus every character the translations that use it contain. The build fails with
"... have no glyph for ..." when a translation uses a character outside its font; run this then.

Needs fontTools (python -m pip install fonttools) and the source fonts, Noto Sans SC, TC, JP and KR
Regular (OTF), for example from https://github.com/notofonts/noto-cjk (Sans/SubsetOTF) or the copies
SteamVR ships in tools/steamvr_environments/game/steamtours/panorama/fonts.

Usage: python i18n/tools/subset_fonts.py [--source-dir <folder with the four fonts>]
"""

from __future__ import annotations

import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import po  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
I18N = os.path.join(ROOT, "i18n")
FONTS = os.path.join(I18N, "fonts")
STEAMVR = r"C:\Program Files (x86)\Steam\steamapps\common\SteamVR\tools\steamvr_environments\game\steamtours\panorama\fonts"

# Output font -> (source file names to look for, codec and lead/trail byte ranges of the common character set)
SOURCES = {
    "NotoSansSC": (["notosanssc-regular.otf", "NotoSansSC-Regular.otf", "NotoSansCJKsc-Regular.otf"],
                   "gb2312", (0xA1, 0xF7), [(0xA1, 0xFE)]),                       # GB 2312: 6,763 hanzi
    "NotoSansTC": (["notosanstc-regular.otf", "NotoSansTC-Regular.otf", "NotoSansCJKtc-Regular.otf"],
                   "big5", (0xA1, 0xC6), [(0x40, 0x7E), (0xA1, 0xFE)]),            # Big5 symbols and the 5,401 frequent hanzi
    "NotoSansJP": (["notosansjp-regular.otf", "NotoSansJP-Regular.otf", "NotoSansCJKjp-Regular.otf"],
                   "euc_jp", (0xA1, 0xF4), [(0xA1, 0xFE)]),                       # JIS X 0208: kana and 6,355 kanji
    "NotoSansKR": (["notosanskr-regular.otf", "NotoSansKR-Regular.otf", "NotoSansCJKkr-Regular.otf"],
                   "euc_kr", (0xA1, 0xFE), [(0xA1, 0xFE)]),                       # KS X 1001 without hanja: 2,350 hangul syllables
}


def charset(codec, lead, trails):
    chars = set(range(0x20, 0x7F))
    for a in range(lead[0], lead[1] + 1):
        for lo, hi in trails:
            for b in range(lo, hi + 1):
                try:
                    text = bytes((a, b)).decode(codec)
                except UnicodeDecodeError:
                    continue
                chars.update(ord(c) for c in text)
    return chars


def used_characters():
    """Characters of each font's languages: their translations and their names."""
    used = {}
    for fn in sorted(os.listdir(I18N)):
        if not fn.endswith(".po"):
            continue
        header, entries = po.parse(os.path.join(I18N, fn))
        fields = po.header_fields(header)
        font = fields.get("X-Remix-Font", "")
        if not font:
            continue
        chars = used.setdefault(font, set())
        chars.update(ord(c) for c in fields.get("X-Remix-Language-Name", ""))
        for e in entries:
            if not e.obsolete:
                chars.update(ord(c) for c in e.msgstr if ord(c) >= 0x20)
    return used


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--source-dir", default=STEAMVR if os.path.isdir(STEAMVR) else None,
                    help="folder holding Noto Sans SC, TC, JP and KR Regular (.otf)")
    args = ap.parse_args()
    try:
        from fontTools import subset
        from fontTools.ttLib import TTFont
    except ImportError:
        print("fontTools is missing: python -m pip install fonttools", file=sys.stderr)
        return 1
    if not args.source_dir:
        print("give --source-dir: the folder with the Noto Sans SC, TC, JP and KR fonts", file=sys.stderr)
        return 1

    used = used_characters()
    os.makedirs(FONTS, exist_ok=True)
    for name, (candidates, codec, lead, trails) in SOURCES.items():
        source = next((os.path.join(args.source_dir, c) for c in candidates
                       if os.path.exists(os.path.join(args.source_dir, c))), None)
        if source is None:
            print(f"{name}: none of {', '.join(candidates)} in {args.source_dir}", file=sys.stderr)
            return 1
        font = TTFont(source)
        cmap = font.getBestCmap()
        wanted = charset(codec, lead, trails) | {c for c in range(0x3000, 0x3040)} | {c for c in range(0xFF01, 0xFF5F)}
        if name == "NotoSansKR":
            wanted = {c for c in wanted if not (0x4E00 <= c <= 0x9FFF or 0xF900 <= c <= 0xFAFF)}
        needed = used.get(name, set())
        missing = sorted(c for c in needed if c not in cmap)
        if missing:
            print(f"warning: {os.path.basename(source)} has no glyph for "
                  + " ".join(f"U+{c:04X}" for c in missing), file=sys.stderr)
        unicodes = sorted(c for c in (wanted | needed) if c in cmap and c <= 0xFFFF)

        options = subset.Options()
        options.layout_features = []
        options.hinting = False
        options.name_IDs = ["*"]
        options.name_languages = ["*"]
        options.notdef_outline = True
        options.drop_tables += ["GSUB", "GPOS", "GDEF", "BASE", "VORG", "vhea", "vmtx", "DSIG"]
        subsetter = subset.Subsetter(options=options)
        subsetter.populate(unicodes=unicodes)
        subsetter.subset(font)
        out = os.path.join(FONTS, name + ".otf")
        font.save(out)
        print(f"{name}: {len(unicodes)} characters, {os.path.getsize(out):,} bytes from {os.path.basename(source)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
