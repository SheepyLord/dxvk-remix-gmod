"""Extracts the English text of the Remix menus from the C++ sources into i18n/remix.pot and merges
it into every i18n/<language>.po.

What counts as menu text:
- string literals passed to ImGui and RemixGui widgets in their label, text and tooltip positions;
- combo box entries (RemixGui::ComboWithKey initializers, "a\\0b\\0" item lists, const char* arrays);
- the descriptions of the rtx.* options that a menu binds to a widget (their xxxObject() accessor
  appears in a file that draws ImGui), shown in the option's tooltip.

Merging keeps every existing translation, adds new text with an empty msgstr (the menu shows the
English text until it is translated) and keeps text that left the sources as obsolete "#~" entries,
so nothing a translator wrote is lost.

Usage: python i18n/tools/update_strings.py [--check]
"""

from __future__ import annotations

import argparse
import bisect
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import po  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
I18N = os.path.join(ROOT, "i18n")
POT = os.path.join(I18N, "remix.pot")

# Sources that are not menu text: vendored ImGui/ImPlot and their demos.
SKIP_FILES = {"imgui.cpp", "imgui_widgets.cpp", "imgui_draw.cpp", "imgui_tables.cpp", "imgui_demo.cpp",
              "implot.cpp", "implot_items.cpp", "implot_demo.cpp", "imgui_impl_win32.cpp", "imgui_remix_exports.cpp"}

# Widgets whose first argument is a visible label.
LABEL_FUNCS = {
    "Button", "SmallButton", "Checkbox", "CheckboxFlags", "RadioButton", "Combo", "BeginCombo", "Selectable",
    "MenuItem", "BeginMenu", "CollapsingHeader", "TreeNode", "TreeNodeEx", "BeginTabItem", "TabItemButton",
    "InputText", "InputTextMultiline", "InputTextWithHint", "InputFloat", "InputFloat2", "InputFloat3",
    "InputFloat4", "InputInt", "InputInt2", "InputInt3", "InputInt4", "InputDouble", "InputScalar",
    "InputScalarN", "DragFloat", "DragFloat2", "DragFloat3", "DragFloat4", "DragFloatRange2", "DragInt",
    "DragInt2", "DragInt3", "DragInt4", "DragIntRange2", "DragScalar", "DragScalarN", "SliderFloat",
    "SliderFloat2", "SliderFloat3", "SliderFloat4", "SliderAngle", "SliderInt", "SliderInt2", "SliderInt3",
    "SliderInt4", "SliderScalar", "SliderScalarN", "VSliderFloat", "VSliderInt", "VSliderScalar", "ColorEdit3",
    "ColorEdit4", "ColorPicker3", "ColorPicker4", "ListBox", "BeginListBox", "PlotLines", "PlotHistogram",
    "Begin", "BeginPopupModal", "TableSetupColumn", "TableHeader", "TextSeparator", "SeparatorText", "Value",
    "ComboWithKey", "Separator", "TextLinkOpenURL", "Hyperlink",
}
# Widgets whose every string argument is shown (labels, previews, hints, overlay text, item lists).
ALL_ARGS_FUNCS = {"BeginCombo", "InputTextWithHint", "MenuItem", "ProgressBar", "LabelText", "Combo", "ListBox",
                  "TreeNode", "TreeNodeEx", "PlotLines", "PlotHistogram", "Selectable"}
# printf-style text: the first string is a format, the others are %s arguments shown as they are.
FORMAT_FUNCS = {"Text": 0, "TextDisabled": 0, "TextWrapped": 0, "BulletText": 0, "SetTooltip": 0, "TextColored": 1,
                "LabelText": 1, "TextCentered": 0, "TextWrappedCentered": 0, "LogText": 0}
TEXT_FUNCS = {"TextUnformatted": 0, "SetTooltipUnformatted": 0, "SetTooltipUnformattedUnwrapped": 0,
              "SetTooltipToLastWidgetOnHover": 0, "IMGUI_ADD_TOOLTIP": 1, "addTooltipAndPassthroughValue": 1,
              "AddText": None, "TextWithTooltip": None, "translateUiText": 0}
