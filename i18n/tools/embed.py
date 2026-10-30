"""Builds the menu translations into the runtime: reads i18n/remix.pot and the i18n/<language>.po
files, checks them, and writes the C++ tables declared in src/dxvk/rtx_render/rtx_fork_i18n_data.h.

The build (src/dxvk/meson.build) runs it whenever one of its inputs changes, so an edited .po file
reaches the next build without code changes. Run by hand to check translations without building:

    python i18n/tools/embed.py --pot i18n/remix.pot --latin-font <NVIDIASansMd.ttf>
        --fonts-dir i18n/fonts --out <file.cpp> i18n/zh-CN.po ...

A translation is used when its msgstr is not empty and the entry is not marked fuzzy. Errors stop
the build: printf conversions that differ from the English of a format string, "##", characters
neither NVIDIA Sans nor the language's font (X-Remix-Font in the .po header) can draw.
Exit codes: 0 success, 1 errors in the translations, 2 bad command line.
"""

from __future__ import annotations

import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import fontcmap  # noqa: E402
import po  # noqa: E402


def c_bytes(name: str, data: bytes, static: bool) -> str:
    if not data:
        data = b"\0"
    rows = [",".join(str(b) for b in data[i:i + 40]) for i in range(0, len(data), 40)]
    body = ",\n".join(rows)
    return f"{'static ' if static else ''}const unsigned char {name}[] = {{\n{body}\n}};\n"


