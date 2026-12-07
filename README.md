# PARA/POLY-800

**An 8-voice software synthesizer modelled on measurements of a Korg Poly-800.**

[Download 0.2 beta (macOS)](https://github.com/mtzvfilm/PARA-POLY-800/releases/tag/v0.2-beta) · [Installation](docs/INSTALL.md) · [Changelog](CHANGELOG.md)

- macOS 11 or later (Apple silicon and Intel) · AU, CLAP and VST3 (**0.2 beta**)
- Windows x64 · CLAP and VST3 (source build only from 0.0.5 onward — no prebuilt Windows binaries; 0.1 and 0.2 not built or tested on Windows)

DSP by **mtzvfilm** · ig: [mtzv_film](https://instagram.com/mtzv_film)

### 🔊 [Listen in the browser](https://mtzvfilm.github.io/PARA-POLY-800/) — 12 Korg factory sounds on PARA/POLY-800, 12 sounds from our banks on PARA/POLY-800EX, measurement charts

![PARA/POLY-800EX](docs/media/para-poly-800ex.png)

Two plugins in one package:

| plugin | what it is |
|---|---|
| **PARA/POLY-800** | the original instrument only: 8 DCO voices (4 in DOUBLE), one paraphonic VCF with its envelope, DEG1/DEG2/DEG3, MG, noise, chorus — red displays, the Poly-800's own layout |
| **PARA/POLY-800EX** | the same engine with extensions: true poly (8 VCFs, 8 voices also in DOUBLE), mono / unison with stereo width, portamento, voice spread and drift, a second MG (TRI / SQU / SAW / SINE / S&H, sync, tremolo), MG sync to the host tempo, delay and reverb |

## Hardware measurements

The DCOs, envelopes, filter, modulation, noise and chorus were calibrated from recordings of a Poly-800. From 0.1 every
stage is fitted on one set of recordings and checked on a separate holdout set that is never used for fitting, with the
unit's repeat spread (U95) as the yardstick; 55 factory programs played on the unit and on PARA agree within 0.13 dB in
level and 0.6 dB in spectrum (median).

- **DCOs** — all 8 channels: footage levels and mixing, the per-channel differences, edge timing and the large-step dips
  of the output stage, the fixed output path; harmonic levels within ~0.04 dB (median) of the unit; the level law
  within 0.1 dB at every level 4..31, levels 0..3 play the unit's VCA leak; master-clock FM noise; DCO2 phase in DOUBLE.
- **Envelopes** — attack, decay, break point, slope, sustain and release over all 32 values each, the level law,
  the timing of the unit's envelope ticks and the VCA law (stage error ~0.1 dB median).
- **VCF** — cutoff law over the whole range, resonance (incl. its behaviour at high cutoffs), keyboard tracking,
  the envelope amount and its lower limit; the paraphonic behaviour with chords (highest key, single / multi trigger).
  The VCF models the NJM2069 as four OTA-C stages with resonance feedback and a bounded current law per stage.
  The response and mild level-dependent behaviour are fitted to recordings of the Poly-800.
  The model describes the filter block at the signal level.
- **MG** — rate, delay law, smoothing and the 7 ms MG → VCF lag fitted on the unit.
- **Chorus** — rebuilt from the unit: 256-stage BBD with the measured delay and rate, an NE570-type 2:1 compander, the
  wet filters, BBD clock leak and BBD hiss. Wet level per harmonic within 0.2–0.4 dB (median) of the unit on the holdout.
- **Noise, joystick (mod wheel), pitch bend, master-clock drift.**
- Not modelled: the click at note-on and a small bump after note-off; the chorus swell in the first ~100 ms of a slow
  attack is faster than on the unit (see the [changelog](CHANGELOG.md)).

Version 0.2 exposes 49 DAW automation parameters in PARA and 80 in EX. It keeps the output under 0 dBTP with a transparent true-peak limiter and reports the release and effect tail to the host. Version 0.2 fixes the findings of an independent code audit of 0.1 (see the [changelog](CHANGELOG.md)); presets and saved projects are unchanged. Both variants include master tuning and volume. EX adds voice controls, the second modulator, preset gain, delay and reverb. CLAP applies automation at the event's sample position and reports 79 samples of latency (32 for the DCO oversampling, 47 for the true-peak limiter's look-ahead) and the current tail length.

The built-in banks contain original presets for this project. Import Poly-800 cassette backups in WAV or AIFF into user banks of 64 programs. The MkII SysEx importer reads the shared patch settings. The MkII's digital delay and EQ settings are outside this model.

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

Status: **0.2 beta** (macOS binaries; Windows builds from source, untested since 0.1).