# Text kept in a variable before it is drawn: `const char* tabDescriptionText = "..."`.
TEXT_VARIABLE = re.compile(r"(?i)(text|desc|tooltip|label|title|message|hint)")
# The menus' own helpers that draw a widget: dragFloatWithWeatherOverride("Label", ...), showLegacyGui(..., "Name", "Tooltip").
HELPER_FUNC = re.compile(r"(?i)(slider|drag|checkbox|combo|color|edit|override|gui|row|label|tooltip|header|button|show|widget)")
# Prose rather than an identifier: words with spaces, or one capitalised word.
LOOKS_LIKE_TEXT = re.compile(r"\S\s+\S|^[A-Z][a-z]+[.:!?)]?$")
# Calls whose strings are IDs or data, never shown.
ID_FUNCS = {"PushID", "GetID", "BeginChild", "BeginTabBar", "OpenPopup", "BeginPopup", "BeginPopupContextItem",
            "BeginPopupContextWindow", "IsPopupOpen", "BeginTable", "SetWindowFocus", "BeginDragDropSource",
            "AcceptDragDropPayload", "SetDragDropPayload", "LoadIniSettingsFromDisk", "SaveIniSettingsToDisk",
            "ScopedCpuProfileZone", "ScopedGpuProfileZone", "PushOverrideID", "FindWindowByName", "BeginTooltipEx"}
LOG_FUNCS = {"info", "warn", "err", "debug", "trace", "Logger", "format", "throw", "DxvkError", "assert", "printf",
             "sprintf", "snprintf", "OutputDebugStringA", "ONCE", "getenv", "Once", "logWarning", "logInfo",
             "logError", "env", "Error", "fail", "strcmp", "strncmp", "find", "rfind", "compare", "starts_with",
             "ends_with", "stoi", "stof", "fopen", "open", "ifstream", "ofstream", "path", "replace"}

OPTION_MACROS = {"RTX_OPTION": 4, "RTX_OPTION_ARGS": 4, "RTX_OPTION_ENV": 5, "RTX_OPTION_FLAG": 5,
                 "RTX_OPTION_FLAG_ENV": 6, "RTX_OPTION_FULL": 6}

# Text a function returns that the menus pass through translateUiText; the extractor cannot see it.
EXTRA_MESSAGES = {
    "src/dxvk/rtx_render/rtx_model_layers.h:9": [
        "Hide inverted outline shells that can cover or darken the model.",
        "Outline textures hidden by the GMod companion for this session. Other texture categories are unchanged."],
    "src/dxvk/rtx_render/rtx_dlss.cpp:41": [  # dlssProfileToString
        "Ultra Performance", "Max Performance", "Balanced", "Max Quality", "Auto", "Full Resolution"],
}

TOKEN_RE = re.compile(r'''
  (?P<ws>\s+)
| (?P<comment>//[^\n]*|/\*.*?\*/)
| (?P<raw>(?:u8|u|U|L)?R"(?P<delim>[^()\\\s]{0,16})\((?P<rawbody>.*?)\)(?P=delim)")
| (?P<str>(?:u8|u|U|L)?"(?:[^"\\\n]|\\.)*")
| (?P<chr>(?:u8|u|U|L)?'(?:[^'\\\n]|\\.)*')
| (?P<ident>[A-Za-z_][A-Za-z0-9_]*)
| (?P<num>\.?[0-9](?:[0-9a-zA-Z_.]|'[0-9a-zA-Z]|[eEpP][+-])*)
| (?P<op>::|->|<<=|>>=|<<|>>|&&|\|\||[-+*/%&|^!=<>]=?|[{}()\[\];,.?:~\#@$\\])
''', re.S | re.X)

_C_ESC = {"n": "\n", "t": "\t", "r": "\r", "a": "\a", "b": "\b", "f": "\f", "v": "\v", "\\": "\\", '"': '"',
          "'": "'", "?": "?"}

KEYWORDS = {"if", "while", "for", "switch", "return", "sizeof", "case", "catch", "decltype", "alignof", "co_return",
            "static_assert", "defined", "else", "do"}


