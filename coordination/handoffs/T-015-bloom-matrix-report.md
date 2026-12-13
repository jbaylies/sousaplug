# T-015 Handoff — 05 BLOOM MATRIX: Non-Normal Swell Reverb on a Ramanujan Core, Engine, YUP Processor, Fixtures

- **Owner:** Claude Opus (DSP Lead)
- **Branch:** `dsp/T-015-bloom-matrix`
- **Status:** `COMPLETE` on this Mac.
  - **Verified:** standalone harness (**216/216** checks, B1–B14, incl. the CPU benchmark); YUP `-Werror` syntax checks of all three `source/*.cpp` in 3 configurations.
  - **Not verified here:** CMake configure, the link, pluginval, any host test, MSVC (§9).

## 1. Summary

| Acceptance item | Result |
|---|---|
| Ramanujan core | Deterministic circulant **C32(1, 4)**: 4-regular, connected, **nonbipartite**, max nontrivial \|λ\| = **2 + √2 = 3.414 < 2√3 = 3.464** (closed form, matched numerically to 6e-15). 4-edge-coloured by perfect matchings. |
| Scattering | `U = G4 G3 G2 G1`: one Givens layer per matching, θ = π/4 + δ (\|δ\| ≤ 0.08 rad fixed weak disorder). **Exactly orthogonal** (float rotations rounded down: ‖U‖ ≤ 1), 16 nonzeros/row, 8 multiplies/channel. An impulse reaches all 32 lines in 2 passes. |
| Numerical radius | Exact `w(A)` (Householder + Sturm bisection over a θ grid + golden refinement). Precomputed 9×9 table over (swell RT, decay) for telemetry; **nothing heavy on the audio thread**. Recomputed independently in B3 (≤ 2e-5). |
| Crouzeix claim | **True only for a fixed matrix with equal delays:** ‖A^k‖ ≤ 2 w(A)^k holds (B3). **False as a stability guarantee for this product:** a 2×2 `A` with **w = 0.95 diverges with delays (1, 7)**; two matrices with **w = 0.9 each diverge under switching** (×1.6e10 in 40 steps). Details in §3. |
| Literal doc design | `A = (U + σN)/w(U + σN)` gives **no bloom**: max_k ‖A^k‖ ≤ **1.044** (+0.4 dB) for σ = 0.5–4. An all-lines FDN crests at **2 ms**. |
| Shipped design | Block lower-triangular **shear cascade**: swell S0 (8 lines) → S1 (8) → Ramanujan core (32). **Proven** non-increasing Lyapunov energy under **any automation and any delays** (§2.3). B8 checks it every 16 samples with gains re-randomised every sample: **0 increases**. |
| Forward-time bloom | Impulse RMS **rises to a crest at 78–412 ms** that tracks **Swell** (80–400 ms) and an energy-flow model. **Envelope shape error 0.14–0.20 dB RMS.** Swell depth **+4.3 dB (80 ms) to +18.1 dB (400 ms)** over the first 20 ms. Bloom 0 % is a flat hall. |
| Non-explosion | 24,000 random blocks of every parameter jumping to its extremes, +40 dBFS bursts, NaN/Inf: always finite, bounded. Decay 20 s with Bloom toggled every 5 ms under noise: bounded steady state. |
| RT60 / damping | Schroeder T60 within **+0.8 %** (0.5–8 s). 5 kHz RT60 / Decay **1.01 / 0.62 / 0.22** at Damping 0 / 50 / 100 % (targets 1.0 / 0.6 / 0.2). |
| Real-time rules | **0.0 ms latency.** 0 allocations under automation. Bit-identical for 1 / 3 / 64 / 512 / random blocks (stereo + mono, 13 automation events). Mix 0 = bit-exact dry. |
| CPU (M4, stereo) | **0.57 %** at 48 kHz (0.52 % at 44.1 k; 1.14 % at 96 k: the tank runs at the host rate). |
| YUP shell | `BloomMatrixProcessor` (10 params, HostID 1–10, `OutputGain` on 9, `withBypass(true)` on 10, `DataTree` v1), `BloomMatrixEditor`, `BloomTelemetryModel` (39 names). |
| Fixtures | `ui/bloom.models.json` (Bloom 100 %, on the crest) and `ui/bloom_tight.models.json` (Bloom 0 % hall), real engine + consumer runs, `"bypass": 0`. |

## 2. The design

### 2.1 Why the findings-doc architecture cannot bloom

