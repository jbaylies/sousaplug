# Task T-017: 06 SALEM FRACTALIZER — Math Validation, Quartic Salem 1-Bit Lattice DSP, YUP Processor & Fixtures

- **Task ID:** `T-017`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `dsp/T-017-salem-fractalizer` (`/Users/jbaylies/Documents/sousaplug_mac/wt-dsp`)
- **Allowed Paths:** `plugins/salem_fractalizer/`, `libs/sousa_dsp/` (only if adding genuinely reusable headers), `CMakeLists.txt`, `tests/CMakeLists.txt`, `tests/dsp/salem_*`, `tests/dsp/tools/salem_*`, `coordination/handoffs/T-017-salem-fractalizer-report.md`

## Context
**05 BLOOM MATRIX** (`T-015`) is merged into `main` and heading to Codex Windows (`T-016`). Now we move to Plugin #6: **06 SALEM FRACTALIZER** — Quartic Salem-Lattice 1-Bit Crystalline Wavefolder & Bitcrusher (**Family 153**, accent `palette.salemFractalizer` `#efcc69` — crystalline amber-gold).

Please consult:
- `/Users/jbaylies/Documents/sousaplug_mac/REALTIME_DSP_FINDINGS.md` (§6 SALEM FRACTALIZER)
- `/Users/jbaylies/Documents/sousaplug_mac/math/preprints/Arithmetic-classification-and-non-Pisot-singularity-for-Bernoulli-convolutions-October-3-2026/` (including `build/salem.tex` if present)
- Existing plugins (`plugins/bloom_matrix/`, `plugins/triadic_phantasm/`, `plugins/dimensional_shatter/`) and `libs/sousa_dsp/halfband.h` for our exact YUP, CMake, parameter, telemetry, and test conventions.

## Goals & Acceptance Criteria
1. **Independent Mathematical Validation & Musical Prototyping:**
   - Verify the quartic Salem minimal polynomials $x^4 - a x^3 + b x^2 - a x + 1 = 0$ with real root $\beta \in (1, 2)$, reciprocal $\beta^{-1}$, and unit-circle Galois conjugates $e^{\pm i\theta}$ ($\cos\theta = (a - \beta - \beta^{-1})/2$). Catalog musical quartic Salem detents in $(1, 2)$ (e.g., $\beta \approx 1.7220838$, $1.8832035$, etc., plus golden Pisot reference $\varphi \approx 1.618034$ if musically illuminating).
   - Rigorously test the findings-doc architecture (`1-bit ΣΔ sign encoder` + `4-pole coupled Salem Galois resonator` + `trace residual wavefolder`). As with every Sousaplug plugin, **verify what actually sounds extraordinary and mathematically honest**:
     - Does sweeping $\beta$ across quartic Salem roots genuinely produce audible, measurable crystalline/harmonic crystallization vs. smooth transcendental dust?
     - Check oversampling (`4×` or `8×` using `libs/sousa_dsp/halfband.h` cascade or similar) to keep 1-bit $\Sigma\Delta$ & sine-wavefolder aliasing cleanly controlled, with low latency (report exact latency in `getLatencySamples()`, keep $\le 2\text{ ms}$ or `0 ms` if minimum-phase IIR / halfband).
     - Check noise floor when input is silent (no obnoxious idle 1-bit limit-cycle hiss when input is silent—e.g., clean gate/dither or input-proportional envelope so silence stays silent!).
     - Check DC removal, stereo behavior (e.g., linked vs. slight conjugate-phase stereo spread), non-explosion under extreme inputs (+40 dBFS, NaN/Inf) and rapid $\beta$ automation.
2. **Production Header-Only DSP + YUP Shell (`plugins/salem_fractalizer/`):**
   - Clean, RT-safe, zero-allocation C++20 DSP engine (`dsp/salem_*.h`), 100% deterministic across block sizes, `Mix 0%` = bit-exact dry (latency-aligned if oversampled), `Bypass` = smooth clickless crossfade.
   - `SalemFractalizerProcessor.{h,cpp}`, `SalemFractalizerEditor.{h,cpp}` (960 × 600, `YuiView` + fallback), `SalemTelemetryModel.{h,cpp}`, `salem_telemetry_consumer.h`.
   - `plugins/salem_fractalizer/CMakeLists.txt` (`PLUGIN_NAME "SALEM FRACTALIZER"`, `PLUGIN_MANUFACTURER_CODE "Susa"`, `PLUGIN_AU_SUBTYPE "SlFr"`, `SOUSA_PLUGIN_SALEM_FRACTALIZER`, linking `sousa_salem_ui` directly into `salem_fractalizer_vst3_plugin`, `salem_fractalizer_au_plugin`, `salem_fractalizer_standalone_plugin`).
3. **Standalone Validation Harness & Real-Engine UI Fixtures:**
   - `tests/dsp/salem_validation.cpp` registered in `tests/CMakeLists.txt` (remember `_WIN32` `std::align_val_t` `operator new`/`delete` overloads using `_aligned_malloc`/`_aligned_free` and clamped partial final blocks for MSVC!).
   - Generate two real-engine fixtures in `plugins/salem_fractalizer/ui/`: e.g. `salem.models.json` (snapped to a quartic Salem crystal detent, showing the algebraic unit-circle constellation + harmonic crystallization) and `salem_dust.models.json` (at a generic transcendental $\beta$, showing diffuse 1-bit tape warmth) — with numeric `"bypass": 0`.
   - Verify YUP syntax with `-Werror` as in `T-015`.
4. **Handoff Report (`coordination/handoffs/T-017-salem-fractalizer-report.md`):**
   - Exact parameter table (`params.*`), exact telemetry table (`telemetry.*`), validation results, CPU benchmark, and concrete UI visual notes for Codex Windows (`salem.yui`, e.g., complex-plane Galois root constellation showing $\beta, \beta^{-1}, e^{\pm i\theta}$ + Salem detent ruler + wavefolder transfer/spectrum display).
