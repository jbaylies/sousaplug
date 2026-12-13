# T-009 Handoff — PHANTOM TRANSIENT Processor, Async Kernel Worker, Editor Shell, CMake/CTest

- **Owner:** Claude Opus (DSP Lead)
- **Branch:** `dsp/T-009-phantom-processor`
- **Status:** `COMPLETE`. Verified on this Mac by YUP syntax checks, standalone harnesses and ThreadSanitizer. No CMake configure, link or host test was run here (§6).

## 1. Summary

| Acceptance item | Result |
|---|---|
| `PhantomTransientProcessor : yup::AudioProcessor` | Stereo `main` bus (mono and stereo), `setLatencySamples(0)`, 6 locked parameters (HostID 1–6, string IDs, skews, units, `OutputGain` on HostID 5, `withBypass(true)` on HostID 6), sample-accurate automation splitting, versioned `DataTree` state, `processBlockBypassed()` |
| Async kernel worker | `PhantomKernelWorker`: quantised design keys, off-thread design with an LRU cache, `KernelResponse` filed per generation, lock-free "latest wins" handoff, 30 ms equal-gain crossfade |
| `PhantomTransientEditor` | `YuiView` with `params` (`AudioParameterBindingProvider`) and `telemetry` models (60 Hz ring drain, kernel curves refreshed on `kernelGeneration` change), embedded / hot-reload / fallback loading |
| CMake / CTest | `plugins/phantom_transient/CMakeLists.txt` (VST3 + AUv2, `Susa`/`PhTr`, `sousa_phantom_ui` linked into all three format targets), root option `SOUSA_PLUGIN_PHANTOM_TRANSIENT`, CTest entries `phantom_validation` and `phantom_processor_validation` |
| Models fixtures | `ui/phantom.models.json` (contract defaults) and `ui/phantom_grain.models.json` (Littlewood Grain, M/S Wide). Both generated from real `PhantomProcessorCore` runs, with `"bypass": 0` |
| Verification | All sources pass `-fsyntax-only -Werror` against YUP in 3 configurations. Harnesses: 87/87 (new) and 4113/4113 (T-007). TSan: 0 reports |

## 2. Architecture (all framework-free code lives in `dsp/` or a header and is unit-tested)

```
audio thread   PhantomTransientProcessor::render ─► PhantomProcessorCore::setParameter / process
                 └─ makeDesignKey()  (arithmetic only)  ─► worker.request(key)   (1 atomic store)
                 └─ PhantomEngine::process  ◄── mailbox (CAS: Empty/Writing/Ready/Reading) ◄─┐
worker thread  PhantomKernelWorker::run: poll 5 ms ─► cache / designKernelPair ─► file response(gen) ─► postKernels(pair, gen)
GUI thread     PhantomTelemetryModel::tick ─► ring.tryPop ×≤63, MeteringSnapshot.exchange, worker.getResponse(gen) (mutex: worker⇄GUI only)
```

- **`dsp/phantom_kernel_worker.h` (new).**
  - **Design key** (`uint32`): valid bit, shape, stereo, **tap count**, focus step.
    - Smear is quantised to 1/24 octave and keyed by the resulting tap count. Littlewood is keyed by its snapped bank length: 10 distinct kernels instead of 256.
    - Focus is quantised to 1/12 octave and keyed **only for Fall/Rise**. Scatter and Littlewood ignore it, so moving Focus never redesigns or crossfades them.
  - **Cache:** 16-entry LRU, cleared when the sample rate changes.
  - **Response history:** 32 generations. The worker posts at most once per 5 ms poll, which bounds how many generations can be filed during one 30 ms fade, so the generation the audio thread is playing is always still on file.