1. **An expander has no bottleneck.**
   - A Ramanujan graph is an optimal expander: one scattering pass removes ≥ 34 % of any energy imbalance (σ₂ of |U|² = 0.656), and the core is fully mixed in ~2 passes (~80 ms).
   - A crest at 80–400 ms needs energy to be **held back** and released **slowly and in one direction**. Expansion and bloom pull in opposite directions.
2. **Normalising by w removes the shear's growth.**
   - With `U` mixing every pass, `U + σN` is not Jordan-like, and dividing by `w` leaves ‖A^k‖ ≤ 1.044 (B4).
   - The only "bloom" visible in the literal design is routing (input into short lines, output from long lines), and it is equally present at σ = 0.

### 2.2 Shipped architecture (`dsp/bloom_topology.h`, `dsp/bloom_tank.h`)

```
in ─ Low Cut ─ Pre-Delay ─┬─ √(1−Bloom) ───────────────────────────────► core (32, Ramanujan U, Decay, Damping) ─► out
                          └─ √Bloom ─► S0 (8, H8) ─shear β0─► S1 (8, H8) ─shear β1─┘
```

**Per-pass loop matrix** (block lower-triangular, i.e. non-normal):

```
[ H8·α0     0        0   ]
[ P·β0    H8·α1      0   ]
[ 0     ½Q·β1      U·G·LPF ]
```

| Term | Definition |
|---|---|
| α | `exp(−ln1000·m/(fs·Ts))`, recirculation of a swell line |
| β | `√(1−α²)`, forward split. Each swell line's split is lossless: all the swell energy eventually reaches the core. |
| P | permutation S0 → S1 |
| ½Q | isometric spread S1 → core: each S1 line feeds 4 core lines with ±½ |
| G | `exp(−ln1000·m/(fs·T60))` per core line |
| LPF | per-line one-pole fitted so the loop gain at 5 kHz follows `T60·(1 − 0.8·Damping)` (Jot-style) |

**Swell → crest time.**
- The energy-flow model (`dsp/bloom_model.h`) is a cascade of two lossless swell stages into a lossy core.
- It gives the core energy in closed form, `E(t) = a²(e^{−ct} − e^{−at}(1+bt))/b²`, plus the swell transport time.
- The engine inverts it (crest table, built in the constructor) to choose the swell RT `Ts` whose crest lands on the **Swell** time.
- `Ts` is clamped to ≤ Decay, so a swell never lengthens the tail. As a result, short decays cap the crest at ≈ 0.15·Decay + 28 ms.

### 2.3 The guarantee (rigorous; B8)

**Damping filter.** It is realised as `[s'; z] = [a k; k 1−a][s; x]` with `k = √(a(1−a))`.
- That matrix has eigenvalues {0, 1}, so it is a contraction for **every** `a`, even while `a` changes.
- Its transfer function is exactly `(1−a)/(1−a z⁻¹)`.

**The Lyapunov function.** With `g` = max core gain and `a₁` = max S1 recirculation over the parameter ranges, Young's inequality on the two cross terms gives, for zero input and every sample:

```
V = p0·E_S0 + p1·E_S1 + E_core + μ·|s|²  never increases,
μ = 1/g²,  p1 = 2/(1−g²),  p0 = 1.01·p1·(1+a₁²)/(1−a₁²)
```

**What the proof does not assume.**
- The delay lengths.
- How the gains move: Decay, Swell, Damping and Bloom may change every sample.
- The float rounding direction: rotations, Hadamard scale, LPF `k` and β are all rounded down.

**The bound.**
- The core can never hold more than `p0` times the injected energy (+44 dB worst case at 44.1–192 kHz; loose but proven).
- In practice B8 sees `V` fall monotonically, while the **unweighted** energy rises 28–60 times. That rise is the non-normal transfer, and it is why the weights are needed.

### 2.4 Numbers that matter for the doc

**Over the shipped loop** (table, B3):
- `w(A)` ranges over **0.876–1.229**.
- max_k ‖A^k‖ reaches **9.96 (+20 dB)**.

So a provably stable bloom reverb has `w(A) > 1` and real transient growth.

**Consequences for the doc's claims:**
- The doc's criterion `w(A) ≤ r < 1` is **neither necessary nor sufficient** here.
- The Crouzeix "≤ 2× (+6 dB)" bound applies to `A^k`, not to the FDN.
- The useful certificate is a **diagonal** similarity (stage weights), which commutes with the delays. Crouzeix's `S = H^{1/2}` is a general similarity, which does not.

## 3. Independent validation of the REALTIME_DSP_FINDINGS claims