def decode_literal(tok: str) -> str:
    body = tok[tok.index('"') + 1:-1]
    out = []
    i = 0
    while i < len(body):
        c = body[i]
        if c != "\\":
            out.append(c)
            i += 1
            continue
        c = body[i + 1]
        if c in _C_ESC:
            out.append(_C_ESC[c])
            i += 2
        elif c == "x":
            m = re.match(r"[0-9a-fA-F]+", body[i + 2:])
            out.append(chr(int(m.group(0), 16)))
            i += 2 + len(m.group(0))
        elif c in "01234567":
            m = re.match(r"[0-7]{1,3}", body[i + 1:])
            out.append(chr(int(m.group(0), 8)))
            i += 1 + len(m.group(0))
        elif c in "uU":
            n = 4 if c == "u" else 8
            out.append(chr(int(body[i + 2:i + 2 + n], 16)))
            i += 2 + n
        else:
            out.append(c)
            i += 2
    return "".join(out)


def blank_preprocessor(text: str) -> str:
    out = []
    cont = False
    for line in text.split("\n"):
        if cont or line.lstrip().startswith("#"):
            cont = line.rstrip().endswith("\\")
            out.append("")
        else:
            out.append(line)
    return "\n".join(out)


class Tok:
    __slots__ = ("kind", "value", "line")

    def __init__(self, kind, value, line):
        self.kind, self.value, self.line = kind, value, line


def tokenize(path: str):
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        text = blank_preprocessor(f.read())
    newlines = [m.start() for m in re.finditer("\n", text)]
    toks = []
    pos = 0
    while pos < len(text):
        m = TOKEN_RE.match(text, pos)
        if not m:
            pos += 1
            continue
        kind = m.lastgroup
        if kind == "delim" or kind == "rawbody":
            kind = "raw"
        if kind not in ("ws", "comment"):
            line = bisect.bisect_right(newlines, m.start()) + 1
            if m.group("raw"):
                toks.append(Tok("str", m.group("rawbody"), line))
            elif kind == "str":
                toks.append(Tok("str", decode_literal(m.group(0)), line))
            else:
                toks.append(Tok(kind, m.group(0), line))
        pos = m.end()
    # Join adjacent literals, as the compiler does.
    joined = []
    for t in toks:
        if t.kind == "str" and joined and joined[-1].kind == "str":
            joined[-1] = Tok("str", joined[-1].value + t.value, joined[-1].line)
        else:
            joined.append(t)
    return joined


class Frame:
    __slots__ = ("kind", "callee", "qual", "arg", "context")

    def __init__(self, kind, callee, qual, context):
        self.kind, self.callee, self.qual, self.arg, self.context = kind, callee, qual, 0, context


def callee_before(toks, i):
    """Name and qualified name of the function or type right before toks[i] (an opening bracket)."""
    j = i - 1
    if j >= 0 and toks[j].value == ">":
        depth = 0
        while j >= 0:
            if toks[j].value == ">":
                depth += 1
            elif toks[j].value == ">>":
                depth += 2
            elif toks[j].value == "<":
                depth -= 1
                if depth == 0:
                    break
            elif toks[j].value in (";", "{", "}"):
                return None, None
            j -= 1
        j -= 1
    if j < 0 or toks[j].kind != "ident" or toks[j].value in KEYWORDS:
        return None, None
    name = toks[j].value
    qual = [name]
    while j >= 2 and toks[j - 1].value == "::" and toks[j - 2].kind == "ident":
        qual.insert(0, toks[j - 2].value)
        j -= 2
    return name, "::".join(qual)


def context_before(toks, i, n=14):
    words = []
    for t in toks[max(0, i - n):i]:
        if t.value in (";", "}"):
            words = []
        else:
            words.append(t.value)
    return words


