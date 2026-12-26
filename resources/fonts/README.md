# resources/fonts

The fonts in this directory are **not** covered by ErraSynth's GPLv3 grant —
each stays under its own licence, and the two OFL families require their licence
text to travel with them.

The application draws its interface using Lato Regular and Bold. JUCE uses
installed fallback faces for missing characters, including Chinese text.
The legacy skin ID misans resolves to Lato. The old licence file remains
as a historical reference for earlier source checkouts only.

CMakeLists.txt lists the six files explicitly. The other four faces are
referenced by Vital in src/interface/look_and_feel/fonts.cpp. See NOTICE.md
for the copyright notices shipped alongside OFL.txt and Apache-2.0.txt.

## What is here

| file | family / style | licence | copyright |
|---|---|---|---|
| `Lato-Regular.ttf` | Lato Regular, v1.104, `usWeightClass` 400 | **SIL Open Font License 1.1** | © 2010–2011 tyPoland Łukasz Dziedzic, with Reserved Font Name "Lato" |
| `Lato-Bold.ttf` | Lato Bold, `usWeightClass` 700 | **SIL Open Font License 1.1** | © 2011–2015 tyPoland Łukasz Dziedzic, with Reserved Font Name "Lato" |
| `Lato-Light.ttf` | Lato Light, v1.104 | **SIL Open Font License 1.1** | © 2010–2011 tyPoland Łukasz Dziedzic, with Reserved Font Name "Lato" |
| `DroidSansMono.ttf` | Droid Sans Mono Regular, v1.00 build 113 | **Apache License 2.0** | Digitized data © 2007 Google Corporation; font engineered by Ascender Corporation |
| `Montserrat-Light.otf` | Montserrat Light, v7.200 | **SIL Open Font License 1.1** | © 2011 The Montserrat Project Authors (Julieta Ulanovsky) |
| `Montserrat-Regular.ttf` | Montserrat Regular, v7.200 | **SIL Open Font License 1.1** | © 2011 The Montserrat Project Authors (Julieta Ulanovsky) |

## How the licences were established

Not from the filenames and not from memory: read out of each file's own `name`
table (`nameID 0` = copyright, `nameID 13` = licence, `nameID 14` = licence URL).
All six files carry an explicit licence string:

| file | `name[13]` says | `name[14]` |
|---|---|---|
| `DroidSansMono.ttf` | `Licensed under the Apache License, Version 2.0` | `http://www.apache.org/licenses/LICENSE-2.0` |
| `Lato-Light.ttf` | `…with Reserved Font Name "Lato". Licensed under the SIL Open Font License, Version 1.1 (http://scripts.sil.org/OFL).` | `http://scripts.sil.org/OFL` |
| `Lato-Regular.ttf` | same string as above | `http://scripts.sil.org/OFL` |
| Lato-Bold.ttf | SIL Open Font License 1.1, Reserved Font Name "Lato" | http://scripts.sil.org/OFL |
| `Montserrat-Light.otf` | `This Font Software is licensed under the SIL Open Font License, Version 1.1. This license is available with a FAQ at: http://scripts.sil.org/OFL` | `http://scripts.sil.org/OFL` |
| `Montserrat-Regular.ttf` | same string as above | `http://scripts.sil.org/OFL` |

**Where they came from.** The five files listed below are byte-identical (md5) to the same filenames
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
case here, since all six are compiled into the plugin and one of the release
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

**Build inputs.** The explicit resource list includes OFL.txt and Apache-2.0.txt
alongside the six fonts. Keep filenames stable because they determine generated
BinaryData symbol names. The two packers also copy the texts into licences/ with
NOTICE.md. Do not reintroduce a directory glob that could include local files.