| Claim | Verdict | Evidence |
|---|---|---|
| Deterministic nonbipartite d = 4 Ramanujan graph at N = 32 | **True** | C32(1, 4), closed-form spectrum (B1). 16 of the 105 circulants C32(a, b) qualify, all with λ* = 2 + √2. |
| "4 multiply-adds per channel" orthogonal scattering on it | **Not as stated** | A symmetric 0/±1 weighing matrix W(32, 4) with zero diagonal has a rectagraph support, whose connected components have ≤ 2⁴ = 16 vertices, so it can't be connected on 32. Shipped: 4 Givens layers, **8 multiplies/channel**, exactly orthogonal. |
| Crouzeix: ‖P[A]‖ ≤ 2 max_{W(A)} ‖P‖ | **True (theorem); applies to v[A] = Σ A^j ⊗ B_j** | ‖A^k‖ ≤ 2 w^k on 24 random non-normal matrices, worst ratio 0.866 (B3). |
| ... therefore an FDN with w(A) ≤ r < 1 is stable for **any unequal delays** | **False** | `diag(z^{−m_i})` does not commute with `A`, so the loop is not of the form `v[A]`. Counterexample: w = 0.95, ‖A‖ = 1.86, delays (1, 7) → ∞; equal delays (3, 3) decay (B4). |
| ... and "guaranteed non-explosion under extreme automation" | **False** | `A1 = [[0, 1.8],[0, 0]]` and `A2 = [[0, 0],[1.8, 0]]` (w = 0.9 each) alternating: ×3.24 per two steps (B4). |
| Non-normal shear + w-normalisation → swell cresting at 80–400 ms | **False** (literal) / **True** (cascade) | Literal: ‖A^k‖ ≤ 1.044, crest at 2 ms. Cascade: crest tracks Swell 80–400 ms (§4). |
| GOE level repulsion removes metallic double poles | **Not validated** | The detuning is implemented. Level statistics are not measurable at n = 32, and the FDN's own modes would need a ~60k-state eigenproblem. Treat as a hypothesis. |
| A 32×32 SDP for `S = H^{1/2}` on a worker thread | **Not needed** | The stage-weight certificate is closed-form. No SDP anywhere. |

## 4. Validation results (`tests/dsp/bloom_validation.cpp`)

| Section | What | Result |
|---|---|---|
| B1 | Graph | spectrum vs closed form 5.9e-15; λ2 = 3.3758 (gap 0.624); λ_min = −3.4142 |
| B2 | Scattering | ‖UᵀU − I‖ = 4.5e-7 (rounded-down floats), ‖U‖ ≤ 1, float `scatter()` == matrix |
| B3 | w machinery, Crouzeix power bound, table | all pass; table == recomputation ≤ 2e-5 |
| B4 | Doc proposal + counterexamples | as §3 |
| B5 | Bloom envelope, 48 kHz, Decay 3 / 6 s, Swell 80–400 | see table below |
| B6 | RT60 0.5–8 s within +0.8 %; damping ratios | as §1 |
| B7 | 2 × 12,000 random extreme blocks (48 / 96 kHz) + 20 s sustained | finite; max \|out\| 181 / 248 at +40 dBFS input (RMS 100) |
| B8 | Certificate at 44.1 / 192 kHz, gains re-randomised every sample | V rose **0** times |
| B9 | Block size | bit-identical (stereo, mono) |
| B10 | Latency 0, Mix 0 bit-exact, bypass, Output −12 dB exact, Width 0 → L == R | pass |
| B11 | Telemetry cadence / ranges / model fields / swellShare 1.00 → 0.00; consumer | pass |
| B12 | Contract | pass |
| B13 | 0 allocs, unprepared pass-through, 44.1–192 kHz at +40 dBFS, re-prepare | pass |
| B14 | CPU | 0.52 / **0.57** / 1.14 % |

**B5 detail** (Decay 3 s; crest = argmax of the energy envelope smoothed over ±crest/8):

| Swell | Ts | crest (model) | depth (model) |
|---|---|---|---|
| 80 ms | 0.152 s | 78 ms (80) | +4.7 dB (+2.0) |
| 160 ms | 0.530 s | 138 ms (160)* | +9.7 dB (+8.2) |
| 250 ms | 1.110 s | 262 ms (250) | +13.5 dB (+12.7) |
| 400 ms | 2.377 s | 412 ms (400) | +18.1 dB (+17.1) |