- **`dsp/phantom_processor_core.h` (new).** Owns the engine (on the heap, because the ring is about 36 KB), the worker and the `MeteringSnapshot`.
  - `prepare()` stops the worker, prepares the engine, designs the **current** kernel synchronously (so the first block is correct), then restarts the worker.
  - Mono input runs through the stereo engine as L = R.
  - **Offline rendering:** when `isOfflineProcessing()` is true, `process()` waits (sleep-polling, 10 s cap) until the worker has posted the requested key. Kernel automation then lands at the same audio sample on every bounce (Q4: bit-identical). This is the **only** blocking path and it is never taken in real time. ⚠ **Neon / user: please confirm this exception to rule 3** (offline only, the usual practice for non-realtime renders). The alternative is non-deterministic bounces, because design time (up to about 0.8 s) maps to arbitrary audio time at faster-than-realtime render speeds.
- **Engine changes (`dsp/phantom_engine.h`).**
  1. **Mailbox is now "latest wins".** A kernel that has been posted but not yet picked up is replaced (new `Reading` state). The worker can therefore never get stuck behind a stale design.
  2. **The poster chooses the generation id**, so `frame.kernelGeneration` matches the `KernelResponse` on file.
  3. **`MeteringSnapshot` is merged per chunk.** `activeVoiceOrModeCount` reports the number of audible kernel slots: 2 while crossfading, 1 when steady, 0 when fully bypassed.
  4. **Bug fixed (found by Q6).** Output gain was applied *after* the bypass mix, so a bypassed plugin with Output at −6 dB still attenuated by 6 dB. Gain now applies to the wet path only, and a settled bypass is **bit-exact** (it was 6e-8 off before).
- **`dsp/phantom_params.h`** now carries the ADR-008 header, `Unit`, `skewFactor`, `formatValue` and `parseValue`.
  - Shape index 3 displays as **"Littlewood Grain"**. The ID `shape`, the index and the HostID are unchanged. Parsing accepts "Littlewood", "Grain", "M/S", "MS" and "Wide".
- **`dsp/phantom_kernels.h`:** adds `designedLength()`, which gives the kernel's length after Littlewood bank snapping. Kernel output is unchanged.

## 3. Verification (Apple clang, M4)

**Standalone harnesses** (`-std=c++20 -O2 -Wall -Wextra -Wshadow`, 0 warnings):

| Harness | Checks | Time |
|---|---|---|
| `tests/dsp/phantom_processor_validation.cpp` (new, Q1–Q9) | **87 / 87** | 5.0 s |
| `tests/dsp/phantom_validation.cpp` (T-007, P1–P9, re-run after the engine changes) | **4113 / 4113** | 2.3 s |

What each Q-section showed:
- **Q1 – design keys.**
  - The key → spec → length round trip has 0 failures across 2968 combinations at each of 44.1, 48, 96 and 192 kHz.
  - Scatter and Littlewood ignore Focus.
  - Sub-step knob moves share a kernel.
  - `makeDesignKey` makes 0 allocations.
- **Q2 – async design.** Requesting Scatter 40 ms M/S (about 320 ms to design) let 508 audio blocks run meanwhile.
  - Longest audio block: 0.020 ms.
  - Audio-thread allocations: **0** (counted per thread).
- **Q3 – output correctness.** Once settled, the core's output matches a direct convolution with the kernel the key describes to within **≤ 1.8e-7**. Cases: Fall, Rise, Scatter and Littlewood; Linked and M/S Wide; mono and stereo.
- **Q4 – offline determinism.** Two offline bounces with 5 kernel-automation points (including Scatter and Littlewood designs) and random block sizes: **0 of 108,896 samples differ**.
- **Q5 – automation stress.** Random kernel parameters every block at 96 kHz for 2 s:
  - 27 designs, 4 cache hits, 25 generations shown.
  - **0 GUI response-fetch misses**, 0 non-finite samples, 0 audio-thread allocations.
  - The engine converges to the final key.
