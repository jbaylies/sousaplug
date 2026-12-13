# T-005 Handoff — IGNITION YUP processor, chord allocator, editor shell, CMake/CTest

- **Branch:** `dsp/T-005-ignition-processor` (worktree `wt-dsp`), based on `main` @ `6098d57`
- **YUP:** pinned `7f4d751`. Every YUP call was checked against the real headers in `/Users/jbaylies/Documents/yup/modules` at that commit.
- **Not done on this Mac (per instructions):** no CMake configure/build of YUP or the plugin. See §6 for what *was* verified instead.

## 1. Summary

| Area | Result |
|---|---|
| Processor | `IgnitionProcessor : yup::AudioProcessor`. 16 locked params (HostID 1–16, explicit string IDs, ranges, skews, units, value↔text, HostID 16 `withBypass(true)`). Stereo main in/out (mono/mono also accepted) and one MIDI input bus |
| Automation | Sample-accurate. The host block is split at every `context.params` and MIDI offset. **Output is bit-identical for host blocks 1/7/16/64/333/4096** with 22 automation and MIDI events (E4) |
| Chord allocator | MIDI held notes and Root+Scale/Octave/Spread across 1–24 voices. No allocation, no locks. **Reproduces the `ignition.models.json` voicing exactly** (E2) |
| State | `DataTree` `"IgnitionState"`, `version = 1`. Restored by string ID; missing or unreadable values fall back to the default |
| Telemetry | One `IgnitionTelemetryFrame` every 256 samples into `LockFreeTelemetryRing<…, 64>`, plus a `MeteringSnapshot`. Cadence holds and there are no gaps (E8) |
| Bypass / Mix / Mode | Bypass is a 10 ms crossfade and is bit-exact dry once complete. Mix 0 % is bit-exact dry. Mode change is a 20 ms wet crossfade (10 ms out, switch, 10 ms in). Neither fade adds a step larger than the steady signal has (E5, E6) |
| Editor | `IgnitionEditor : yup::AudioProcessorEditor` hosts a `yup::YuiView`. Design size 960×600, scaled uniformly with aspect preserved. Models: `params` (`AudioParameterBindingProvider`) and `telemetry` (custom `BindingProvider`, drained at 60 Hz). Falls back cleanly when the T-004 files are absent |
| CMake | `yup_audio_plugin()` with the exact format flags from the task card. `yup_add_yui_resources` is guarded. `SOUSA_PLUGIN_IGNITION` now defaults to ON |
| CTest | `ignition_validation`, `ignition_bank_validation`, and new `ignition_engine_validation`. They are pure C++ with no YUP. They can also be configured on their own with `cmake -S tests` |
| Real-time safety | **0 heap allocations** across 10.1 s (0.97 M samples at 96 kHz) of random-length blocks with random automation, MIDI and hostile input (E10, counted with a global `operator new` hook). **0 non-finite outputs** (E9) |
| Tests | **277/277** (T1–T8) · **82/82** (T10–T14) · **116/116** (E1–E11). The engine and bank harnesses also pass on the **scalar `simd4` fallback** (the MSVC path), emulated on clang (§6) |

## 2. Files

| Path | What |
|---|---|
| `plugins/ignition/dsp/ignition_params.h` | **New.** The parameter contract table used by both processor and tests. Covers IDs, HostIDs, ranges, defaults, skew centres, units, groups and choice names. Text formatting follows the UI spec (Hz 1 dp below 1 k, dB tenths, % whole, μ 3 dp) and parsing accepts `1.2k`, `-6 dB`, `50%`, `Min7` and `MIDI` |
| `plugins/ignition/dsp/ignition_chord_allocator.h` | **New.** `HeldNotes`, `buildRecipePool`, `buildHeldPool`, `allocateVoices`, and `FocusVoiceSelector` |
| `plugins/ignition/dsp/ignition_engine.h` | **New.** The whole per-instance chain with no framework dependency: bank → Color → Output → mode fade → Mix → bypass fade. Also covers MIDI handling, focus selection and metering |
| `plugins/ignition/source/IgnitionProcessor.{h,cpp}` | **New.** A thin YUP adaptor: parameters, buses, block splitting, state, `createPluginProcessor()` |
| `plugins/ignition/source/IgnitionEditor.{h,cpp}` | **New.** `YuiView` shell, models, 60 Hz drain timer, uniform scaling, fallback |
| `plugins/ignition/source/IgnitionTelemetryModel.{h,cpp}` | **New.** The read-only `telemetry` `BindingProvider`. Names match the fixture 1:1, and each tick notifies only the values that changed |
| `plugins/ignition/source/ignition_telemetry_consumer.h` | **New, no YUP dependency.** Implements the UI spec's "Consumer and event lifetime" rules: 63-pop bound, peak max, OR of event masks, valid-slot masking, history with breaks, event ages, 250 ms liveness |
| `plugins/ignition/CMakeLists.txt` | **Rewritten** (§5) |
| `CMakeLists.txt` | `SOUSA_PLUGIN_IGNITION` now defaults to ON |
| `tests/CMakeLists.txt` | **Rewritten** (§5) |
| `tests/dsp/ignition_engine_validation.cpp` | **New.** E1–E11 |