\* **Long swells crest on a plateau.** The crest is a ~±0.5 dB plateau 100–150 ms wide. B5 therefore requires:
- the model crest lies within 1 dB of the measured maximum (worst: 0.2 dB);
- the smoothed argmax is within max(40 ms, 25 %) of the model;
- the envelope shape error is < 1.5 dB RMS (measured 0.14–0.20).

## 5. Parameter table (for `params.*` in bloom.yui; all numbers, display units)

| HostID | ID | Name | Range | Default | Unit / display | Skew centre | Smoothing |
|---|---|---|---|---|---|---|---|
| 1 | `bloom` | Bloom | 0 – 100 | **70** | "%" (0 = classic hall, 100 = all input through the swell shear; equal power; typed "hall" / "bloom") | linear | 50 ms |
| 2 | `swell_ms` | Swell | 80 – 400 | **200** | "200 ms" (crest time of the swell; typed "0.25 s") | **200 ms** (skew 0.737) | 100 ms |
| 3 | `decay_s` | Decay | 0.3 – 20 | **4.00** | "4.00 s" / "12.5 s" (core RT60; typed "1500 ms") | **3 s** (skew 0.322) | 100 ms (log domain) |
| 4 | `damping` | Damping | 0 – 100 | **35** | "%" (5 kHz RT60 = Decay × (1 − 0.8·Damping)) | linear | 50 ms |
| 5 | `predelay_ms` | Pre-Delay | 0 – 250 | **0** | "ms" (wet only; no latency) | **60 ms** (skew 0.486) | 100 ms (glide) |
| 6 | `low_cut_hz` | Low Cut | 20 – 1000 | **80** | "80 Hz" / "1.00 kHz" (wet input) | **150 Hz** (skew 0.342) | 30 ms |
| 7 | `width` | Width | 0 – 150 | **100** | "%" (wet M/S) | linear | 20 ms |
| 8 | `mix` | Mix | 0 – 100 | **30** | "%" (equal power; 0 % = bit-exact dry) | linear | 20 ms |
| 9 | `output_db` | Output | −24 – +12 | **0** | "dB", `Category::OutputGain` | linear | 20 ms |
| 10 | `bypass` | Bypass | 0 / 1 | **0** | Off / On, `withBypass(true)`, stepped; **bind with `params.bypass >= 0.5`** | — | 20 ms crossfade |

**Contract and state.**
- IDs are permanent, HostID = index + 1, state type `BloomMatrixState` v1, restored by string ID.
- **An ADR is needed to lock this contract** (Neon).

**Interaction to show in the UI.**
- The reachable crest is capped by Decay (≈ 0.15·Decay + 28 ms).
- `swellCrestMs` reports the crest actually achieved. When it is below `swellMs`, dim the Swell value or annotate "limited by Decay".

## 6. Telemetry table (`telemetry.*`, `BloomTelemetryModel`; all 39 names are in both fixtures)

The engine pushes one `BloomTelemetryFrame` (~520 B) every 256 host samples (≈ 188/s at 48 kHz); the GUI drains at 60 Hz.

