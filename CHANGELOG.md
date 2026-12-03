# PARA/POLY-800 0.0.3 alpha

Changes since [0.0.2 alpha](https://github.com/mtzvfilm/PARA-POLY-800/tree/v0.0.2-alpha). The release covers PARA/POLY-800 and PARA/POLY-800EX.

## DAW automation and playback

- Added DAW automation for 49 parameters in PARA and 80 in EX. Includes master tuning and volume, with voice controls, the second modulator, preset gain, delay and reverb in EX.
- CLAP applies automation at the event's sample position. The panel updates when a host changes a parameter, and panel edits can be recorded by the host.
- Added CLAP latency reporting for the 32-sample DSP path. Corrected CLAP note-off and choke handling and kept notes sounding when a different MIDI note mapped to the same instrument key is released.
- Short staccato notes reach the attack stage, reused voices update filter keyboard tracking, and automating unison width through zero preserves held notes.

## Filter, chorus and EX effects

- Reworked the VCF as a behavioural model of four NJM2069-style OTA-C stages with resonance feedback and a bounded current law in each stage. The parameters follow recordings of one Poly-800, including a local refinement around cutoff 72 at high resonance.
- On the final 96 kHz comparison against that instrument, the targeted tuning lowered the 90th-percentile spectral error from 0.25 to 0.19 dB relative to the preceding OTA-C build. In one earlier high-cutoff dataset it rose from 0.29 to 0.30 dB. These measurements cover the VCF.
- Updated the chorus filtering and wet gain using measurements. The wet signal depends on the input envelope, and its delay and filters no longer replay stale audio after switching the effect back on.
- Smoothed delay and reverb control changes. Reset the reverb tank on type changes, filtered the right-hand Tape and BBD delay taps with Delay Tone, and kept the Shimmer delay line current while shimmer depth is zero.
- Corrected oscillator edge timing during pitch modulation and retriggering. Prevented inactive POLY VCF chains from adding noise and scaled noise for active unison voices.

## Stability, presets and import

- Moved buffer preparation outside the audio callback, recalculated sample-rate-dependent coefficients and cleared affected signal history when the rate changes. Added non-finite value recovery, denormal handling, and output bounds.
- JSON parsing and formatting use locale-independent numbers. Added state and file size limits, stricter input checks, and released the control lock before calling back into the panel or host.
- User bank edits update individual slots without overwriting other instances' changes. Existing banks and older project states remain readable, including sessions saved before the panel was opened. Init restores the EX preset gain and uses the same default envelope polarity as the engine.
- Added Windows AIFF and AIFF-C import alongside WAV, tightened Poly-800 MkII SysEx framing checks, improved cassette header recovery and preserved UTF-8 filenames.
- The panel highlights the selected parameter, follows the displayed order for keyboard navigation and honours reduced motion. The two plug-ins use distinct window classes. Improved WebView2 integration and packaging.

## Validation and scope

- Both macOS variants were built for Apple silicon and Intel. Audio Unit validation passed on the Apple silicon test Mac. Automated CLAP tests covered parameter counts, automation timing, state, sample-rate changes and the tested audio callback's allocation counts.
- The Windows x64 release ZIP contains CLAP and VST3 builds for both instruments. All four binaries were checked for x64 architecture, the embedded panel and the tuned VCF coefficients. Windows DAW testing remains pending. The build uses Visual Studio 2022, and the editor requires WebView2 Runtime.
- The filter models the measured behaviour of the OTA-C block at the signal level. The chorus models modulation, filtering and envelope-dependent wet gain. Chip-level details, BBD noise and clock artefacts remain outside the models.

See [installation and build instructions](docs/INSTALL.md).