class Extractor:
    def __init__(self):
        self.messages = {}      # msgid -> {"refs": [], "flags": set(), "notes": []}
        self.accessors = set()  # names X of every XObject() used where menus are drawn
        self.options = []       # (fullname, accessor name, description, ref)

    def add(self, text, ref, fmt=False, note=None):
        text = text.split("##", 1)[0] if "##" in text else text
        if not re.search(r"[A-Za-z]", text) or re.search(r"[\x00-\x08\x0b-\x1f\x7f]", text):
            return
        stripped = po._SPEC.sub("", text)
        if not re.search(r"[A-Za-z]{2}", stripped):
            return
        if text.startswith("__") or re.fullmatch(r"[_a-z][\w]*(\.[\w\[\]*]+)+", text):
            return  # an option or API key, not prose
        if text.startswith("%") and len(re.findall(r"[A-Za-z]", stripped)) <= 3:
            return  # a value format such as "%.2f km": the drawn value never matches a message
        msg = self.messages.setdefault(text, {"refs": [], "flags": set(), "notes": []})
        if ref not in msg["refs"]:
            msg["refs"].append(ref)
        if fmt:
            msg["flags"].add("c-format")
        if note and note not in msg["notes"]:
            msg["notes"].append(note)

    def scan_file(self, path, rel):
        if rel == "src/dxvk/rtx_render/rtx_numos_ui_fields.inl":
            with open(path, encoding="utf-8") as source:
                for line, row in enumerate(source, 1):
                    if row.startswith("NUMOS_UI_FIELD("):
                        texts = [decode_literal(m.group()) for m in TOKEN_RE.finditer(row) if m.lastgroup == "str"]
                        if len(texts) != 3:
                            raise ValueError(f"{rel}:{line}: expected key, label and help")
                        for text in texts[1:]:
                            self.add(text, f"{rel}:{line}")
            return
        toks = tokenize(path)
        is_ui = any(t.kind == "ident" and (t.value.startswith(("ImGui", "ImPlot", "RemixGui")) or t.value == "ImGUI")
                    for t in toks)
        if is_ui:
            for i, t in enumerate(toks):
                if t.kind == "ident" and t.value.endswith("Object") and len(t.value) > 6 \
                        and i + 2 < len(toks) and toks[i + 1].value == "(" and toks[i + 2].value == ")":
                    self.accessors.add(t.value[:-6])
        self.scan_options(toks, rel)
        if is_ui:
            self.scan_ui(toks, rel)

    def scan_options(self, toks, rel):
        i = 0
        while i < len(toks):
            t = toks[i]
            if t.kind == "ident" and t.value in OPTION_MACROS and i + 1 < len(toks) and toks[i + 1].value == "(":
                args, j = self.split_args(toks, i + 1)
                index = OPTION_MACROS[t.value]
                category = args[0][0].value if args and args[0] and args[0][0].kind == "str" else None
                if args and rel.endswith("/rtx_numos_weather.h") and "".join(t.value for t in args[0]) == "enhancedSky::weatherCategory":
                    category = "rtx.atmosphere.numos.weather"
                if category and len(args) > index and len(args[2]) == 1:
                    desc = [a for a in args[index] if a.kind == "str"]
                    if len(desc) == 1 and len(args[index]) == 1:
                        full = f"{category}.{args[2][0].value}"
                        self.options.append((full, args[2][0].value, desc[0].value, f"{rel}:{t.line}"))
                i = j
            i += 1

    @staticmethod
    def split_args(toks, open_index):
        args, cur, depth = [], [], 0
        j = open_index
        while j < len(toks):
            v = toks[j].value
            if v in ("(", "{", "["):
                depth += 1
                if depth > 1:
                    cur.append(toks[j])
            elif v in (")", "}", "]"):
                depth -= 1
                if depth == 0:
                    args.append(cur)
                    return args, j
                cur.append(toks[j])
            elif v == "," and depth == 1:
                args.append(cur)
                cur = []
            else:
                cur.append(toks[j])
            j += 1
        return args, j

    def scan_ui(self, toks, rel):
        stack = []
        for i, t in enumerate(toks):
            v = t.value
            if t.kind == "op" and v in ("(", "{", "["):
                name, qual = callee_before(toks, i) if v != "[" else (None, None)
                stack.append(Frame(v, name, qual, context_before(toks, i) if v == "{" else None))
            elif t.kind == "op" and v in (")", "}", "]"):
                if stack:
                    stack.pop()
            elif t.kind == "op" and v == "," and stack:
                stack[-1].arg += 1
            elif t.kind == "str":
                self.classify(stack, t, toks, i, rel)

    def classify(self, stack, t, toks, i, rel):
        ref = f"{rel}:{t.line}"
        text = t.value
        # "0x%" PRIx64: the text the code draws is completed by a macro, so this literal never matches it.
        if (i + 1 < len(toks) and toks[i + 1].kind == "ident" and toks[i + 1].value.startswith("PRI")) or \
                (i >= 1 and toks[i - 1].kind == "ident" and toks[i - 1].value.startswith("PRI")):
            return
        # std::string("Save##") + id: a widget label, whatever builds it.
        if "##" in text and not text.startswith("##"):
            self.add(text, ref)
            return
        if i >= 2 and toks[i - 1].value == "=" and toks[i - 2].kind == "ident" and TEXT_VARIABLE.search(toks[i - 2].value):
            self.add(text, ref)
            return
        if not stack:
            return
        top = stack[-1]
        # Combo item lists given as "a\0b\0c\0".
        if "\0" in text:
            if top.kind == "(" and top.callee in ("Combo", "ListBox"):
                for item in text.split("\0"):
                    self.add(item, ref)
            return
        if top.kind == "(":
            name = top.callee
            if name is None:
                # A parenthesised expression: look through it to the call around it.
                for f in reversed(stack[:-1]):
                    if f.kind == "(" and f.callee is not None:
                        top = f
                        name = f.callee
                        break
                    if f.kind != "(":
                        break
                if name is None:
                    return
            if rel == "src/dxvk/rtx_render/rtx_numos_ui.cpp" and name in ("setting", "color", "speedMs", "choice", "userSetting", "userChoice"):
                if top.arg == 1 or (top.arg == 2 and name in ("userSetting", "userChoice")):
                    self.add(text, ref)
                return
            if name in ID_FUNCS or name in LOG_FUNCS:
                return
            if name in FORMAT_FUNCS:
                self.add(text, ref, fmt=(top.arg == FORMAT_FUNCS[name]))
            elif name in TEXT_FUNCS:
                want = TEXT_FUNCS[name]
                if want is None or top.arg == want:
                    self.add(text, ref)
            elif name in ALL_ARGS_FUNCS:
                self.add(text, ref)
            elif name in LABEL_FUNCS:
                if top.arg == 0:
                    self.add(text, ref)
            elif top.qual and top.qual.startswith("RemixGui::"):
                self.add(text, ref)
            elif HELPER_FUNC.search(name) and LOOKS_LIKE_TEXT.search(text):
                self.add(text, ref)
            return
        if top.kind == "{":
            for f in reversed(stack):
                words = (f.context or []) + ([f.callee] if f.callee else [])
                if any(w in ("ComboWithKey", "ComboEntries") for w in words):
                    self.add(text, ref)
                    return
                if "char" in words and "[" in words and "=" in words:
                    self.add(text, ref)
                    return
                # A table of entries, such as the texture categories: {"uitextures", "UI Texture", &...}.
                if "=" in words and LOOKS_LIKE_TEXT.search(text):
                    self.add(text, ref)
                    return
                if f.kind == "(" and f.callee:
                    break

    def option_messages(self):
        for full, accessor, desc, ref in self.options:
            if accessor in self.accessors and desc.strip():
                self.add(desc, ref, note=full)
        for ref, texts in EXTRA_MESSAGES.items():
            for text in texts:
                self.add(text, ref)


