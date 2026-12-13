# Task T-015: 05 BLOOM MATRIX — Crouzeix Non-Normal Swell Reverb & Ramanujan-GOE FDN, YUP Processor & Models Fixture

- **Task ID:** `T-015`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `dsp/T-015-bloom-matrix` (`wt-dsp`)
- **Allowed Paths:** `plugins/bloom_matrix/`, `libs/sousa_dsp/`, `tests/CMakeLists.txt`, `tests/dsp/`, `CMakeLists.txt`, `coordination/handoffs/T-015-bloom-matrix-report.md`

## Context
**Plugin #5: `05 BLOOM MATRIX`** (reserved accent `palette.bloomMatrix` `#70e0ae` in `libs/sousa_ui/yui/tokens.yui`):
- **Math sources:** Family 325 (`The-complete-Crouzeix-theorem-September-23-2026`), Family 178 (`Deterministic-nonbipartite-Ramanujan-graphs-in-every-fixed-degree-September-23-2026`), Family 219 (`GOE-bulk-universality-for-fixed-degree-random-regular-graphs-September-23-2026`).
- **Brief concept:** `N = 32` sparse `d = 4` nonbipartite Ramanujan FDN tank with weak GOE diagonal detuning + upper-triangular non-normal nilpotent shear `N_shear` controlled by **Bloom (`σ`)**, normalized by the convex **Numerical Radius** $w(A) \le r < 1$ so Crouzeix's Complete Theorem guarantees `≤ 2× (+6.02 dB)` transient swell gain across ANY unequal delay lengths $z^{-m_i}$ — producing zero-latency (`0.0 ms`) "reverse-bloom" shoegaze swells that crest at `80–400 ms` and dissolve without ever blowing up!

## Goals & Acceptance Criteria (Combined Validation + Vertical-Slice Processor)
1. **Independent Math & Crouzeix Bound Validation:**
   - Construct a genuine deterministic `N = 32`, `d = 4` nonbipartite Ramanujan scattering core `U_Ram,GOE` (or verify its exact spectral gap & orthogonal/unitary base) and upper-triangular non-normal shear `N_shear` routing short-delay early channels into long-delay lush channels.
   - Compute exact **numerical radius** $w(A) = \max_\theta \lambda_{\max}(\tfrac{1}{2}(e^{i\theta} A + e^{-i\theta} A^*))$ (fast 32×32 power iteration / Lanczos over angle grid or precomputed lookup table for `σ ∈ [0, σ_max]` so no heavy SDP is needed on the audio thread!).
   - Empirically verify: (a) **guaranteed non-explosion** across 10,000+ randomized blocks & extreme `Bloom` automation, (b) **genuine forward-time bloom envelope** (impulse response RMS rises after `t = 0` to a crest at `80–400 ms` when `Bloom` is high!), (c) smooth `RT60` calibration & HF damping, and (d) `< 1.0%` M4 CPU stereo at 48 kHz!
2. **Framework-Free Engine + YUP `AudioProcessor` & `YuiView` Editor Shell:**
   - Pure C++20 DSP in `plugins/bloom_matrix/dsp/` (`0.0 ms` latency, zero audio-thread allocations/locks, bit-exact settled bypass, block-size invariance).
   - `plugins/bloom_matrix/source/` (`BloomMatrixProcessor`, `BloomMatrixEditor`, `BloomTelemetryModel`) following our proven template:
     - Permanent `HostID`s (`1..N`, `withBypass(true)` on last param, `OutputGain` category on Output), versioned `DataTree` state (`version = 1`).
     - Lock-free `BloomTelemetryFrame` carrying per-channel (32-node) reverb tank energies, live bloom envelope curve / swell crest indicator, numerical radius $w(A)$ & transient gain margin, stereo `IN`/`OUT` peaks & RMS!
     - `plugins/bloom_matrix/CMakeLists.txt` (`TARGET_NAME bloom_matrix`, `PLUGIN_NAME "BLOOM MATRIX"`, `PLUGIN_ID "com.sousaplug.bloom_matrix"`, `PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "BlMx"`, VST3 + AUv2 only, embedding `plugins/bloom_matrix/ui/bloom.yui` importing `"../../../libs/sousa_ui/yui/controls.yui"`, linking `sousa_bloom_ui` directly into format targets!).
     - Enable `SOUSA_PLUGIN_BLOOM_MATRIX ON` in root `CMakeLists.txt` and register tests in `tests/CMakeLists.txt`.
     - **Windows MSVC note:** If your test harness overrides `operator new`/`delete`, also override `operator new(size_t, std::align_val_t)` / `operator delete(void*, std::align_val_t)` with `_aligned_malloc`/`_aligned_free` on `_WIN32` (and clamp partial final blocks in test loops)!
3. **Real-Engine UI Fixtures:**
   - Generate `plugins/bloom_matrix/ui/bloom.models.json` (high-Bloom swelling shoegaze crest) and `plugins/bloom_matrix/ui/bloom_tight.models.json` (low-Bloom classic Ramanujan-GOE hall) from real engine runs, with numeric `"bypass": 0`.
4. **Verification:**
   - Run standalone `clang++ -std=c++20 -O2 -Wall -Wextra` tests + M4 CPU benchmark, and `-Werror` syntax-check of `plugins/bloom_matrix/source/*.cpp` against YUP headers.
   - Write `coordination/handoffs/T-015-bloom-matrix-report.md` (with exact parameter & telemetry tables for Codex Windows) and commit cleanly on `dsp/T-015-bloom-matrix`.