| Name | Type | Range | Meaning |
|---|---|---|---|
| `sequence` | number | 1… | frame counter |
| `sampleRate` | number | Hz | |
| `bloom`, `damping` | number | 0–1 | smoothed |
| `swellMs` | number | 80–400 | Swell target |
| `decayS` | number | 0.3–20 | smoothed Decay |
| `predelayMs`, `lowCutHz` | number | ms, Hz | smoothed |
| `mix` | number | 0–1 | target |
| `width` | number | 0–1.5 | smoothed |
| `swellRtS` | number | 0.03–20 s | swell-stage RT60 chosen for the Swell target |
| `crestMs` | number | 0… | **predicted crest of the wet envelope for the current Bloom** (0 = no swell: the direct hall dominates) |
| `swellCrestMs` | number | ms | crest of the swell path alone (what Swell asks for, after the Decay cap) |
| `swellDepthDb` | number | dB | predicted crest over the level 20 ms after the first sound (0 hall … +18 long swell) |
| `numericalRadius` | number | 0.88–1.23 | **w(A)** of the per-pass loop matrix (precomputed table) |
| `matrixNorm` | number | ≥ w | ‖A‖₂ |
| `transientGainDb` | number | 0 … +20 | 20·log10 max_k ‖A^k‖: the non-normal transient growth |
| `loopGain` | number | < 1 | largest per-pass gain of any stage: **the live stability margin** |
| `guaranteeDb` | number | ≈ 44 | proven worst-case core-energy gain (constant per rate; show as small print) |
| `swellShare` | number | 0–1 | share of tank output energy still in the swell stages: **the "inhale" meter** (1 just after a hit at Bloom 100 %, → 0 as the core blooms) |
| `inputPeak`, `outputPeak` | number | linear | max over the frames drained this tick |
| `inputRms`, `outputRms`, `wetRms` | number | linear | newest frame (wet = pre-Mix) |
| `wetDb` | number | −120 … | 20·log10 wetRms |
| `bypassed` | number | 0 / 1 | |
| `coreEnergy` | number[32] | 0–1 | per core node, −96…0 dBFS. **Node i is vertex i of C32(1, 4)** |
| `swellEnergy` | number[16] | 0–1 | S0 = 0..7, S1 = 8..15 |
| `bloomCurve` | number[48] | 0–1 | **predicted wet envelope** over 0–1.2 s, −48…0 dB re its max |
| `wetHistory` | number[64] | 0–1 | live wet level per 60 Hz tick, **newest last**, −72…0 dB (≈ 1.07 s window) |
| `inputPeakL/R`, `outputPeakL/R` | number | linear | per-channel peaks since the last tick |
| `activeVoiceOrModeCount` | number | 0–48 | tank nodes above −96 dBFS |
| `live` | boolean | | false 250 ms after the last frame (node energies then fade) |
| `curveMs` | number[48] | 0–1200 | **constant**: time of each `bloomCurve` point |
| `coreNeighbours` | number[128] | 0–31 | **constant**: node i's neighbours at 4i..4i+3 = i+1, i−1, i+4, i−4 (mod 32), the graph's 64 edges |

## 7. Fixtures (`tests/dsp/tools/bloom_gen_models.cpp`)

| | `bloom.models.json` | `bloom_tight.models.json` |
|---|---|---|
| Params | Bloom 100, Swell 250, Decay 5.0, Damping 35, Pre-Delay 0, Low Cut 80, Width 100, Mix 40, Output 0, `"bypass": 0` | Bloom 0, Swell 200, Decay 1.8, Damping 45, Mix 25, others default, `"bypass": 0` |
| Input | E-major open chord strummed at 0.10 s (6 strings, 10 ms apart) + snare | same |
| Captured | tick nearest the predicted crest (0.35 s) | 0.22 s (hall early tail) |
| crestMs / swellDepthDb | **249.7 ms / +12.1 dB** | 0 / +0.7 dB |
| swellShare | 0.73 (still inhaling) | 0.00 |
| w / ‖A‖ / transient | 1.179 / 1.290 / +11.8 dB | 1.156 / 1.262 / +9.4 dB |
| loopGain | 0.974 | 0.965 |
| core nodes lit (> 0.5) / active | 32 / 48 | 32 / 32 |

**Regenerating.**
- Use the three commands in the generator's header comment.
- `dsp/bloom_radius_table.h` is generated by `tests/dsp/tools/bloom_gen_tables.cpp` (2.7 s).

## 8. Notes for Codex Windows (`bloom.yui`)

1. **Entry.**
   - `plugins/bloom_matrix/ui/bloom.yui`, importing `"../../../libs/sousa_ui/yui/controls.yui"`, accent `palette.bloomMatrix` (`#70e0ae`).
   - Until it exists, configure warns and builds the fallback editor.
   - First build: `-DSOUSA_BLOOM_UI_VERIFY=ON` against `bloom.models.json`.
2. **Hero visual: the bloom envelope.**
   - Draw `bloomCurve` on the `curveMs` axis (predicted) with a marker at `crestMs`.
   - Underlay `wetHistory` (live, scrolling).
   - Bloom 0 % gives a falling curve, Bloom 100 % a rising swell.
3. **The Ramanujan tank.**
   - 32 nodes on a circle (vertex i at angle 2πi/32). Edges from `coreNeighbours`: the ±1 ring and the ±4 chords (an 8-point-star pattern).
   - Glow each node by `coreEnergy[i]`.
   - The swell stages are two rings of 8 (`swellEnergy`) feeding inwards. `swellShare` can animate the "inhale" (energy flowing from the swell rings into the core).
4. **Math readouts (small print).**
   - `numericalRadius`, `matrixNorm`, `transientGainDb`, `loopGain` (< 1, the live margin), `guaranteeDb`.
   - Suggested labels: "w(A)", "‖A‖", "non-normal gain", "loop margin".
5. **Swell control.**
   - Show `swellCrestMs` beside the Swell knob.
   - When it is below `swellMs` (short Decay), mark it "limited by Decay".
