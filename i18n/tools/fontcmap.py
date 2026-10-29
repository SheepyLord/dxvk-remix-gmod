"""Reads the set of characters a TrueType or OpenType font maps (its cmap table).

Standard library only, so the build can check that every translated character has a glyph.
"""

from __future__ import annotations

import struct


def _tables(data: bytes) -> dict:
    num_tables = struct.unpack_from(">H", data, 4)[0]
    tables = {}
    for i in range(num_tables):
        tag, _, offset, _ = struct.unpack_from(">4sIII", data, 12 + 16 * i)
        tables[tag] = offset
    return tables


def height_per_em(path: str) -> float:
    """(hhea ascender - hhea descender) / unitsPerEm: the line height ImGui sizes a font by, in em."""
    with open(path, "rb") as f:
        data = f.read()
    tables = _tables(data)
    units_per_em = struct.unpack_from(">H", data, tables[b"head"] + 18)[0]
    ascender, descender = struct.unpack_from(">hh", data, tables[b"hhea"] + 4)
    return (ascender - descender) / units_per_em


def characters(path: str) -> set:
    with open(path, "rb") as f:
        data = f.read()
    cmap_offset = _tables(data).get(b"cmap")
    if cmap_offset is None:
        raise ValueError(f"{path}: no cmap table")

    count = struct.unpack_from(">H", data, cmap_offset + 2)[0]
    best = None
    for i in range(count):
        platform, encoding, offset = struct.unpack_from(">HHI", data, cmap_offset + 4 + 8 * i)
        fmt = struct.unpack_from(">H", data, cmap_offset + offset)[0]
        unicode_table = (platform == 0) or (platform == 3 and encoding in (1, 10))
        if unicode_table and fmt in (4, 12):
            if best is None or fmt == 12:
                best = (fmt, cmap_offset + offset)
    if best is None:
        raise ValueError(f"{path}: no Unicode cmap subtable of format 4 or 12")

    fmt, base = best
    chars = set()
    if fmt == 4:
        seg_count = struct.unpack_from(">H", data, base + 6)[0] // 2
        ends = base + 14
        starts = ends + 2 * seg_count + 2
        deltas = starts + 2 * seg_count
        range_offsets = deltas + 2 * seg_count
        for s in range(seg_count):
            end = struct.unpack_from(">H", data, ends + 2 * s)[0]
            start = struct.unpack_from(">H", data, starts + 2 * s)[0]
            delta = struct.unpack_from(">h", data, deltas + 2 * s)[0]
            ro = struct.unpack_from(">H", data, range_offsets + 2 * s)[0]
            for c in range(start, end + 1):
                if c == 0xFFFF:
                    continue
                if ro == 0:
                    glyph = (c + delta) & 0xFFFF
                else:
                    addr = range_offsets + 2 * s + ro + 2 * (c - start)
                    glyph = struct.unpack_from(">H", data, addr)[0]
                    if glyph:
                        glyph = (glyph + delta) & 0xFFFF
                if glyph:
                    chars.add(c)
    else:
        groups = struct.unpack_from(">I", data, base + 12)[0]
        for g in range(groups):
            start, end, glyph = struct.unpack_from(">III", data, base + 16 + 12 * g)
            for c in range(start, end + 1):
                if glyph + (c - start):
                    chars.add(c)
    return chars