def scan_sources():
    ex = Extractor()
    for base in ("src",):
        for dirpath, dirnames, filenames in os.walk(os.path.join(ROOT, base)):
            dirnames.sort()
            if "usd-plugins" in dirpath or os.sep + "_external" in dirpath:
                continue
            for fn in sorted(filenames):
                if not fn.endswith((".cpp", ".h", ".hpp", ".inl")) or fn in SKIP_FILES or fn.startswith("imstb"):
                    continue
                path = os.path.join(dirpath, fn)
                rel = os.path.relpath(path, ROOT).replace(os.sep, "/")
                ex.scan_file(path, rel)
    ex.option_messages()
    return ex


def build_pot(ex):
    entries = []
    for text, info in ex.messages.items():
        flags = sorted(info["flags"])
        entries.append(po.Entry(msgid=text, extracted=[f"option {n}" for n in info["notes"]],
                                references=info["refs"], flags=flags))

    def key(e):
        f, _, line = e.references[0].rpartition(":")
        return (f, int(line), e.msgid)
    entries.sort(key=key)
    header = po.make_header({
        "Project-Id-Version": "dxvk-remix-gmod",
        "MIME-Version": "1.0",
        "Content-Type": "text/plain; charset=UTF-8",
        "Content-Transfer-Encoding": "8bit",
    }, comments=["English text of the RTX Remix menus. Generated by i18n/tools/update_strings.py; do not edit.",
                 "Translate in i18n/<language>.po; see i18n/README.md."])
    return header, entries


