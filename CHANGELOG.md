# PARA/POLY-800 0.2 beta

Changes since [0.1 beta](https://github.com/mtzvfilm/PARA-POLY-800/tree/v0.1-beta): fixes from the independent audit of 0.1 beta. The instrument sound is unchanged; the EX reverb is unchanged at 48 kHz and now decays the same at other sample rates. Presets and saved projects are unchanged.

- **True-peak limiter counter overflow**: `TruePeakLimiter` counted input samples in an `int` and indexed its rings with `pos % length`. After 2^31 samples (12.4 h at 48 kHz, 47 min at 768 kHz) the signed overflow is undefined and the negative remainders wrote outside the arrays. The counter now wraps at 1056, a common multiple of every ring length, so the output is bit-identical (checked over 10 M samples, about 9700 wraps, under ASan/UBSan). Non-finite input is also zeroed inside the limiter, not only in `Core::render()`.
- **Reverb damping at high sample rates**: the tank's damping one-pole was applied per sample without scaling, so above 48 kHz the reverb was brighter and rang longer (Cloud, size 99, shimmer full, damping 0: -40 dB instead of -53 dB after 80 s at 192 kHz). Its pole is now scaled from 48 kHz; 48 kHz is unchanged, 96 and 192 kHz decay within about 2 dB of it. The tank stays bounded at full shimmer (peak below 0.96 at 48..192 kHz).
- **Tail with the chorus on**: the tail estimate allowed 0.6 s after the release, but the chorus compander and its BBD floor ring on (1.74 s to -120 dBFS at 48 kHz, 2.08 s at 768 kHz, release 0). With the chorus on the allowance is now 2.2 s.
- **Tail notifications**: the reported tail is rounded up to a quarter-octave grid, so automating delay or reverb controls notifies the host a few dozen times over a control's range instead of in every block.
- **Init in EX resets the effects**: Init restored only the Poly-800 program (and EX gain), so the delay and reverb of the previous sound (e.g. A-11's hall on a new instance) stayed on. It now also returns delay and reverb to their defaults (both off).
- **macOS editor class names**: the fallback `PARA_VERSION_ID` outside CMake was still `0_0_5`.

# PARA/POLY-800 0.1 beta

Changes since [0.0.6 alpha](https://github.com/mtzvfilm/PARA-POLY-800/tree/v0.0.6-alpha). The sound engine was recalibrated against one Korg Poly-800 (mk I) unit: every stage below was fitted on recordings of that unit and checked on a holdout set recorded separately and never used for fitting. Controls, presets, state format and the plugin interface are unchanged.

## Sound, measured on the unit

- **DCO level law**: levels 4..15 refit for both DCOs (they share the law within 0.1 dB); levels 5, 6 and 7 were 1.24 / 0.61 / 0.22 dB too quiet. Levels 0..3 now play the unit's VCA leak (53..58 dB under level 4) instead of a tone about 15..30 dB louder. Every level 4..31 is within 0.1 dB of the unit, holdout included.
- **Master clock FM noise** modelled from the unit's spectra; the DCO level law carries its measured residual.
- **DOUBLE**: the phase of DCO2 against DCO1 is drawn uniformly at each new key, as on the unit.
- **VCF**: the half keyboard-tracking offset fitted on the unit; the DEG3 control voltage of the VCF is smoothed (5 ms) as fitted on pluck curves.
- **Envelopes**: DEG DAC smoothing and note-on latency refit on the unit's envelopes.
- **Modulation (MG)**: rate refit (x1.0033), pitch and VCF smoothing refit (14 Hz), the 7 ms MG to VCF lag added, the MG held at phase 0 during its delay, delay law refit (6 ms + 84.5 ms per step).
- **Chorus**: rebuilt from the unit: 256-stage BBD with the measured delay (1.24..5.78 ms) and triangle rate, NE570-type 2:1 compressor and 1:2 expander with the detector after the wet filters, wet filters, BBD clock leak (sweeping 22..46 kHz) and BBD hiss through the last wet low-pass, gated by the expander; the unit's ungated BBD floor plays while the instrument sounds and fades 0.2 s after the last input. Wet level per harmonic within 0.2..0.4 dB (median) of the unit on both holdouts; clock leak within 0.5..2 dB, hiss within 0.5..3 dB. On factory programs with chorus the 10..16 kHz bands are within 0.4 dB (median) of the unit.
- **Factory presets check**: 55 factory programs at two notes, unit against PARA: sustain level within 0.13 dB (median), 1/3-octave spectrum within 0.6 dB (median), release times to -30 dB within 0..20 ms.

## Known differences from the unit

- The click at note-on and a small bump about 100 ms after note-off (short releases) are not modelled.
- The chorus wet signal rises faster than on the unit during the first ~100 ms of a slow attack (swell).
- Attack segments are on average 1 dB quieter.
- With the chorus on, the hiss of a very quiet DCO (level 6 or lower) and of the idle chorus is 3..12 dB lower than on the unit.

## Code

- **Chorus cost about halved**: the hiss and clock leak are generated only while the expander is open, Gaussian noise comes in Box-Muller pairs, the clock-leak amplitude is updated every 16 samples. The delayed MG to VCF wave is computed only when MG to VCF is used.
- **Audio Unit version**: the clap-wrapper AUv2 build helper read a two-part version (`0.1`) as 0.1.1; the AU now reports 0.1.0.

## Package and validation

- Includes `PARA-POLY-800-0.1.pkg` (unsigned macOS installer; ad-hoc signed universal `arm64`/`x86_64` AU, CLAP and VST3 bundles for both `PARA/POLY-800` and `PARA/POLY-800EX`).
- Checked on macOS `arm64`: `auval` passes for both Audio Units; the Steinberg VST3 Validator (extended) passes 537/537 for both; DSP-SAFETY-LAB 0.3.2 CLAP, VST3 and AU hosts pass with no real-time violations; the lab's PARA regressions pass R1, R2, R4a–c and R5, with R3 still blocked on an internal DIP counter that is not exposed. Loaded and played in Logic Pro. *Not run for this release: `x86_64` execution, the lab's performance budget (the machine was under external load), and Windows (not built or tested for 0.1).*

# PARA/POLY-800 0.0.6 alpha

Changes since [0.0.5 alpha](https://github.com/mtzvfilm/PARA-POLY-800/tree/v0.0.5-alpha). Binary installer in this release targets **macOS** (`PARA-POLY-800-0.0.6.pkg`: AU, CLAP, VST3 for Apple silicon and Intel); Windows users can compile from source (see [`docs/INSTALL.md`](docs/INSTALL.md#windows-x64)).

## Output true peak

- **Transparent true-peak limiter**: added `engine/p800_tplimit.h` after the soft-knee stage in `Core::render()`. The soft knee bounds samples at `0.94 FS`, but a saturated near-square output still overshot between samples (up to `1.02–1.085` in 8× measurement inside the buffer for the EX extreme overdrive chord). The new stage estimates every inter-sample interval with an 8× polyphase Kaiser-sinc interpolator (32 taps per phase, stereo-linked), and applies a look-ahead gain (sliding minimum, then moving average) that is never above what each sample needs, against a `0.97` (`-0.26 dBTP`) ceiling. When no limiting is needed the gain is exactly `1.0` and the output is bit-identical to the input, so the instrument's sound is unchanged. Panic, reset and invalid-sample recovery clear its state, keeping silence immediate. Reported latency grows by `47` samples (`Core::latency_samples()`), about 1 ms at 48 kHz; cost is about 10 µs per 128-sample block on Apple M5 Pro.

## Fixes

- **Delay/Reverb after reset**: `FX::reset()` initialised the on/off gates with `normalized()`, dividing the 0/1 switch by 65535, so an enabled delay or reverb restarted from `1/65535` and faded in over ~30 ms after every activation or sample-rate change. The gates now start at exactly 0 or 1.
- **Sample-rate bound in the DCO**: `Dco::setSampleRate()` accepted any finite rate above 8 kHz, so a direct call with an absurd rate sized the chorus buffer from it. It now uses the same 8–768 kHz range as the FX and falls back to 48 kHz.
- **Halfband decimator**: the even taps of the 99-tap decimator were computed as ~1e-17 instead of exactly zero, so all 99 were multiplied. They are now exact zeros and only the 50 non-zero taps run, with no modulo per tap. Renders are bit-identical (pure and EX at 44.1/48/96 kHz) and about 10 % faster.
- **State validation**: `Core::set_state()` accepted any JSON object, so `{}` or `{"foo":1}` returned success, reset the program name and slot to INIT and set Volume to 0 dB. A state now needs a `prog` object (written by every version since 0.0.1), `voice`/`fx` must be objects when present, and anything else is rejected before the instance changes. Volume is restored only when the state carries it, so older states without `vol` keep the current volume.
- **Editor callback race**: the macOS editor set and cleared `Core::js` without a lock while the host could restore state on another thread, and most panel replies read it unguarded (ThreadSanitizer reported a data race in `set_state()`). `Core::js` is now set through `set_js()` and read as a copy under its own `jsMutex`, then called outside the lock. The Windows editor still assigns `js` directly; that path is unchanged.
- **Typed parameter values (CLAP, and VST3/AU through the wrapper)**: `text_to_value` compared labels and units case-sensitively and rejected trailing spaces, so `ON`, `  off `, `-3 db` or `-3 dB  ` failed, while a stepped parameter rounded `1.5` to `2`. Text is now trimmed, labels and units match in any case, and fractional input for stepped parameters is rejected.
- **macOS Debug builds**: the plugin library forced `-O2` in every configuration, which defeated Debug and sanitizer builds. It now applies only outside Debug (the Windows `/O2` flag is unchanged).
- **Volume 0 dB mark**: the mark under the Volume slider stayed at 83.33 % after the range widened from −30…+6 dB to −96…+6 dB in 0.0.3, so it pointed at about −11 dB. It now sits at 96/102 of the slider, along the thumb's travel.
- **PARA → POLY switch**: chains 2–8 are not rendered in paraphonic mode, so switching back to polyphonic revived the signal and DEG3 state they held when POLY was last used. A chord played in POLY, then PARA, then POLY again with no key held gave a full-scale (0.94) burst. Chains that open on a layout change now start from cleared signal and envelope state; renders without layout changes are bit-identical.
- **macOS editor robustness**: closing the Presets or Settings drawer now blurs the search and name fields, since a closed drawer only slides off screen and a field left focused there would keep the host's keyboard shortcuts. The transparent-background setup uses a non-public WebKit key and is now wrapped so that, should a future macOS drop it, the editor still opens with an opaque background.
- **Start-up program**: a new instance now starts on the first preset of the first factory bank (A-11, PD WARM PARA) instead of the bare parameter defaults, in both PURE and EX, before any editor is opened, so the first note, the host's parameter values and a saved project all agree with the panel. Projects that restore a saved state are unaffected. The preset is kept in `core/default_preset.h`; configuring the plugin build fails if it no longer matches `PRESETS_NATIVE[0]`.
- **Partial presets and early states**: a preset message or a saved state without a voice or fx section now restores those sections' defaults instead of keeping what the instance held. With the A-11 start-up program, an early project (saved before voice/fx were stored) would otherwise have opened in EX with A-11's reverb. The panel always sends complete presets and is unaffected.
- **Tail reported to the host (`clap.tail`, VST3 `getTailSamples`, AU `TailTime`)**: the plugin reported no tail, so a host could stop processing or end a bounce while the release, delay or reverb was still sounding (up to several minutes with a long delay and Cloud reverb). `Core::tail_seconds()` now gives an upper bound for the current settings: the slowest DEG release, plus the delay (loop gain 0.95 × feedback per period) and reverb (tank decay per loop, pre-delay, +25 % for shimmer) down to −120 dB, plus the output latency. The host is told from the audio thread whenever the value changes. Checked against measured decay to −100 dBFS in 112 configurations at 44.1 and 96 kHz (PURE/EX, all delay and reverb types, size, damping, shimmer, release 0–31): the reported tail was never shorter, at most 95 % used (release 31: 13.5 s measured, 14.2 s reported). Heavily damped reverbs are over-estimated, up to about 5×. The reverb and delay-time formulas moved into shared functions; audio is bit-identical.

# PARA/POLY-800 0.0.5 alpha

Changes since [0.0.4 alpha](https://github.com/mtzvfilm/PARA-POLY-800/tree/v0.0.4-alpha). Prebuilt binary installers in this release target **macOS** (AU, CLAP, VST3); prebuilt Windows binaries are omitted in 0.0.5 (Windows users can build directly from source via CMake and Visual Studio 2022).

## DSP safety, gain staging and voice impulse queue

- **EX MG1 amplitude modulation (`EX B-82 TX ROTOR` 16 Hz infrasound fix)**: moved `chainAmp` (`ampMod` / `vAmp`) application after AC coupling (`C.sec` and `dipSum`) in `engine/p800_dco.h` instead of pre-multiplying unipolar MSM5232 waveforms and the `7%` pedestal (`EPS_LOW`). Reduces `< 20 Hz` energy in `EX B-82` from `0.179 FS` to `0.003–0.004 FS` across `44.1–192 kHz` while keeping `PARA` and `v_mg1amp == 0` presets bit-identical.
- **Panic (`All Sound Off`)**: routed UI `panic` in `Core::begin_block()` directly to `all_sound_off()` (instead of `all_off()` release tails), reset portamento glide state (`v.gl`, `v.gm`) in `Dco::allSoundOff()`, and cleared `outL`/`outR` in `clear_signal_state()`.
- **Active DIP queue capacity**: replaced the fixed 8-slot `Chain::dips[8]` circular buffer with a fixed-capacity 256-slot FIFO active ring buffer (`dipHead`, `dipTail`, `dipCount`), eliminating active impulse overwrites under dense high-note chords with zero RT allocations.
- **Soft-knee output gain staging**: replaced hard digital clamping (`std::clamp(±1.0f)`) in `Core::render()` with a $C^2$-smooth odd-symmetric soft-knee output stage (`0.74 FS` linear threshold, `0.94 FS` ceiling), eliminating all 350 hard-clipping cases across dense 8-voice chords / `+6 dB` EX gain and keeping true peak `<= 0 dBTP` while leaving `<= 0.74 FS` Poly-800 signals bit-identical.

## VST3 validation and wrapper ABI safety

- **VST3 sample-rate validation**: validated finite positive sample rates and block sizes in `ClapAsVst3::setupProcessing` consistently with CLAP `pl_activate()`, probing inactive activation and restoring the prior `AudioSetup` on failure. Both `PARA/POLY-800` and `PARA/POLY-800EX` pass 47/47 Steinberg VST3 Validator tests.
- **Wrapper ABI & GUI queue hardening**: added `try/catch (...)` boundaries, `core`/pre-init null guards, `std::nothrow` allocation, and bounds checks across `para_clap.cpp`, `gui_mac.mm`, `gui_win.cpp`, and `wrapasvst3.cpp`, plus bounded 256-entry Windows GUI queues with `hostParams(...)` coalescing and `PostMessageW` retry safety (Windows runtime remains source-build only, not executed on a Windows host).

# PARA/POLY-800 0.0.4 alpha

Changes since [0.0.3 alpha](https://github.com/mtzvfilm/PARA-POLY-800/tree/v0.0.3-alpha). Binary installers in this release target **macOS** (AU, CLAP, VST3); Windows x64 prebuilt binaries remain at [0.0.3 alpha](https://github.com/mtzvfilm/PARA-POLY-800/releases/tag/v0.0.3-alpha) and will receive these fixes in the next release (source builds work on both platforms).

## Audio thread, VST3 note release and preset atomicity

- Emitted `CLAP_EVENT_NOTE_END` (via a non-allocating 256-slot audio-thread ring queue with backpressure retry) when notes finish their release, are retriggered, choked, killed via MIDI CC 120, or cleared on reset/program change. Resolves VST3 `clap-wrapper` `_activeNotes` growth across long sessions.
- Replaced per-parameter atomic writes during preset switching with a lock-free triple-buffered `ControlSnapshot` (`mailbox[3]`), and separated UI updates from Host Automation (`hostValues` / `hostDirty`) and main-thread queries (`publishedValues`), preventing torn/mixed preset state on the audio thread.
- Added `Dco::allSoundOff()` and routed MIDI CC 120 (All Sound Off) to immediate voice/FX silence while keeping CC 123 (All Notes Off) releasing cleanly.
- Tracked held MIDI keys per channel (`16 x 128` bits) so releasing a note on one MIDI channel does not stop the same key held on another channel or CLAP voice.
- Fixed `Dco::setTempo()` bounds to include exactly `20` and `400` BPM (`>= 20.0 && <= 400.0`), cleared pitch bend / mod targets in `Dco::reset()`, cleared chain DEG3 state in `Dco::setProg(..., true)`, and preserved chain cutoff/resonance and DEG3 state across Unison width `0 -> >0` splits.
- Prewarped `C.rlp` safely below Nyquist at 44.1 and 48 kHz (`rlpPrewarp = P_RLPF <= 0.45 * fs ? P_RLPF : 0.35 * fs`) while preserving identical 96 kHz coefficients (`-1.14 dB @ 20 kHz`). Added sample-rate and range guards in `p800_fx.h`, plus `kbd_track = 3 -> 0` normalization for Poly-800 Mk I imports.

## Panel sync, user banks and host integration

- Preserved the initial `INIT` / `INIT PROGRAM` sound when opening a fresh plugin panel (stopped sending `"prog": null`), and changed EX `Init` to send a single atomic `{t:'init', ...}` message without recording a spurious `v_gain` automation gesture.
- Throttled host-to-UI parameter redraws (~33 ms trailing sync in `pl_process`) and cached cell HTML in `paintP()` to avoid redundant DOM writes during dense automation.
- Locked `user_presets.json` with `UserFileLock` during `ready` and new `reload_user` drawer refreshes, added cross-instance overwrite conflict detection (`hostUserConflict`), prevented optimistic panel bank mutations before disk write confirmation, and marked host state dirty with updated `stB`/`stS`/`stLed`/`stName` after slot saves.
- Added CLAP host extension `nullptr` checks and `updates & 8` host-dirty handling, rejected zero-sized `gui_set_size`, added macOS `nil` guards in `platform_mac.mm` and `<windows.h>` `NOMINMAX`/`WIN32_LEAN_AND_MEAN` guards, and versioned macOS Obj-C class names via `PARA_VERSION_ID` (`0_0_4`).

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