- **Q6 – bypass and metering.** Parameter bypass and host bypass, both with Output at −6 dB, are **bit-exact**. Output gain measures −12.00 dB when set to −12 dB. Metering peaks and the slot count are correct.
- **Q7 – telemetry consumer.** Scope scrolling and right-alignment, gap restart, peak accumulation, kernel fetch with retry, no refetch for an unchanged generation, the 63-pop bound, liveness timeout and `discardPending`.
- **Q8 – parameter text.** Text round trips, the "Littlewood Grain" label, skew centres (6.325 ms and 141.42 Hz) and HostIDs.
- **Q9 – lifecycle.** 50 prepare/release cycles at 44.1, 48 and 96 kHz with requests in flight, no deadlock. Fall → Scatter → Fall reuses the cache. Re-preparing at the same rate keeps the cache; a rate change redesigns. Tail is 1921 samples at 48 kHz.

**ThreadSanitizer** (`-fsanitize=thread`, Q2 Q4 Q5 Q9): **0 reports**, 19/19 checks.

**YUP API check** (`clang++ -fsyntax-only -Wall -Wextra -Wshadow -Werror` against `/Users/jbaylies/Documents/yup` module headers, same method as T-005, with YUP as `-isystem`):
- **Embedded UI (`DEBUG`):** processor, editor and model all clean.
- **Fallback (`NDEBUG`):** editor clean.
- **Hot reload:** editor clean.
- First, as a control, the same flags were checked against IGNITION's sources, which are known to build.

## 4. Integration notes for Codex Windows (T-010) and Codex macOS (T-008)

1. **Entry document: `plugins/phantom_transient/ui/phantom.yui`.**
   - Import the suite files as `"../../../libs/sousa_ui/yui/controls.yui"`.
   - Until `phantom.yui` exists, configure prints a WARNING and the plugin builds with the fallback editor.
   - Run the first Windows build with `-DSOUSA_PHANTOM_UI_VERIFY=ON`. It verifies `phantom.yui` against `phantom.models.json` exactly as embedded.
