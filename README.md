# PARA/POLY-800

**An 8-voice synthesizer plugin for macOS and Windows — CLAP, VST3 and AU — modelled on the Korg Poly-800.**

### ⬇ [Download PARA/POLY-800 0.0.1 alpha](https://github.com/mtzvfilm/PARA-POLY-800/releases) — macOS: CLAP + VST3 + AU in one installer · Windows: VST3 + CLAP

DSP by **mtzvfilm** · ig: [mtzv_film](https://instagram.com/mtzv_film)

### 🔊 [Listen in the browser](https://mtzvfilm.github.io/PARA-POLY-800/) — 12 Korg factory sounds on PARA/POLY-800, 12 sounds from our banks on PARA/POLY-800EX, measurement charts

![PARA/POLY-800EX](docs/media/para-poly-800ex.png)

Two plugins in one package:

| plugin | what it is |
|---|---|
| **PARA/POLY-800** | the original instrument only: 8 DCO voices (4 in DOUBLE), one paraphonic VCF with its envelope, DEG1/DEG2/DEG3, MG, noise, chorus — red displays, the Poly-800's own layout |
| **PARA/POLY-800EX** | the same engine with extensions: true poly (8 VCFs, 8 voices also in DOUBLE), mono / unison with stereo width, portamento, voice spread and drift, a second MG (TRI / SQU / SAW / SINE / S&H, sync, tremolo), MG sync to the host tempo, delay and reverb |

## Measured, not guessed

The engine was built side by side with a real Poly-800, every block calibrated on recordings of the unit:

- **DCOs** — all 8 channels: footage levels and mixing, the per-channel differences, edge timing and the large-step dips
  of the output stage, the fixed output path; harmonic levels within ~0.04 dB (median) of the unit.
- **Envelopes** — attack, decay, break point, slope, sustain and release over all 32 values each, the level law,
  the timing of the unit's envelope ticks and the VCA law (stage error ~0.1 dB median).
- **VCF** — cutoff law over the whole range, resonance (incl. its behaviour at high cutoffs), keyboard tracking,
  the envelope amount and its lower limit; the paraphonic behaviour with chords (highest key, single / multi trigger).
- **MG, noise, chorus, joystick (mod wheel), pitch bend, master-clock drift.**

The plugins contain no Korg code, firmware or factory sounds: banks A (and B in EX) are our own sounds.
Compatible with Poly-800 tape dumps (WAV) — they play as on the unit — and Poly-800 MkII SysEx dumps (the MkII's
digital delay and EQ settings are not part of the model): import them into the user banks (A..Z, 64 programs each).

## Build
- macOS: `cmake -S plugin -B plugin/build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build plugin/build`,
  installer: `plugin/make_pkg.sh`
- Windows (Visual Studio 2022, Git, internet for the SDK downloads):
  `cmake -S plugin -B plugin/build -G "Visual Studio 17 2022" -A x64 && cmake --build plugin/build --config Release`,
  zip: `powershell -ExecutionPolicy Bypass -File plugin\make_zip_win.ps1`

## Layout
`engine/` DSP (Poly-800 model, delay / reverb) · `core/` plugin core, tape / SysEx import · `ui/` panel, banks, font ·
`plugin/` CLAP entry, GUI hosts (WKWebView / WebView2), CMake, installers, third-party code · `docs/` licences

## Licence
GPL-3.0-or-later (LICENSE). Third-party components keep their licences (plugin/resources/THIRD_PARTY_LICENSES.txt).
Not affiliated with or endorsed by Korg Inc. Korg and Poly-800 are trademarks of Korg Inc.

Status: **0.0.1 alpha**.
