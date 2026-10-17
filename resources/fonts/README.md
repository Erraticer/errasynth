# resources/fonts

The fonts in this directory are **not** covered by ErraSynth's GPLv3 grant —
each stays under its own licence, and the two OFL families require their licence
text to travel with them.

**Which of them the interface actually draws with (2026-10-17).** Only the two
MiSans Latin faces. Everything on screen goes through `osui::uifont::font()` in
`Source/ui/UiFont.h`, and that is the one place the family is chosen. The other
five were compiled in when this fork was made and were never referenced by any
code — they still are, and still cost about 737 KB. Removing them is a separate
decision, because their licence texts are part of what `pack-release.sh` copies.

## What is here

| file | family / style | licence | copyright |
|---|---|---|---|
| `MiSansLatin-Regular.ttf` | MiSans Latin Regular, v4.007 | **Xiaomi's own terms** — free commercial use, embedding allowed with attribution; **not OFL**. See `MiSans-LICENSE.txt` | © 2020–2024 Beijing Xiaomi Mobile Software Co.,Ltd. |
| `MiSansLatin-Bold.ttf` | MiSans Latin Bold, v4.007 | same as above | same as above |
| `DroidSansMono.ttf` | Droid Sans Mono Regular, v1.00 build 113 | **Apache License 2.0** | Digitized data © 2007 Google Corporation; font engineered by Ascender Corporation |
| `Lato-Light.ttf` | Lato Light, v1.104 | **SIL Open Font License 1.1** | © 2010–2011 tyPoland Łukasz Dziedzic, with Reserved Font Name "Lato" |
| `Lato-Regular.ttf` | Lato Regular, v1.104 | **SIL Open Font License 1.1** | © 2010–2011 tyPoland Łukasz Dziedzic, with Reserved Font Name "Lato" |
| `Montserrat-Light.otf` | Montserrat Light, v7.200 | **SIL Open Font License 1.1** | © 2011 The Montserrat Project Authors (Julieta Ulanovsky) |
| `Montserrat-Regular.ttf` | Montserrat Regular, v7.200 | **SIL Open Font License 1.1** | © 2011 The Montserrat Project Authors (Julieta Ulanovsky) |

## MiSans Latin — where it came from and what it covers

Supplied by the project owner as `MiSans_Latin.zip` (Xiaomi's Latin-only subset,
not the full MiSans). The two files here are byte-identical to the `ttf/` copies
in that archive:

```
4bb39cf6123f77f45dc4dfd68c5d4f87  MiSansLatin-Regular.ttf
7cff5597a95c49397e572ce0357c620c  MiSansLatin-Bold.ttf
```

Two properties of this family that the code depends on, both measured rather
than assumed:

- **It uses its own weight scale.** Regular is `usWeightClass` 330 and Bold is
  630, where OpenType expects 400 and 700. JUCE asked for "MiSans Latin" + the
  bold flag looks for 700 and will not find it, which is why `UiFont.h` holds
  the two faces as `Typeface::Ptr` and hands them over directly.
- **It is Latin-only.** Zero CJK glyphs, so Chinese text falls through to
  `setPreferredFallbackFamilies()` and then the platform. It does carry the
  symbols the interface needs: `µ ° ‰ × ÷ → ≈ ± Ω π ∞ √`, plus 251 of the 400
  Latin Extended-A/B code points.

At 10 px, `LOW LOWER THRESHOLD` measures 125 px against Arial's 128 px, so the
swap does not re-flow the caption grid; its line height is 1.326 against Arial's
1.117, which is why vertical centring was checked separately.


## How the licences were established

Not from the filenames and not from memory: read out of each file's own `name`
table (`nameID 0` = copyright, `nameID 13` = licence, `nameID 14` = licence URL).
All five files carry an explicit licence string:

| file | `name[13]` says | `name[14]` |
|---|---|---|
| `DroidSansMono.ttf` | `Licensed under the Apache License, Version 2.0` | `http://www.apache.org/licenses/LICENSE-2.0` |
| `Lato-Light.ttf` | `…with Reserved Font Name "Lato". Licensed under the SIL Open Font License, Version 1.1 (http://scripts.sil.org/OFL).` | `http://scripts.sil.org/OFL` |
| `Lato-Regular.ttf` | same string as above | `http://scripts.sil.org/OFL` |
| `Montserrat-Light.otf` | `This Font Software is licensed under the SIL Open Font License, Version 1.1. This license is available with a FAQ at: http://scripts.sil.org/OFL` | `http://scripts.sil.org/OFL` |
| `Montserrat-Regular.ttf` | same string as above | `http://scripts.sil.org/OFL` |

**Where they came from.** All five are byte-identical (md5) to the same filenames
in vital's `fonts/` directory, so that is where this copy came from — vital is also
the source of the rest of `resources/`:

```
78c0de8abf66567262ee5e4e653fc11c  DroidSansMono.ttf
2fe27d9d10cdfccb1baef28a45d5ba90  Lato-Light.ttf
2d36b1a925432bae7f3c53a340868c6e  Lato-Regular.ttf
d4a8834fa8f57f0929b9f4ef89584361  Montserrat-Light.otf
ee6539921d713482b8ccd4d0d23961bb  Montserrat-Regular.ttf
```

vital ships `fonts/LICENSE`, and it is the **Apache 2.0** text — which covers
Droid Sans Mono only. The OFL text for Lato and Montserrat is missing there too,
so this gap was inherited rather than introduced.

## The licence texts are committed here

Both texts now sit next to the fonts:

| file | licence | source |
|---|---|---|
| `OFL.txt` | SIL Open Font License 1.1 (Lato, Montserrat) | <https://openfontlicense.org> |
| `Apache-2.0.txt` | Apache License 2.0 (Droid Sans Mono) | <https://www.apache.org/licenses/LICENSE-2.0.txt> |

Both are the verbatim upstream texts. The only edit is that the OFL file drops
the five leading lines of the official template — the `Copyright (c) <dates>,
<Copyright Holder> … with Reserved Font Name <…>` block is a placeholder for the
font's own author to fill in, and this file is neither Lato's nor Montserrat's
notice. Everything from "This Font Software is licensed under…" onward is
unchanged.

Both licences require the text to be distributed with the font, and the font
counts as being distributed when it is **embedded in a binary** — which is the
case here, since all five are compiled into the plugin and one of the release
formats is a single DLL:

- **OFL 1.1** (Lato, Montserrat) permits redistribution only if the licence
  accompanies the Font Software, and defines Font Software to include a font
  embedded in a binary.
- **Apache 2.0** (Droid Sans Mono) requires recipients to receive a copy of the
  licence, and any `NOTICE` file to be preserved.

So both texts have to travel with the **released binary**, not just with the
source tree. `pack-release.sh` copies them into every release folder under
`licences/`, together with the other component licences — see `NOTICE.md` at the
repo root for the full list.

Two details to keep in mind if these fonts are ever modified:

- **Lato declares a Reserved Font Name**, "Lato", in its own notice: a modified
  version may not keep that name. Montserrat's embedded notice declares no RFN,
  but the authoritative statement is upstream's `OFL.txt` — another reason to add
  it here rather than rely on the `name` table.
- The `name` table is per-file. If the font files are ever replaced, re-read the
  licence strings rather than assuming these notes still apply.

**Note for maintainers:** `CMakeLists.txt` globs `resources/fonts/*` straight into
`juce_add_binary_data`, so anything dropped into this directory is compiled into
the plugin binary (and picked up only on a re-configure). That is harmless for a
text file, but it means the filenames here are load-bearing — the BinaryData
symbol names are derived from them, so do not rename the font files.

The two licence texts above are inside that glob, so they end up in the binary
too. That is about 16 KB of text and is arguably where a font licence belongs
anyway; the copies in `licences/` of a release folder are what the recipient is
actually meant to read.

*Licence strings read out of the font `name` tables, and md5s compared, on
2026-09-29.*