2. **Windows link fix is already applied.** `sousa_phantom_ui` is linked `PRIVATE` into `phantom_transient_vst3_plugin`, `phantom_transient_au_plugin` and `phantom_transient_standalone_plugin`, and `PUBLIC` into `phantom_transient_shared`. The core also links `Threads::Threads` for the worker.
3. **`params` model:** `shape` (0–3), `smear_ms`, `focus_hz`, `stereo` (0–1), `output_db`, `bypass` (**number** 0/1; bind with `params.bypass >= 0.5`). All are numbers in display units.
4. **`telemetry` model names** (also documented in `source/PhantomTelemetryModel.h`; the fixtures contain all 36):
   - **Frame (newest frame):**
     - Steady values: `sequence`, `kernelGeneration`, `sampleRate`, `smearMs`, `fade` (0..1, crossfade progress), `inputRms`, `outputRms`, `peakReductionDb`.
     - Peaks, max-accumulated over each tick: `inputPeak`, `outputPeak`.
     - Enums: `shape`, `stereo`, `bypassed`.
     - `inMin`, `inMax`, `outMin`, `outMax` [32].
   - **Metering:** `inputPeakL/R`, `outputPeakL/R`, `activeVoiceOrModeCount`.
   - **Derived:** `live` (boolean); `scopeCount`; `scopeInMin/InMax/OutMin/OutMax` [256].
     - The scope covers 2048 samples (42.7 ms at 48 kHz), oldest first, **right-aligned**: index 255 is always the newest bucket.
     - `scopeOut*` is the pre-gain mid channel, so it is directly comparable to `scopeIn*`.
   - **Kernel curves** (static; they change only when a new generation's response arrives): `kernelShownGeneration`, `kernelTaps`, `kernelRippleMaxDb`, `kernelRippleMinDb`, `kernelDiracPeakDb`, and `kernelFreqHz`, `kernelMagDb`, `kernelGroupDelayMs` [48] (log-spaced from 20 Hz to Nyquist).
5. **Display ranges from the fixtures:**
   - **Default (Fall 5 ms):** `kernelMagDb` within ±0.003 dB. To show the flatness claim, plot it on a ±0.01 dB scale or show a numeric readout.
   - **Littlewood Grain (21 ms):** `kernelMagDb` −7.7…+4.6 dB.
   - **⚠ Littlewood group delay:** `kernelGroupDelayMs` swings from −11 to +31 ms near magnitude dips. Clamp the plotted curve to `[0, kernelTaps / sampleRate × 1000]`. Fall, Rise and Scatter stay inside that range on their own.
6. **Shape label:** the host shows "Littlewood Grain" for index 3 (ADR-008 §2). Use the same text on the faceplate.
7. **Editor design size:** currently 960×600 (`kDesignWidth`/`kDesignHeight` in `PhantomTransientEditor.h`). If T-008 settles on 960×560, change those two constants.
8. **Regenerating the fixtures:** see the header of `tests/dsp/tools/phantom_gen_models.cpp` (one clang++ line plus two runs).

## 5. Files

| Path | Change |
|---|---|
| `plugins/phantom_transient/source/PhantomTransientProcessor.{h,cpp}` | new: YUP processor + `createPluginProcessor()` |
| `plugins/phantom_transient/source/PhantomTransientEditor.{h,cpp}` | new: YuiView editor, fallback |
| `plugins/phantom_transient/source/PhantomTelemetryModel.{h,cpp}` | new: `telemetry` BindingProvider |
| `plugins/phantom_transient/source/phantom_telemetry_consumer.h` | new: framework-free GUI consumer |
| `plugins/phantom_transient/dsp/phantom_kernel_worker.h` | new: async designer, design key, cache, response table |
| `plugins/phantom_transient/dsp/phantom_processor_core.h` | new: framework-free processor logic |
| `plugins/phantom_transient/dsp/phantom_engine.h` | latest-wins mailbox, caller generations, metering, bypass/gain fix |
| `plugins/phantom_transient/dsp/phantom_params.h` | locked header, units, skew, text, "Littlewood Grain" |
| `plugins/phantom_transient/dsp/phantom_kernels.h` | `designedLength()` |
| `plugins/phantom_transient/CMakeLists.txt` | new |
| `plugins/phantom_transient/ui/phantom.models.json`, `phantom_grain.models.json` | new: generated fixtures |
| `CMakeLists.txt` | `SOUSA_PLUGIN_PHANTOM_TRANSIENT` option + subdirectory |
| `tests/CMakeLists.txt` | `phantom_validation` (+ opt-in `phantom_validation_cpu`), `phantom_processor_validation` |
| `tests/dsp/phantom_processor_validation.cpp` | new: Q1–Q9 |
| `tests/dsp/tools/phantom_gen_models.cpp` | new: fixture generator |

## 6. Not run / open items

- **Not run on this Mac:**
  - CMake configure and the plugin build or link (instructions, and same as T-005). `plugins/phantom_transient/CMakeLists.txt` mirrors the IGNITION file that Windows has validated, but it has not been executed.
  - pluginval and host testing.
  - MSVC. The new code uses only standard C++20 (`<thread>`, `<mutex>`, `<condition_variable>`, atomics).
- **pluginval things to watch (strictness 5):**
  - `prepareToPlay` designs synchronously. Typical cost is ≤ 35 ms. The worst case, a restored Scatter 40 ms M/S session at 192 kHz, should be about 1.6 s; this is an estimate (2 × T-007's 0.8 s single design), not measured. Repeat prepares at the same rate hit the cache.
  - State round trip.
  - Bypass toggling while processing.
  - Block sizes down to 1 sample.
- **One worker thread per plugin instance.** It sleeps in 5 ms polls when idle (about 200 wakeups/s per instance). A shared suite-wide job queue would be a reasonable follow-up once more plugins need background work.
- **Decision requested (§2):** allow the offline-only wait in `process()` for deterministic bounces.