def merge(po_path, pot_entries):
    header, old = po.parse(po_path)
    old_by_id = {e.msgid: e for e in old}
    merged = []
    for t in pot_entries:
        o = old_by_id.pop(t.msgid, None)
        e = po.Entry(msgid=t.msgid, extracted=list(t.extracted), references=list(t.references), flags=list(t.flags))
        if o is not None:
            e.msgstr = o.msgstr
            e.comments = list(o.comments)
            if "fuzzy" in o.flags:
                e.flags.append("fuzzy")
        merged.append(e)
    obsolete = []
    for o in old_by_id.values():
        if o.msgstr:
            obsolete.append(po.Entry(msgid=o.msgid, msgstr=o.msgstr, comments=list(o.comments), obsolete=True))
    return header, merged + obsolete


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--check", action="store_true", help="only report whether remix.pot is current (exit 1 if not)")
    ap.add_argument("--stats", action="store_true", help="print counts of extracted text")
    ap.add_argument("--new-language", metavar="CODE", help="also start i18n/CODE.po (GMod's language code, e.g. de)")
    ap.add_argument("--name", help="with --new-language: the language's name in itself, e.g. Deutsch")
    ap.add_argument("--font", default="", help="with --new-language: font in i18n/fonts for characters NVIDIA Sans lacks")
    args = ap.parse_args()

    if args.new_language:
        path = os.path.join(I18N, args.new_language + ".po")
        if os.path.exists(path) or not args.name:
            print(f"{path} exists, or --name is missing")
            return 1
        fields = {"Project-Id-Version": "dxvk-remix-gmod", "Language": args.new_language, "MIME-Version": "1.0",
                  "Content-Type": "text/plain; charset=UTF-8", "Content-Transfer-Encoding": "8bit",
                  "X-Remix-Language-Name": args.name, "X-Remix-Font": args.font}
        po.write(path, po.make_header(fields, comments=[f"{args.name} translation of the RTX Remix menus. See i18n/README.md."]), [])

    ex = scan_sources()
    header, entries = build_pot(ex)
    if args.stats:
        opts = sum(1 for e in entries if e.extracted)
        words = sum(len(e.msgid.split()) for e in entries)
        print(f"{len(entries)} messages ({opts} option descriptions), {words} words; "
              f"{len(ex.options)} options declared, {len(ex.accessors)} accessors used by menus")
    if args.check:
        tmp = POT + ".check"
        po.write(tmp, header, entries)
        with open(tmp, "rb") as a:
            new = a.read()
        os.remove(tmp)
        old = open(POT, "rb").read() if os.path.exists(POT) else b""
        if new != old:
            print("i18n/remix.pot is out of date: run python i18n/tools/update_strings.py")
            return 1
        return 0

    po.write(POT, header, entries)
    print(f"wrote {os.path.relpath(POT, ROOT)}: {len(entries)} messages")
    for fn in sorted(os.listdir(I18N)):
        if fn.endswith(".po"):
            path = os.path.join(I18N, fn)
            h, merged = merge(path, entries)
            po.write(path, h, merged)
            todo = sum(1 for e in merged if not e.obsolete and not e.msgstr)
            print(f"merged {fn}: {todo} untranslated, {sum(1 for e in merged if e.obsolete)} obsolete")
    return 0


if __name__ == "__main__":
    sys.exit(main())
