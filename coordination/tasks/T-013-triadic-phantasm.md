# Task T-013: 04 TRIADIC PHANTASM — Math Validation, Trilinear Hilbert DSP, YUP Processor & Models Fixture

- **Task ID:** `T-013`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `dsp/T-013-triadic-phantasm` (`wt-dsp`)
- **Allowed Paths:** `plugins/triadic_phantasm/`, `libs/sousa_dsp/`, `tests/CMakeLists.txt`, `tests/dsp/`, `CMakeLists.txt`, `coordination/handoffs/T-013-triadic-phantasm-report.md`

## Context
**Plugin #4: `04 TRIADIC PHANTASM`** (reserved accent `palette.triadicPhantasm` `#f2a1de` in `libs/sousa_ui/yui/tokens.yui`):
- **Math source:** Family 086 (`An-L3-bound-for-the-trilinear-Hilbert-transform-October-5-2026`) + Family 082 (`An-L3-bound-for-the-dyadic-triangular-Hilbert-form-October-5-2026`).
- **Brief concept:** Causal windowed discrete Trilinear Hilbert operator:
  $$y[n] = \frac{1}{\pi} \sum_{k=1}^{M} \frac{w_k}{k} \Big( u[n_0 - \alpha_1 k]\, v[n_0 - \alpha_2 k]\, w[n_0 - \alpha_3 k] - u[n_0 + \alpha_1 k]\, v[n_0 + \alpha_2 k]\, w[n_0 + \alpha_3 k] \Big)$$
  with lookahead `n_0 = n - ceil(max(α)*M)` (`2–4 ms` reported via `setLatencySamples()`), modulatable slope ratios `(α₁, α₂, α₃)` (e.g., `1:2:3` harmonic, `1:φ:φ²` golden, or continuous `Morph`), plus **Self-Exciter** mode (`u=v=w=main`) and **Sidechain Cross-Synthesis** mode (optional auxiliary stereo sidechain bus!).

## Goals & Acceptance Criteria (Combined Validation + Vertical-Slice Processor)
1. **Independent Math & DSP Validation:**
   - Verify the exact trilinear response on harmonic/arithmetic partial triads vs. uncorrelated noise (Gowers cancellation / SNR gain) and compare against a memoryless cubic waveshaper `x³`!
   - Check aliasing of the triple product `u·v·w` (which generates frequencies up to `3×f_max`!) and decide honestly whether `2×` or `4×` oversampling (or band-limiting pre-filter) is needed to keep upper harmonics clean, while staying under `5 ms` total latency and `< 1%` M4 CPU!
   - Check level scaling (triple product scales as `A³` — add an RMS/envelope-normalized or auto-gain-compensated drive stage so quiet signals don't vanish (`-60 dB` → `-180 dB`!) and loud signals don't explode!).
   - Report exact latency via `setLatencySamples()`, align dry path to the exact same latency for phase-coherent `Mix` (`0–100%`), and ensure bit-exact settled bypass.
2. **Framework-Free Engine + YUP `AudioProcessor` & `YuiView` Editor Shell:**
   - Pure C++20 DSP in `plugins/triadic_phantasm/dsp/` (zero audio-thread allocations/locks, smooth parameter ramps, block-size invariance).
   - `plugins/triadic_phantasm/source/` (`TriadicPhantasmProcessor`, `TriadicPhantasmEditor`, `TriadicTelemetryModel`) following our proven template:
     - Main stereo audio bus + optional Auxiliary stereo Sidechain input bus (`Role::Auxiliary`, graceful fallback when inactive).
     - Permanent `HostID`s (`1..N`, `withBypass(true)` on last param, `OutputGain` category on Output), versioned `DataTree` state (`version = 1`).
     - Lock-free `TriadicTelemetryFrame` (carrying harmonic/spectral partial energy bins, triad resonance strength, slope ratios `(α₁, α₂, α₃)`, sidechain active flag, input/output peaks).
     - `plugins/triadic_phantasm/CMakeLists.txt` (`TARGET_NAME triadic_phantasm`, `PLUGIN_NAME "TRIADIC PHANTASM"`, `PLUGIN_ID "com.sousaplug.triadic_phantasm"`, `PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "TrPh"`, VST3 + AUv2 only, embedding `plugins/triadic_phantasm/ui/triadic.yui` importing `"../../../libs/sousa_ui/yui/controls.yui"`, linking `sousa_triadic_ui` directly into format targets!).
     - Enable `SOUSA_PLUGIN_TRIADIC_PHANTASM ON` in root `CMakeLists.txt` and register tests in `tests/CMakeLists.txt`.
3. **Real-Engine UI Fixtures:**
   - Generate `plugins/triadic_phantasm/ui/triadic.models.json` (Self-Exciter on a harmonic triad chord) and `plugins/triadic_phantasm/ui/triadic_sidechain.models.json` (Cross-Synthesis / Golden ratio) from real engine runs, with numeric `"bypass": 0`.
4. **Verification:**
   - Run standalone `clang++ -std=c++20 -O2 -Wall -Wextra` tests + M4 CPU benchmark, and `-Werror` syntax-check of `plugins/triadic_phantasm/source/*.cpp` against YUP headers.
   - Write `coordination/handoffs/T-013-triadic-phantasm-report.md` (with exact parameter & telemetry tables for Codex Windows) and commit cleanly on `dsp/T-013-triadic-phantasm`.