The DSP core (`quintic_lienard.h`, `ignition_voice_bank.h`, `adaa_shaper.h`, `simd4.h`, `ignition_telemetry.h`) is **unchanged**.

## 3. Design decisions (please review)

### 3.1 Parameter value convention
Parameters store the **display values** that the UI spec and `ignition.models.json` use. That means Hz, dB, **percent 0–100** (hysteresis, quench, color, mix), μ, integer counts, zero-based choice indices, and bypass 0/1. `IgnitionEngine` divides percentages by 100 once, at the DSP boundary. This matches YUP's `ParameterUnit::Percent` ("0–100%"). It also means `AudioParameterBindingProvider` (which exposes real values) lines up 1:1 with the fixture, with no conversion in `.yui`.

The two skewed ranges use yup's power-skew convention (`NormalisableRange` / YUI Slider `skew`), with the geometric mean at mid-travel:
- `freq`: 20–16000 Hz, **skew 0.2053** (565.7 Hz at mid-travel)
- `bloom`: 0.005–0.2, **skew 0.3481** (0.0316 at mid-travel)

Codex: use those `skew` values on the two sliders so they track the host's normalised mapping.

### 3.2 Chord allocator
- **Pool, then fill from the bottom.** Root+Scale builds the scale degrees from `root` in `Base Octave`, repeated over `Spread` octaves. The convention is **C4 = MIDI 60**, so octave 2 starts on C2 = 65.41 Hz. Example: C Min7, octave 2, spread 2 → C2 E♭2 G2 B♭2 C3 E♭3 G3 B♭3. Six voices take the first six, which **exactly matches the fixture**.
- **Scales** (in `chord_scale` order): Maj {0,4,7}, Min {0,3,7}, Maj7 {0,4,7,11}, Min7 {0,3,7,10}, Major (Ionian), Minor (natural), Pentatonic (major), Chromatic.
- **More voices than pool notes.** Voice v gets `pool[v mod P]` on layer `v / P`. Layers above the first are detuned +3, −3, +6, −6 … cents, so doubled voices beat gently instead of summing identical copies. Slot order is stable when retuning (UI spec requirement).
- **Range.** Notes are folded by whole octaves into [20 Hz, min(16 kHz, 0.45 fs)]. Folding keeps the pitch class; clamping would stack voices on one pitch. Example: C0 (16.35 Hz) becomes C1.
- **MIDI held notes.** The pool is the held keys, ascending and deduplicated across channels; a key held on two channels needs two note-offs.
  - **Spread does not apply under MIDI, and neither do Root, Scale or Octave.** This answers the UI spec's "Confirm Spread applicability with DSP": dim all four, as the spec already says.
  - **Releasing every key keeps the last chord latched.** A resonator has no gate; silence comes from the input.
  - Before the first note arrives, the Root+Scale recipe stands in, so a fresh instance rings.
  - CC 120/123 clear the held set but keep the latched chord.
  - Sustain pedal is not handled yet (possible follow-up).
- **Focus voice** (`telemetry.focusVoice`):
  - Single mode: always voice 0 (L).
  - Chord mode: a voice takes focus once it has been the strongest, by more than 1.5× the current focus radius and above −60 dB, for 200 ms.
  - It is evaluated **exactly at 256-sample frame boundaries**, so a frame never mixes two voices' trace samples. In E8 it switched exactly once, to the driven voice.

### 3.3 Engine chain and timing
- **Control grid.** A 16-sample grid counted in absolute samples, aligned with the bank's own grid. Color, Output and Mix use one-pole 20 ms targets per sub-block with linear per-sample ramps. The Color *shape* updates at sub-block boundaries, as `AsymTanhADAA` requires.
- **Mode change.** The wet path fades out over 10 ms. The bank switches at silence (it re-routes every lane from rest), then the wet path fades back in over 10 ms. Dry is untouched.
- **Bypass.** Bypass is a 10 ms crossfade to dry. Once it is fully bypassed, DSP is **skipped**: no CPU, no telemetry frames, so the GUI shows "No data" after 250 ms. On release the bank and Color restart from rest and fade in.
  - Both paths work: host bypass (`processBlockBypassed()`) and the `bypass` parameter read inside `processBlock` (for hosts that automate it instead).
  - MIDI tracking continues while bypassed.
