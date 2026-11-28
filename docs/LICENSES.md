# Licences

## Our code
- Engine, effects, import, panel, plugin glue: **GPL-3.0-or-later** (same as PRO8). `LICENSE` holds the full text.
  Every source file gets an `SPDX-License-Identifier: GPL-3.0-or-later` line.
- The delay / reverb in `engine/p800_fx.h` comes from PRO8 (same author, GPL-3.0): compatible.

## Third-party components (all compatible with GPL-3.0; texts in plugin/resources/THIRD_PARTY_LICENSES.txt)
| component | used for | licence |
|---|---|---|
| CLAP (free-audio) | plugin API | MIT |
| clap-wrapper (free-audio) | VST3 + AUv2 from the CLAP build | MIT |
| VST3 SDK 3.8 (Steinberg) | VST3 format (downloaded by clap-wrapper) | MIT (since 3.8) |
| AudioUnitSDK (Apple) | AUv2 on macOS | Apache-2.0 |
| DSEG font (keshikan) | segment displays | SIL OFL 1.1 (font may be embedded/bundled, not sold alone) |
| Microsoft Edge WebView2 SDK | panel on Windows (static loader) | Microsoft WebView2 SDK licence (redistribution of the loader allowed) |
The logo uses the system fonts Futura / Avenir Next (macOS) - not bundled; Windows falls back to a system sans font.

## Korg / Poly-800
- **No Korg code, ROM, firmware, manuals or factory patches** are in this folder. The engine is built from measurements
  of a real unit; the envelope stage logic is our own implementation (rates and levels as measured).
- The factory banks (A, B) are our own sounds.
- Import reads the user's own tape WAV / SysEx dumps - format support only, no data shipped.
- **Trademarks**: "Korg" and "Poly-800" are trademarks of Korg Inc. PARA/POLY-800 is not affiliated with or endorsed
  by Korg; the names are used only to describe the instrument the model is based on.
- The DEG rate values match the unit's behaviour exactly (they are what the unit does); they are written as formulas
  derived from the measured stage times, not copied tables.

## Distribution notes
- macOS: unsigned .pkg (no Apple developer account) -> users open it with right-click > Open; installed plugins carry
  no quarantine flag. Signing + notarisation needs a paid Apple developer account (optional, later).
- Windows: zip with the VST3 bundle and .clap; static MSVC runtime (no redistributable needed); WebView2 runtime is
  part of Windows 10/11.
- GPL: the release must point to the complete source (this folder / a public repository).
