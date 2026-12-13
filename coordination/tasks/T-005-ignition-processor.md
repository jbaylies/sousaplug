# Task T-005: IGNITION YUP AudioProcessor, Chord Allocator, Editor Shell & CMake/CTest Wiring (Phase 5)

- **Task ID:** `T-005`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `dsp/T-005-ignition-processor` (`wt-dsp`)
- **Allowed Paths:** `plugins/ignition/CMakeLists.txt`, `plugins/ignition/source/`, `plugins/ignition/dsp/`, `tests/CMakeLists.txt`, `tests/dsp/`, `CMakeLists.txt`, `coordination/handoffs/T-005-ignition-processor-report.md`

## Context
IGNITION's DSP core (`quintic_lienard.h`, `ignition_voice_bank.h`, `adaa_shaper.h`, `simd4.h`, `ignition_telemetry.h`) is validated at 277/277 + 83/83 checks and `0.47–0.55%` M4 CPU. Now we assemble the Phase 5 vertical-slice YUP plugin so it compiles and passes `pluginval` on Windows x64 (and macOS/Linux).

Please inspect the actual YUP APIs in `/Users/jbaylies/Documents/yup/docs/audio/processors.md`, `plugin-client.md`, `docs/build-system/building-plugins.md`, `docs/ui/yui/documents.md`, `hot-reload.md`, and `examples/plugin/` so every YUP class/method signature is 100% accurate (never assume JUCE7 APIs).

## Goals & Acceptance Criteria
1. **IGNITION `AudioProcessor` (`plugins/ignition/source/`):**
   - Implement `IgnitionProcessor : public yup::AudioProcessor` with all **16 locked parameters** (`HostID` 1–16, explicit string IDs, ranges, skews, units, `withBypass(true)` on HostID 16).
   - Stereo audio bus (`main` in/out 2ch) + MIDI input bus (for Chord Mode `MIDI held notes`).
   - Implement clean **Chord Allocator** supporting both `MIDI held notes` and `Root + Scale + Base Octave + Spread` across 1–24 voices, feeding `IgnitionVoiceBank` with zero audio-thread allocations/locks.
   - Implement versioned `DataTree` state save/load (`supportsDataTreeState()`, restore by string ID, `version = 1`).
   - Publish `IgnitionTelemetryFrame` every 256 samples to `sousa::LockFreeTelemetryRing<IgnitionTelemetryFrame, 64>` and update `sousa::MeteringSnapshot`.
   - Implement `processBlockBypassed()` cleanly.
2. **IGNITION `AudioProcessorEditor` Shell (`plugins/ignition/source/`):**
   - Implement `IgnitionEditor : public yup::AudioProcessorEditor` hosting a `yup::YuiView` (`960 × 600` preferred size, resizable with aspect ratio constraint).
   - Bind the `params` and `telemetry` YUI models cleanly to the processor's 16 parameters + drained `IgnitionTelemetryFrame` (60 Hz timer draining the lock-free ring, reactive `AudioParameterAttachment` + gesture-wrapped `beginChangeGesture`/`setValueNotifyingHost`/`endChangeGesture`), and load `ignition.yui` via `yup_add_yui_resources` (or graceful fallback if UI files aren't merged yet on this branch!).
   - Provide `extern "C" yup::AudioProcessor* createPluginProcessor()`.
3. **CMake & CTest Wiring:**
   - Wire `plugins/ignition/CMakeLists.txt` using `yup_audio_plugin()` with `PLUGIN_CREATE_VST3 ${SOUSA_BUILD_VST3}`, `PLUGIN_CREATE_AU ${SOUSA_BUILD_AU}`, `PLUGIN_CREATE_CLAP OFF`, `PLUGIN_CREATE_AUv3 OFF`, `PLUGIN_CREATE_LV2 OFF`, `PLUGIN_CREATE_AAX OFF`, `PLUGIN_CREATE_STANDALONE ${SOUSA_BUILD_STANDALONE}`, `PLUGIN_IS_SYNTH OFF`, `PLUGIN_VENDOR "Sousaplug"`, `PLUGIN_ID "com.sousaplug.ignition"`, `PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "Ignt"`.
   - Enable `SOUSA_PLUGIN_IGNITION ON` by default in root `CMakeLists.txt`.
   - Register `ignition_validation` and `ignition_bank_validation` in `tests/CMakeLists.txt` via `add_executable` + `add_test` (using CTest cleanly without requiring YUP to be built for pure-DSP tests!).
4. **Verification:**
   - Do **not** build YUP on Mac (internal disk is tight; we will build IGNITION VST3 on Windows right after integrating `T-004` + `T-005`).
   - Run standalone `clang++ -std=c++20 -O2` tests in `/tmp` for any new pure-C++ chord allocator / parameter-mapping logic you add, and carefully syntax-check all YUP API calls against `/Users/jbaylies/Documents/yup/modules/`.
5. **Deliverable:** Write `coordination/handoffs/T-005-ignition-processor-report.md` and commit cleanly on branch `dsp/T-005-ignition-processor`.