- **Metering.** `MeteringSnapshot` peaks are merged with a lock-free CAS max on the audio thread. The GUI reads them with `exchange(0)`, so each read is "peak since the last read". `activeVoiceOrModeCount` = 2 in Single mode, `voices` in Chord mode, 0 while suspended. This matches the fixture's 6.
- **Tail.** `getTailSamples()` returns `infiniteTailSamples`, because a latched voice keeps singing with silent input (bistable core).
- **NaN handling.** Non-finite *wet* samples are zeroed. A fully bypassed engine is a bit-exact pass-through, so a NaN the host sends in comes back out unchanged. I made that deliberate, and E9 accounts for it.

### 3.4 State
- Format: `DataTree("IgnitionState")` with `version = 1` plus one property per string ID.
- On load:
  - The tree type must match and `version ≥ 1`; otherwise the load returns `Result::fail`.
  - Newer versions are loaded by ID. IDs are permanent, so every known parameter restores and unknown ones are ignored.
  - Numbers, booleans and numeric strings are accepted, which covers the XML round trip. Missing or unreadable values reset to the default.
  - After all values are set, the processor calls `updateHostDisplay(withParameterValuesChanged)`.
- Not stored: editor size and the Display menu preferences (see §7).

### 3.5 Telemetry model (`telemetry.*`)
- **Raw fields, exactly the fixture names.** These are `sequence`, `sampleRate`, `rho`, `quench`, `quenchSaddleNode`, `inputPeak`, `outputPeak`, `mode`, `numVoices`, `focusVoice`, `latchedMask`, `aboveThresholdMask`, `ignitionEventMask`, `releaseEventMask`, `traceX[32]`, `traceY[32]`, `voiceRadius[24]`, `voiceFreqHz[24]` and `voiceState[24]`. The `MeteringSnapshot` projections are `inputPeakL/R`, `outputPeakL/R` and `activeVoiceOrModeCount`.
  - Masks and `sequence` are widened to exact numbers. `reserved` is omitted.
  - Peaks are max-accumulated and event masks OR-accumulated per presentation, and restricted to valid slots. They are presented once, not replayed on the next tick.
- **Derived extras** (optional; add them to the fixture if you bind them):
  - `live` (boolean): false after 250 ms without frames.
  - `latchCount`.
  - `historyCount` plus `historyX`, `historyY`, `historyAge`, `historyBreak` [256 each]: the last 80 ms, with the newest 32 intact and up to 224 older points evenly sampled, oldest first. `historyBreak[i]=1` means "do not join i−1→i": the points are not adjacent in the stream, or ≥ 0.25 units apart. Decimated points are never joined.
  - `ignitionAge[24]`, `releaseAge[24]`: seconds since the last event, capped at 1 s. These drive the 160 ms fades without replaying events.
- **When history is cleared:**
  - History breaks on sequence gaps, sample-rate changes and focus changes.
  - A mode change clears both the history and the event state.
  - Queued frames are discarded when the editor opens.

## 4. YUP API subtleties found (verified against `7f4d751` headers)

1. **`DBG` does not exist; use `YUP_DBG`.** The YUI docs' `DBG(...)` examples are stale. The syntax check caught this in my editor code.
2. **`AudioParameterBindingProvider` exposes *every* parameter as `number`, including bypass (0/1).** `ignition.models.json` has `"bypass": false` (a boolean). **Codex, please change it to `0`**, or the fixture's types will not match what the editor provides. Bind with `params.bypass >= 0.5`. Writes to it from the UI become host gestures as usual.
3. **No min/max editor size API.** `AudioProcessorEditor` only offers `isResizable`, aspect ratio and `getConstrainedSize`, so the 960×600 minimum and 1920×1200 maximum cannot be enforced through it. The editor lays the document out once at 960×600 and scales it with `Component::setTransform` (uniform, centred, scale ≥ 0.25). Hosts can make the window smaller than 960×600; the UI then scales down rather than reflowing.
4. **`YuiView` paints nothing and is not opaque.** The editor paints the letterbox background itself.
5. **Bypass contract.** With a `withBypass(true)` parameter, wrappers call `processBlockBypassed()`, whose default is a pass-through. I override it to provide the crossfade, and `processBlock` also honours the parameter.
6. **Automation contract.** Before `processBlock`, every parameter already holds its **last** value for the block, and `context.params` lists each change with its offset. The processor therefore reads `getValue()` only for parameters *without* events in the block. Automated parameters move at their offsets, starting from the engine's previous value.
7. **MIDI.** MIDI is parsed from raw `MidiMessageMetadata::data` bytes. This avoids building a `MidiMessage`, which owns storage, on the audio thread.
8. **`yup_add_yui_resources` path rules.**
   - Every file must be under `BASE_DIR`. I root it at the **repository**, so the embedded keys are repo-relative and the main path is `plugins/ignition/ui/ignition.yui`.
   - Resource imports are resolved relative to the main file's folder, and `..` is collapsed. **Codex: import the shared files as `"../../../libs/sousa_ui/yui/controls.yui"`** (from `plugins/ignition/ui/`).
   - Nested imports inside `controls.yui` (for example, of `tokens.yui`) should be checked with `-DSOUSA_IGNITION_UI_VERIFY=ON`. That option runs `yup_yui_tool verify --embedded` exactly as the binary loads the files.
   - Shaders are embedded as compiled `<path>.ysl`; the GLSL source is not embedded. The shipped binary needs no transpiler.