6. **Editor and link.**
   - The editor is 960 × 600.
   - `sousa_bloom_ui` is linked into the vst3 / au / standalone targets (the Windows fix).
   - No worker threads.

## 9. Not run / open items

- **Not run on this Mac:** CMake configure, the plugin build and link, pluginval, any host, MSVC.
  - The code is standard C++20, and the CMake file mirrors TRIADIC PHANTASM's.
  - The harness overrides every `operator new` / `delete` form, including `std::align_val_t` (`_aligned_malloc` / `_aligned_free` on `_WIN32`).
  - All test loops clamp partial final blocks.
- **YUP syntax check flags.** `build/shx/yupcheck.sh` (git-ignored) lacks two defines that any YUP translation unit needs. Without them even TRIADIC's processor fails, which I used as the control.
  - The flags used here are that script's plus `-DYUP_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DWITH_RIVE_TEXT=1`, with `-Ibuild/shx/gen -isystem build/shx/xsimd_stub`.
  - The stub `build/shx/gen/sousa_bloom_ui.h` is not committed.
- **ADR needed** (Neon):
  - lock the parameter contract (§5);
  - record the findings-doc corrections (§3): the Crouzeix scope (equal delays / fixed matrix), the expander-vs-bloom conflict, and 8 (not 4) multiplies per channel.
- **MSVC /W4** may flag int→float conversions in the harness (warnings, not errors; the harness has no `/WX`).
- **Base Apple Silicon:** CPU not measured there (M4: 0.57 %).
- **Not modulated.** The delays are fixed: delay modulation would void the per-sample energy proof as stated. If chorus-like modulation is wanted later, it needs a passive interpolator (an allpass with |H| = 1) and an extension of the certificate.
- **Damping is first-order.** At 100 % the 500 Hz RT60 drops to ~0.93 × Decay (documented in B6).

## 10. Files

| Path | Change |
|---|---|
| `plugins/bloom_matrix/dsp/bloom_topology.h` | new: C32(1, 4) graph + matchings, Givens scattering, Hadamard-8, shear maps, prime delays, certificate |
| `plugins/bloom_matrix/dsp/bloom_tank.h` | new: 48-line tank, passive damping, per-line gains, energy meters, Lyapunov test hook |
| `plugins/bloom_matrix/dsp/bloom_model.h` | new: energy-flow model, crest table + Swell inversion, predicted envelope |
| `plugins/bloom_matrix/dsp/bloom_engine.h` | new: low cut, pre-delay, Bloom routing, control-rate Decay/Swell/Damping, mix/width/output/bypass, telemetry |
| `plugins/bloom_matrix/dsp/bloom_params.h` | new: 10-parameter contract, text, skew |
| `plugins/bloom_matrix/dsp/bloom_telemetry.h` | new: `BloomTelemetryFrame` |
| `plugins/bloom_matrix/dsp/bloom_analysis.h` | new: offline linear algebra (w(A), ‖A‖, ‖A^k‖, per-pass matrix); tests/tools only |
| `plugins/bloom_matrix/dsp/bloom_radius_table.h` | new, generated: w / ‖A‖ / max_k ‖A^k‖ table |
| `plugins/bloom_matrix/source/bloom_telemetry_consumer.h` | new: framework-free GUI consumer (+ wet history) |
| `plugins/bloom_matrix/source/BloomMatrixProcessor.{h,cpp}` | new: YUP processor + `createPluginProcessor()` |
| `plugins/bloom_matrix/source/BloomMatrixEditor.{h,cpp}` | new: YuiView editor, fallback, hot reload |
| `plugins/bloom_matrix/source/BloomTelemetryModel.{h,cpp}` | new: `telemetry` BindingProvider (39 names) |
| `plugins/bloom_matrix/CMakeLists.txt` | new (`bloom_matrix`, `Susa` / `BlMx`, VST3 + AUv2, `Fx` / `Reverb`) |
| `plugins/bloom_matrix/ui/bloom.models.json`, `bloom_tight.models.json` | new: generated fixtures |
| `CMakeLists.txt` | `SOUSA_PLUGIN_BLOOM_MATRIX` option + subdirectory |
| `tests/CMakeLists.txt` | `bloom_validation` (+ opt-in `bloom_validation_cpu`) |
| `tests/dsp/bloom_validation.cpp` | new: B1–B14 |
| `tests/dsp/tools/bloom_gen_models.cpp`, `bloom_gen_tables.cpp` | new: fixture and table generators |
