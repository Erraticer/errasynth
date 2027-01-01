# Linux instrument source and third-party notices

These notices describe the Ubuntu pilot. The general repository NOTICE.md includes other platforms and historical components. For the exact release candidate see SOURCE.md, SOURCE_REVISION, the archive checksums and the commit named in the trial guide. Preserve the notices with copies.

The Linux instrument uses the system libcurl.so.4 for HTTPS. The library, CA bundle and Python interpreter are supplied by Ubuntu and are not bundled in the archive.

## Application and sources

- ErraSynth by Erraticer. The project provides GPLv3 and AGPLv3 texts. The paired project source includes the instrument, Bridge scripts, build inputs and modifications. The paired patched source includes the JUCE build tools and modules and the Vital source used here. The archives are named with the same ten-character revision prefix. The Git history records modification dates. No proprietary JUCE licence is claimed.
- Vital by Matt Tytel, GPLv3. The original source from the project's v0.4.21 Vital snapshot receives this revision's Vital patch. The Linux target substitutes neutral generated SVGs for unused upstream logo slots. Also see the included concurrentqueue, kissfft and JSON for Modern C++ 3.1.2 notices.
- JUCE 8.0.6 from juce-framework/JUCE revision 51a8a6d7aeae7326956d747737ccf1575e61e209 with the project patch. See the included JUCE licence and the AGPLv3 text. The SDK supplied with this JUCE revision contains the Steinberg VST3 GPLv3 option and per-file notices. VST is a trademark of Steinberg Media Technologies GmbH. No VST2 SDK is supplied.
- The two zstd notices are under licences/Source/third_party/zstd. Wasmtime 49.0.1 C API is linked statically from the unmodified [upstream Linux release](https://github.com/bytecodealliance/wasmtime/releases/tag/v49.0.1). See its Apache 2.0 text with LLVM exception and [source](https://github.com/bytecodealliance/wasmtime/tree/v49.0.1). The build fetches the release archive by pinned byte size and SHA256. There is no system Wasmtime requirement.
- See the project NOTICE sections 5–7 for Ben Tesser's GPLv3 serum2vital conversion tables, documentation credits and trademarks. This pilot excludes the Windows runtime, transcription model, ONNX Runtime, external preset collections and offline Faust compiler. The optional local control scripts run on the user's Python 3. No Python interpreter is redistributed.

## Embedded fonts

The SIL Open Font License 1.1 covers Lato Regular and Light © 2010–2011 tyPoland Łukasz Dziedzic, Lato Bold © 2011–2015 tyPoland Łukasz Dziedzic, Reserved Font Name Lato, and Montserrat Regular and Light © 2011 The Montserrat Project Authors (Julieta Ulanovsky). Droid Sans Mono digitized data © 2007 Google Corporation, engineered by Ascender Corporation, is covered by Apache License 2.0. See resources/fonts/OFL.txt and Apache-2.0.txt under licences.

## Factory modules

Six factory effects are supplied as separate executable WebAssembly files, with the DSP source, build.mjs and locked compiler input in the project source. Retain the module JSON metadata including per-function credits. The four sources color_machine, duck_shape, glitch_crush and lofi_tape explicitly declare ErraSynth as author and MIT as licence. Their MIT permission notice is included. Tidefold and tide_teeth have no such declaration. See the project grant and faust/README.md. Compiler packages are not bundled. The recorded compiler is Faust 2.89.2. The optional regeneration path uses the repository lock for @grame/faustwasm 0.18.5.

See [GRAME's library exception](https://github.com/grame-cncm/faustlibraries/blob/d501ba4fb177bc82c11b9d6c42690dfba6911b97/basics.lib) and [STK 4.3 notice](https://github.com/grame-cncm/faustlibraries/blob/d501ba4fb177bc82c11b9d6c42690dfba6911b97/licenses/stk-4.3.0.md). The reference identifies the notice texts, not a reconstruction of the compiler's entire embedded library checkout. The LGPL 2.1 text is from [SPDX](https://github.com/spdx/license-list-data/blob/v3.26.0/text/LGPL-2.1-only.txt). Also retain the notices for Julius O. Smith III © 2003–2019 as recorded in the modules. The local build uses the six checked-in outputs byte for byte.