9. **`yup_audio_plugin(MODULES …)` accepts the OBJECT library** that `yup_add_yui_resources` creates. YUP's own tests do the same.
10. **YUP defaults `PLUGIN_COPY_AFTER_BUILD` to ON for VST3 and AU.** I pass `${SOUSA_COPY_AFTER_BUILD}` (OFF by default) so builds do not write into system plugin folders unless asked.

## 5. CMake / CTest

### `plugins/ignition/CMakeLists.txt`
- **UI resources.** `yup_add_yui_resources(sousa_ignition_ui BASE_DIR <repo> NAMESPACE sousa …)`.
  - **Required files:** `plugins/ignition/ui/ignition.yui`, `libs/sousa_ui/yui/tokens.yui`, `libs/sousa_ui/yui/controls.yui`.
  - **Globbed (`CONFIGURE_DEPENDS`):** all `.yui` under `plugins/ignition/ui/` and `libs/sousa_ui/yui/`; all `.frag` under `plugins/ignition/ui/` (so both `shaders/phase_space.frag` and the spec's `fx/orbit.frag` work); png/jpg/svg/glb assets, excluding `previews/`.
  - **If any required file is missing:** a configure WARNING lists it, and the plugin builds with the fallback editor (`SOUSA_IGNITION_HAS_EMBEDDED_UI=0`).
- **Options:**
  - `SOUSA_IGNITION_EMBED_UI` (ON).
  - `SOUSA_IGNITION_UI_VERIFY` (OFF). Builds the host `yup_yui_tool` and verifies each `.yui` against the `<name>.models.json` beside it.
  - `SOUSA_IGNITION_UI_HOT_RELOAD` (OFF). Loads the files from the source tree and watches them. It adds the `glslang` and `spirv_cross` modules for runtime GLSL; use it for development only.
- **Plugin target:** `yup_audio_plugin(TARGET_NAME ignition …)` with:
  - VST3 `${SOUSA_BUILD_VST3}`, AU `${SOUSA_BUILD_AU}`, Standalone `${SOUSA_BUILD_STANDALONE}`.
  - CLAP, AUv3, LV2 and AAX all OFF. `PLUGIN_IS_SYNTH OFF`.
  - Vendor "Sousaplug", ID `com.sousaplug.ignition`, AU `Susa`/`Ignt`, VST3 category `Fx`.
  - Modules: `yup_gui`, `yup_gui_theme`, `yup_gui_widgets`, `yup_gui_markup`, `yup_audio_processors`, `yup_audio_gui`, plus the UI resource library.
- **Plugin core:** `ignition_shared` links `sousa::dsp` and `sousa::params`.

### `tests/CMakeLists.txt`
- **Default tests** (label `functional`, about 10 s at `-O2`):
  - `ignition_validation`: T1–T8 (277 checks)
  - `ignition_bank_validation`: T10–T14 (82 checks)
  - `ignition_engine_validation`: E1–E11 (116 checks)
- **Benchmarks.** The CPU sections T9 and T15 are registered only with `-DSOUSA_DSP_BENCHMARKS=ON` (label `benchmark`, `RUN_SERIAL`).
- **Compiler flags.** MSVC gets `/W4 /permissive- /Zc:__cplusplus /fp:precise _USE_MATH_DEFINES`; other compilers get `-Wall -Wextra`.
- **No YUP needed.** `cmake -S tests -B build/dsp-tests` configures only these harnesses (it pulls in `libs/sousa_params` and `libs/sousa_dsp`), so the DSP tests can run without configuring YUP.

## 6. Verification performed on this Mac

**1. Standalone harnesses** (Apple clang, `-std=c++20 -O2 -Wall -Wextra -Wshadow`, 0 warnings):

```
/tmp/ignition_validation T1 T2 T3 T3b T4 T5 T6 T7 T8   277 / 277   (9.0 s)
/tmp/ignition_bank_validation T10 T11 T12 T13 T14      82 / 82     (0.4 s)
/tmp/ignition_engine_validation                        116 / 116   (0.08 s)
```

Key E-results:
- **E4:** blocks 1, 7, 16, 64, 333 and 4096 each show 0 samples differing from the 512-sample reference.
- **E5:** bypass fade max step 0.0041, against 0.0049 in the steady signal.
- **E6:** fade-out 10.00 ms, switch at +10.00 ms, full wet at +20.00 ms.
- **E8:** 187/187 frames, 0 gaps, 1 focus change (to the driven voice).
- **E9/E10:** 0 non-finite outputs and 0 allocations at 96 kHz under random automation.
- **E11:** a 4-frame burst keeps both crossings on slot 2 in one drain and drops out-of-range bits. The drain is bounded at 63 pops, history is capped at 80 ms, and the 250 ms liveness timeout works.

**2. Scalar `simd4` fallback (the MSVC path).** I emulated it on clang by undefining `__clang__`/`__GNUC__` after the standard headers (`static_assert(SOUSA_SIMD4_VECTOR_EXT == 0)`). **E1–E11: 116/116. T10–T14: 82/82.** Real MSVC is still untested.

**3. YUP API check without building.** Every `plugins/ignition/source/*.cpp` was run through `clang++ -fsyntax-only -Wall -Wextra -Wshadow` against the real YUP module headers.
- Configurations checked: embedded UI (debug), fallback (release), and hot reload (release).
- **All are clean after fixing two real issues the check caught:** the `DBG` macro, and a `TelemetryRing` alias that was not visible in the model header.
- This used the YUP module-availability and rive defines that YUP's CMake normally sets, plus a read-only xsimd 14.2 header tree already on disk from another project's build. YUP fetches xsimd at configure time.
- This proves the processor, editor and model sources match YUP's API. It does **not** prove that the plugin links or that the CMake configures.

**4. Not run:**
- Any CMake configure. Invoking `cmake` needed approval in this session, and the instructions said not to configure YUP on this Mac anyway. That means `plugins/ignition/CMakeLists.txt` and `tests/CMakeLists.txt` were written against YUP's CMake source, not executed.
- pluginval.
- Any host test.

## 7. Integration notes for the Windows VST3 build (after T-004 + T-005 merge)

1. Merge T-004 **before** configuring, or reconfigure after: the required UI files are checked at configure time. Look for `IGNITION: embedding N .yui files, M shaders` in the configure output. If you see the WARNING instead, the plugin will show the fallback editor.
2. Run the first build with `-DSOUSA_IGNITION_UI_VERIFY=ON`. It verifies the documents exactly as embedded, so an un-listed import or shader fails the build instead of failing at runtime.
3. **Codex:** change `"bypass": false` to `0` in `ignition.models.json` (§4.2). If you bind any §3.5 extras, add them to the fixture. Main entry path: `plugins/ignition/ui/ignition.yui`.
4. **MSVC uses the scalar `simd4` fallback.** Expect the bank to run roughly 5× slower than the 0.47 % M4 figure; scaling the T-002 numbers gives about 2–3 % of one core for 24 voices at 48 kHz (an estimate, not measured). Please run `ctest --preset win-x64` (functional) and, on an idle machine, `-DSOUSA_DSP_BENCHMARKS=ON` with `-L benchmark` to get the real number. An SSE2 intrinsics path in `simd4.h` would be a small DSP follow-up if needed.
5. **pluginval (strictness 5), things to watch:**
   - The infinite tail (`getTailSamples`).
   - An Fx VST3 with a MIDI input bus.
   - The state round trip. Parameters only, so it should be deterministic.
   - Bypass on/off while processing.
   - Varying block sizes (supported down to 1 sample).

## 8. Open items / follow-ups

- **Display menu** (reduced motion, reduced GPU) is UI-local state with no model or persistence. If it should survive reopening, I can add a small non-parameter `ui` model stored in `IgnitionState` (no version bump needed).
- **Editor size persistence.** `getInitialSize()` is not stored yet.
- **Sustain pedal** for MIDI held notes (CC 64) is not handled.
- **MSVC compile and CPU measurement** (§7.4).
- **CMake files** are unexecuted on this Mac (§6.4).
