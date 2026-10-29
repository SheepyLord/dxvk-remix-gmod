"""Reads and writes the gettext PO files of the Remix menu translations.

Only the subset of the PO format the i18n folder uses: msgid/msgstr pairs, the four comment kinds
(translator "# ", extracted "#.", reference "#:", flags "#,") and obsolete entries ("#~").
Standard library only, because the build runs it.
"""

from __future__ import annotations

import dataclasses
import re

_ESCAPES = {"n": "\n", "t": "\t", "r": "\r", "a": "\a", "b": "\b", "f": "\f", "v": "\v", "\\": "\\", '"': '"', "'": "'", "?": "?"}
_NAMED = {"\\": "\\\\", '"': '\\"', "\n": "\\n", "\t": "\\t", "\r": "\\r", "\a": "\\a", "\b": "\\b", "\f": "\\f",
          "\v": "\\v"}


class PoError(Exception):
    pass


@dataclasses.dataclass
class Entry:
    msgid: str
    msgstr: str = ""
    comments: list = dataclasses.field(default_factory=list)    # "# " translator comments
    extracted: list = dataclasses.field(default_factory=list)   # "#." notes from the extractor
    references: list = dataclasses.field(default_factory=list)  # "#:" source locations
    flags: list = dataclasses.field(default_factory=list)       # "#," flags such as c-format, fuzzy
    obsolete: bool = False
    line: int = 0


def unescape(body: str, path: str, line: int) -> str:
    out = []
    i = 0
    while i < len(body):
        c = body[i]
        if c != "\\":
            out.append(c)
            i += 1
            continue
        i += 1
        if i >= len(body):
            raise PoError(f"{path}:{line}: string ends with a backslash")
        c = body[i]
        if c in _ESCAPES:
            out.append(_ESCAPES[c])
            i += 1
        elif c == "x":
            m = re.match(r"[0-9a-fA-F]{1,2}", body[i + 1:])
            if not m:
                raise PoError(f"{path}:{line}: bad \\x escape")
            out.append(chr(int(m.group(0), 16)))
            i += 1 + len(m.group(0))
        elif c in "01234567":
            m = re.match(r"[0-7]{1,3}", body[i:])
            out.append(chr(int(m.group(0), 8)))
            i += len(m.group(0))
        else:
            raise PoError(f"{path}:{line}: unknown escape \\{c}")
    return "".join(out)


def escape(text: str) -> str:
    out = []
    for c in text:
        if c in _NAMED:
            out.append(_NAMED[c])
        elif ord(c) < 0x20 or ord(c) == 0x7f:
            out.append("\\%03o" % ord(c))
        else:
            out.append(c)
    return "".join(out)


def parse(path: str):
    """Returns (header, entries). The header is the entry with the empty msgid, or None."""
    with open(path, "r", encoding="utf-8-sig", newline="") as f:
        lines = [line[:-1] if line.endswith("\r") else line for line in f.read().split("\n")]

    header = None
    entries = []
    cur = None          # Entry being built
    field = None        # "msgid" or "msgstr" while reading continuation lines
    parts = {}

    def finish():
        nonlocal cur, field, parts, header
        if cur is None:
            return
        if "msgid" not in parts or "msgstr" not in parts:
            raise PoError(f"{path}:{cur.line}: entry without msgid and msgstr")
        cur.msgid = "".join(parts["msgid"])
        cur.msgstr = "".join(parts["msgstr"])
        if cur.msgid == "" and not cur.obsolete:
            header = cur
        else:
            entries.append(cur)
        cur, field, parts = None, None, {}

    for n, raw in enumerate(lines, 1):
        line = raw.strip()
        obsolete = False
        if line.startswith("#~"):
            obsolete = True
            line = line[2:].strip()
            if not line:
                continue
        if not line:
            finish()
            continue
        if line.startswith("#") and not obsolete:
            if cur is not None and "msgid" in parts:
                finish()
            if cur is None:
                cur = Entry(msgid="", line=n)
            kind, text = line[:2], line[2:].strip()
            if kind == "#.":
                cur.extracted.append(text)
            elif kind == "#:":
                cur.references.extend(text.split())
            elif kind == "#,":
                cur.flags.extend(f.strip() for f in text.split(",") if f.strip())
            elif kind == "#|":
                pass  # previous msgid of a fuzzy entry: not kept
            else:
                cur.comments.append(line[1:].strip())
            continue
        m = re.match(r'^(msgctxt|msgid_plural|msgid|msgstr(?:\[\d+\])?)\s+"(.*)"$', line)
        if m:
            key, body = m.group(1), m.group(2)
            if key in ("msgctxt", "msgid_plural") or key.startswith("msgstr["):
                raise PoError(f"{path}:{n}: {key} is not supported (no contexts or plurals)")
            if key == "msgid":
                if cur is not None and "msgid" in parts:
                    finish()
                if cur is None:
                    cur = Entry(msgid="", line=n)
                cur.line = n
                cur.obsolete = obsolete
            elif cur is None or "msgid" not in parts:
                raise PoError(f"{path}:{n}: msgstr without msgid")
            field = key
            parts[field] = [unescape(body, path, n)]
            continue
        m = re.match(r'^"(.*)"$', line)
        if m and field is not None:
            parts[field].append(unescape(m.group(1), path, n))
            continue
        raise PoError(f"{path}:{n}: cannot read this line: {raw!r}")
    finish()
    return header, entries


def header_fields(header) -> dict:
    fields = {}
    if header is not None:
        for line in header.msgstr.split("\n"):
            if ":" in line:
                k, v = line.split(":", 1)
                fields[k.strip()] = v.strip()
    return fields


def make_header(fields: dict, comments=()) -> Entry:
    return Entry(msgid="", msgstr="".join(f"{k}: {v}\n" for k, v in fields.items()), comments=list(comments))


def _string_lines(key: str, text: str, prefix: str) -> list:
    pieces = re.findall(r"[^\n]*\n|[^\n]+", text)
    if len(pieces) <= 1:
        return [f'{prefix}{key} "{escape(text)}"']
    return [f'{prefix}{key} ""'] + [f'{prefix}"{escape(p)}"' for p in pieces]


def format_entry(e: Entry) -> str:
    out = []
    for c in e.comments:
        out.append(f"# {c}".rstrip())
    for c in e.extracted:
        out.append(f"#. {c}")
    if e.references:
        out.append("#: " + " ".join(e.references))
    if e.flags:
        out.append("#, " + ", ".join(e.flags))
    prefix = "#~ " if e.obsolete else ""
    out += _string_lines("msgid", e.msgid, prefix)
    out += _string_lines("msgstr", e.msgstr, prefix)
    return "\n".join(out) + "\n"


def write(path: str, header, entries) -> None:
    blocks = []
    if header is not None:
        blocks.append(format_entry(header))
    blocks += [format_entry(e) for e in entries]
    with open(path, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(blocks))


_SPEC = re.compile(r"%(?:%|[-+ #0]*(?:\*|\d+)?(?:\.(?:\*|\d*))?(?:hh|h|ll|l|L|z|j|t|I64|I32|I)?[diouxXeEfFgGaAcspn])")


def format_specs(text: str) -> list:
    """The printf conversions of text in order, without the %% escapes."""
    return [m.group(0) for m in _SPEC.finditer(text) if m.group(0) != "%%"]


def stray_percent(text: str) -> bool:
    """True when text has a % that is neither %% nor a complete conversion."""
    return "%" in _SPEC.sub("", text)