def c_string(text: str) -> str:
    out = []
    for b in text.encode("utf-8"):
        if 0x20 <= b < 0x7F and chr(b) not in '"\\?':
            out.append(chr(b))
        else:
            out.append(f'\\x{b:02x}""')
    return '"' + "".join(out) + '"'


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--pot", required=True)
    ap.add_argument("--latin-font", required=True, help="NVIDIA Sans, the menus' main font")
    ap.add_argument("--fonts-dir", required=True, help="folder of the fonts named by X-Remix-Font")
    ap.add_argument("--out", required=True)
    ap.add_argument("--allow-incomplete", action="store_true", help="allow English fallback in draft catalogs")
    ap.add_argument("po_files", nargs="+")
    args = ap.parse_args()

    errors = []
    warnings = []
    _, pot_entries = po.parse(args.pot)
    english = [e.msgid for e in pot_entries]
    index = {msgid: i for i, msgid in enumerate(english)}
    c_format = {e.msgid for e in pot_entries if "c-format" in e.flags}
    if len(english) > 0xFFFF:
        errors.append(f"{args.pot}: more than 65535 messages")

    latin_chars = fontcmap.characters(args.latin_font)
    font_chars = {}
    font_metrics = {}
    languages = []
    for path in args.po_files:
        header, entries = po.parse(path)
        fields = po.header_fields(header)
        code = fields.get("Language", "")
        name = fields.get("X-Remix-Language-Name", "")
        font = fields.get("X-Remix-Font", "")
        if not code or not name:
            errors.append(f"{path}: the header needs Language and X-Remix-Language-Name")
            continue
        allowed = set(latin_chars) | {0x0A, 0x09}
        if font:
            font_path = os.path.join(args.fonts_dir, font + ".otf")
            if not os.path.exists(font_path):
                errors.append(f"{path}: X-Remix-Font {font}: no file {font_path}")
                continue
            if font not in font_chars:
                font_chars[font] = fontcmap.characters(font_path)
                font_metrics[font] = fontcmap.height_per_em(font_path)
            allowed |= font_chars[font]
        for c in name:
            if ord(c) not in allowed:
                errors.append(f"{path}: X-Remix-Language-Name: no glyph for {c!r} (U+{ord(c):04X})")

        records = bytearray()
        count = 0
        seen = set()
        for e in entries:
            if e.obsolete:
                continue
            where = f"{path}:{e.line}"
            if e.msgid in seen:
                errors.append(f"{where}: duplicate msgid {e.msgid!r}")
                continue
            seen.add(e.msgid)
            if not e.msgstr.strip() or "fuzzy" in e.flags:
                if not args.allow_incomplete:
                    errors.append(f"{where}: empty or fuzzy translation for {e.msgid!r}")
                continue
            if e.msgid not in index:
                errors.append(f"{where}: not in remix.pot (run i18n/tools/update_strings.py)")
                continue
            text = e.msgstr
            specs_match = po.format_specs(text) == po.format_specs(e.msgid)
            format_safe = specs_match and not po.stray_percent(text)
            if e.msgid in c_format and not format_safe:
                errors.append(f"{where}: printf conversions {po.format_specs(text)} must match the English "
                              f"{po.format_specs(e.msgid)} (write a percent sign as %%)")
                continue
            if "##" in text:
                errors.append(f"{where}: a translation must not contain ##")
                continue
            if "\0" in text:
                errors.append(f"{where}: a translation must not contain a NUL character")
                continue
            missing = sorted({c for c in text if ord(c) not in allowed})
            if missing:
                font_note = f"NVIDIA Sans and {font}" if font else "NVIDIA Sans"
                listed = " ".join(f"{c!r} (U+{ord(c):04X})" for c in missing)
                errors.append(f"{where}: {font_note} have no glyph for {listed}"
                              + ("; see i18n/README.md to add characters to the font" if font else ""))
                continue
            i = index[e.msgid]
            records += bytes((i & 0xFF, i >> 8, 1 if format_safe else 0)) + text.encode("utf-8") + b"\0"
            count += 1
        if not args.allow_incomplete:
            for msgid in sorted(set(english) - seen):
                errors.append(f"{path}: missing translation for {msgid!r}")
        languages.append((code, name, font, bytes(records), count, path))

    for w in warnings:
        print(w, file=sys.stderr)
    if errors:
        for err in errors:
            print(f"error: {err}", file=sys.stderr)
        print(f"i18n: {len(errors)} errors in the translations; nothing was written", file=sys.stderr)
        return 1

    out = ["// Generated by i18n/tools/embed.py from i18n/remix.pot and i18n/*.po. Do not edit: edit the .po files.",
           '#include "rtx_render/rtx_fork_i18n_data.h"',
           "",
           "namespace dxvk {",
           "namespace i18n_data {",
           ""]
    english_bytes = b"".join(m.encode("utf-8") + b"\0" for m in english)
    out.append(c_bytes("kEnglish", english_bytes, static=False))
    out.append(f"const size_t kEnglishSize = {len(english_bytes)};")
    out.append(f"const uint32_t kMessageCount = {len(english)};")
    out.append("")
    for n, (code, name, font, records, count, _) in enumerate(languages):
        out.append(c_bytes(f"kRecords{n}", records, static=True))
    out.append("const Language kLanguages[] = {")
    for n, (code, name, font, records, count, _) in enumerate(languages):
        out.append(f"  {{ {c_string(code)}, {c_string(name)}, {c_string(font)}, kRecords{n}, {len(records)}, {count} }},")
    out.append("};")
    out.append(f"const size_t kLanguageCount = {len(languages)};")
    out.append("")
    out.append("const FontMetrics kFontMetrics[] = {")
    for font, h in sorted(font_metrics.items()):
        out.append(f"  {{ {c_string(font)}, {h:.6f}f }},")
    if not font_metrics:
        out.append('  { "", 1.0f },')
    out.append("};")
    out.append(f"const size_t kFontMetricsCount = {len(font_metrics)};")
    out.append(f"const float kBaseFontHeightPerEm = {fontcmap.height_per_em(args.latin_font):.6f}f;")
    out.append("")
    out.append("} // namespace i18n_data")
    out.append("} // namespace dxvk")
    out.append("")

    tmp = args.out + ".tmp"
    with open(tmp, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(out))
    os.replace(tmp, args.out)
    summary = ", ".join(f"{code} {count}/{len(english)}" for code, _, _, _, count, _ in languages)
    print(f"i18n: {len(english)} messages; translated: {summary}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
