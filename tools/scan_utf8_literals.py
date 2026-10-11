#!/usr/bin/env python3
"""Which string literals in the UI will come out as garbage on screen?

The editor's Chinese is written into the source as UTF-8 escape sequences, and
whether it arrives as Chinese or as a pile of latin-1 depends on which door it
went through. juce::String has two, and they disagree about what a `char` is:

    String::String (const char* t) : text (... CharPointer_ASCII (t) ...)   juce_String.cpp:306
    String& operator+= (const char* t) { appendCharPointer (CharPointer_UTF8 (t)); }   juce_String.cpp:773

The constructor decodes one byte to one codepoint, so a UTF-8 sequence becomes
mojibake, while every ASCII byte in the same literal is untouched - which is why
a user sees a line whose first half is garbage and whose second half is Chinese.

Which door a literal goes through is decided by where it sits: `"zh" + aString`
takes the constructor (`operator+ (const char*, const String&)` builds `String s (s1)`),
`aString + "zh"` takes `+=`, and a literal handed to a `const juce::String&`
parameter takes the constructor too. Reordering a `+` therefore breaks text that
used to be fine, and the debug jassert that would have caught it is compiled out
of the build that ships.

This checks the position-independent rule instead:

    a string literal carrying non-ASCII bytes must be decoded explicitly, i.e.
    named inside fromUTF8(...) or CharPointer_UTF8(...)

What it can tell you that the compiler and the tests cannot:

  * which literals are one operand move away from printing garbage - the audit
    reports the call sites, so a fix starts from a list and not from a report
    that "some Chinese is broken somewhere";
  * a literal whose \\x escape swallowed more than one byte (the greedy rule:
    "\\xe7ab" is not two bytes), which MSVC reports as a warning in a file
    nobody is looking at;
  * a literal written as raw UTF-8 bytes in the file itself, which is the same
    trap without the escapes.

Run it with no arguments, from the repository root:

    python tools/scan_utf8_literals.py

Scope: Source/ui/ only, where every string is a juce::String and the rule is
exact. The engine and Source/usermod/ layers keep their UTF-8 in std::string
(user_module_host's error messages, for instance) and those convert through
String (const std::string&) -> createFromFixedLength -> CharPointer_UTF8, which
is correct; scanning them would report 40-odd literals that are not at risk and
bury the ones that are.

Exit code is 1 when something is not decoded, 0 when the tree is clean.
"""

import sys
from pathlib import Path

DECODERS = ("fromUTF8", "CharPointer_UTF8")

# Decoded by their callee rather than at the call: makeArrow builds the button
# text with juce::String (juce::CharPointer_UTF8 (glyph)), i.e. the same
# guarantee one call earlier. This check cannot see across a call, so the site is
# listed rather than left as a false positive.
EXCEPTIONS = (("Source/ui/UserModulesPage.h", "makeArrow ("),)

SOURCES = (".h", ".hpp", ".cpp", ".cc")

DEFAULT_ROOTS = ("Source/ui",)


def literal_bytes(body):
    """The bytes a literal body stands for, or None if it holds no non-ASCII.

    Implements the greedy \\x rule and the octal escapes, so a literal like
    "\\xe7ab" is reported as out of range rather than silently accepted - that
    spelling is a bug of its own, and MSVC says so.
    """
    out = bytearray()
    i = 0
    n = len(body)

    while i < n:
        c = body[i]

        if c != "\\":
            out.extend(c.encode("utf-8", errors="surrogateescape"))
            i += 1
            continue

        i += 1
        if i >= n:
            break
        e = body[i]

        if e == "x":
            i += 1
            j = i
            while j < n and body[j] in "0123456789abcdefABCDEF":
                j += 1
            if j == i:
                return None
            value = int(body[i:j], 16)
            if value > 0xFF:
                return "range"          # greedy \x swallowed more than one byte
            out.append(value)
            i = j
        elif e in "01234567":
            j = i
            while j < n and j < i + 3 and body[j] in "01234567":
                j += 1
            out.append(int(body[i:j], 8) & 0xFF)
            i = j
        else:
            out.extend({"n": b"\n", "t": b"\t", "r": b"\r",
                        "\\": b"\\", '"': b'"', "'": b"'"}.get(e, b""))
            i += 1

    return out if any(b >= 0x80 for b in out) else None


def scan(path):
    """Yield (line, body, decoded, has_decoder_before) for risky literals."""
    text = path.read_text(encoding="utf-8", errors="surrogateescape")
    line = 1
    i = 0
    n = len(text)
    decoder_seen = False
    state = "normal"

    while i < n:
        c = text[i]

        if c == "\n":
            line += 1

        if state == "normal":
            if text.startswith("//", i):
                state = "line"
                i += 2
                continue
            if text.startswith("/*", i):
                state = "block"
                i += 2
                continue
            if c == ";":
                decoder_seen = False
                i += 1
                continue
            if c == '"':
                start_line = line
                i += 1
                body = []
                while i < n and text[i] != '"':
                    if text[i] == "\\" and i + 1 < n:
                        body.append(text[i:i + 2])
                        if text[i + 1] == "\n":
                            line += 1
                        i += 2
                        continue
                    if text[i] == "\n":
                        line += 1
                    body.append(text[i])
                    i += 1
                i += 1
                body = "".join(body)
                decoded = literal_bytes(body)
                if decoded is not None:
                    yield start_line, body, decoded, decoder_seen
                continue
            if c == "'":
                state = "char"
                i += 1
                continue
            if any(text.startswith(d, i) for d in DECODERS):
                decoder_seen = True
            i += 1
        elif state == "line":
            if c == "\n":
                state = "normal"
            i += 1
        elif state == "block":
            if text.startswith("*/", i):
                state = "normal"
                i += 2
                continue
            i += 1
        else:  # char literal
            if c == "\\":
                i += 2
                continue
            if c == "'":
                state = "normal"
            i += 1


def main(roots):
    total = 0
    bad = 0

    for root in roots:
        for path in sorted(Path(root).rglob("*")):
            if path.suffix not in SOURCES:
                continue

            lines = path.read_text(encoding="utf-8",
                                   errors="surrogateescape").splitlines()

            for line, body, decoded, seen in scan(path):
                total += 1

                source = lines[line - 1] if 0 < line <= len(lines) else ""

                if seen or any(path.as_posix().endswith(e[0]) and e[1] in source
                               for e in EXCEPTIONS):
                    continue

                bad += 1
                why = "out-of-range \\x" if decoded == "range" else "not decoded"
                print(f"{path}:{line}: {why}: \"{body[:90]}\"")

    print(f"\nliterals carrying non-ASCII: {total}")
    print(f"not explicitly decoded as UTF-8: {bad}")
    return bad


if __name__ == "__main__":
    sys.exit(1 if main(sys.argv[1:] or list(DEFAULT_ROOTS)) else 0)
