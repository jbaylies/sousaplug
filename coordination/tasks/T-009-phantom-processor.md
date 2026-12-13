# Task T-009: PHANTOM TRANSIENT YUP AudioProcessor, Async Kernel Worker, Editor Shell & CMake/CTest (Phase 6 — Plugin #2)

- **Task ID:** `T-009`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `dsp/T-009-phantom-processor` (`wt-dsp`)
- **Allowed Paths:** `plugins/phantom_transient/`, `tests/CMakeLists.txt`, `tests/dsp/`, `CMakeLists.txt`, `coordination/handoffs/T-009-phantom-processor-report.md`

## Context
ADR-008 locks PHANTOM TRANSIENT's 6-parameter contract (`HostID` 1–6) and `PhantomTelemetryFrame`. We are reusing the exact proven patterns from **01 IGNITION** (`plugins/ignition/source/` and `plugins/ignition/CMakeLists.txt`)—including linking `sousa_phantom_ui` directly into every format target (`phantom_transient_vst3_plugin`, `phantom_transient_au_plugin`, `phantom_transient_standalone_plugin`)!

## Goals & Acceptance Criteria
1. **`PhantomTransientProcessor : public yup::AudioProcessor` (`plugins/phantom_transient/source/`):**
   - Stereo audio bus (`main` in/out 2ch, mono/stereo supported, `0` latency reported via `setLatencySamples(0)`).
   - All 6 locked parameters (`HostID` 1–6, explicit string IDs, ranges, skews, units, `withBypass(true)` on HostID 6, `OutputGain` category on HostID 5).
   - **Async background kernel-design thread:** Quantizes `smear_ms` / `focus_hz` changes, designs new kernels off the audio thread (never blocking `processBlock()`), publishes `KernelResponse` (group delay & magnitude curves) alongside the kernel, and hands off lock-freely to `PhantomEngine` for clickless 30 ms equal-gain crossfade.
   - Versioned `DataTree` state save/load (`version = 1`, restore by string ID).
   - Lock-free telemetry publishing (`PhantomTelemetryFrame` every 256 samples + `MeteringSnapshot`).
   - Clean `processBlockBypassed()`.
2. **`PhantomTransientEditor : public yup::AudioProcessorEditor` (`plugins/phantom_transient/source/`):**
   - Hosts `yup::YuiView` binding `params` (via `yup::AudioParameterBindingProvider`) and `telemetry` (60 Hz timer draining `LockFreeTelemetryRing` + refreshing static `KernelResponse` arrays when `kernelGeneration` changes).
   - Embedded YUI resource loading (`sousa::sousa_phantom_ui_find`) with clean fallback editor if `.yui` files aren't merged yet.
   - `extern "C" yup::AudioProcessor* createPluginProcessor()`.
3. **CMake, CTest & Models Fixture:**
   - `plugins/phantom_transient/CMakeLists.txt` using `yup_audio_plugin()` (`TARGET_NAME phantom_transient`, `PLUGIN_NAME "PHANTOM TRANSIENT"`, `PLUGIN_ID "com.sousaplug.phantom_transient"`, `PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "PhTr"`, VST3 + AUv2 only, linking `sousa_phantom_ui` into format targets!).
   - Add `option (SOUSA_PLUGIN_PHANTOM_TRANSIENT "Build PHANTOM TRANSIENT plugin" ON)` to root `CMakeLists.txt`.
   - Register `phantom_validation` (and any new async-worker/processor-logic test) in `tests/CMakeLists.txt`.
   - Generate `plugins/phantom_transient/ui/phantom.models.json` from a real engine run (with `"bypass": 0` numeric!) so Codex Windows can verify/render `.yui` headlessly.
4. **Verification:**
   - Syntax-check all `plugins/phantom_transient/source/*.cpp` against `/Users/jbaylies/Documents/yup` headers (as in T-005), and run standalone `clang++ -std=c++20 -O2 -Wall -Wextra` tests in `/tmp` (or `scratch/`) for any new pure-C++ async worker / engine wrapper logic.
   - Do **not** run full CMake builds of YUP on this Mac.
5. **Deliverable:** Write `coordination/handoffs/T-009-phantom-processor-report.md` and commit cleanly on `dsp/T-009-phantom-processor`.
