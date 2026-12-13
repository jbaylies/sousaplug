# T-017 — 06 SALEM FRACTALIZER: handoff report (Claude Opus, DSP)

Branch `dsp/T-017-salem-fractalizer`. Family 153, accent `palette.salemFractalizer` `#efcc69`.

## 0. Summary (read this first)

- **Math verified, with two corrections to the findings doc.**
  - **The list of quartic Salem detents has exactly two members:** 1.7220838057 (x⁴ − x³ − x² − x + 1) and 1.8832035059 (x⁴ − 2x³ + x² − 2x + 1). There is no "etc." (proof in §1).
  - **The findings-doc formula cos θ = (1 − β − β⁻¹)/2 covers only a = 1.** In general cos θ = (a − β − β⁻¹)/2, so β₂ needs a = 2.
  - **Checked numerically (F1):**
    - the trace identity holds;
    - both detents are Parry numbers: their β-expansions of 1 are eventually periodic, computed in exact arithmetic in Z[β].
- **The findings-doc sound claim does not survive testing.**
  - **No audible change at the Salem detents.** Sweeping β across them produces no measurable change in the literal architecture: sign encoder → β⁻¹ accumulator + unit-circle resonator → sin fold.
  - **The paper's effect only exists far outside the audio range.** The Fourier decay it describes only appears at fold depths ξ ≥ 395 (|ν̂| ≈ 5·10⁻³ there). At ξ ≈ 5·10⁹, ν̂ is 570× to 2·10⁹× above its neighbours. At audio fold depths (ξ ≤ 16), |ν̂| is a smooth function of β through both detents (F2).
- **What does crystallize, measurably:**
  - **Mechanism:** the Galois choir (five pure partials Root·β^k, k = −2…2), intermodulated by the fold. The lattice of its combination tones collapses to rank = deg β.
  - **Strong locks:**
    - golden ratio: 86 lines vs 260/203 at ±0.003;
    - √3: 202 vs 470/466;
    - 3:2: 297 vs 456/448.
  - **The two quartic Salem numbers lock only from rank 5 to rank 4, which is not measurable:** Salem I 519 vs 437/513, Salem II 498 vs 496/433 (F3).
  - The shipped detent catalogue says this honestly: each landmark carries its class (rational, quadratic, Pisot, Salem-4 = Family 153, Salem of higher degree).
- **What ships:**
  - **1-bit β-encoder.** A greedy-sign leaky ΣΔ whose reconstruction is literally a Bernoulli-convolution partial sum Σ ε δ β⁻ʲ (Family 153's object), with an input-proportional step.
  - **Galois choir** with conjugate-phase stereo.
  - **sin wavefolder** with residual ADAA.
  - **4× halfband oversampling** (2× at 88.2/96 kHz, 1× at 176.4/192 kHz).
  - **Magnetic detent** onto 15 algebraic landmarks.
- **Verified properties:**
  - silence in → exactly 0.0 out; no fixed noise floor (bit-exact homogeneity);
  - latency 38 / 31 / 0 samples (≤ 0.87 ms);
  - aliases −108 dBc against −17 dBc for a naive fold;
  - 0.71 % of one core (stereo, 48 kHz);
  - 0 allocations in `process()`;
  - bit-identical output for any block size.
- **Harness:** `tests/dsp/salem_validation.cpp` passes 104/104 checks (F1–F14) under ASan + UBSan with `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`. F15 (CPU) is opt-in.
- **YUP `-Werror` syntax check:** passes for all of `source/*.cpp` in the embedded, fallback and hot-reload configurations.
- **Not run here:** CMake configure/link (the session sandbox refused `cmake`), pluginval, MSVC.

## 1. Mathematical validation (F1, `tests/dsp/tools/salem_explore.cpp` section A)

**Proof of the catalogue:**

1. For P(x) = x⁴ − a x³ + b x² − a x + 1, put y = x + 1/x. Then P(x)/x² = y² − a y + (b − 2).
2. A Salem root β ∈ (1, 2) needs y₁ = β + β⁻¹ ∈ (2, 2.5) and y₂ = a − y₁ = 2 cos θ ∈ (−2, 2). Hence a ∈ {1, 2, 3, 4}.
3. The discriminant a² − 4b + 8 = (2y₁ − a)² must lie in ((4 − a)², (5 − a)²) and must not be a square:

| a | condition | b | β | θ/π | β-expansion of 1 (exact) | interval |
|---|---|---|---|---|---|---|
| 1 | 9 − 4b ∈ (9, 16) | −1 (disc 13) | 1.7220838057 | 0.72581289 | 1(100)^ω — Parry, period 3 | 9.41 st |
| 2 | 12 − 4b ∈ (4, 9) | 1 (disc 8) | 1.8832035059 | 0.56640475 | 1(1100)^ω — Parry, period 4 | 10.96 st |
| 3 | 17 − 4b ∈ (1, 4) | none (17 − 4b ≡ 1 mod 4) | | | | |
| 4 | 24 − 4b ∈ (0, 1) | none | | | | |

**Confirmed numerically:**
- An exhaustive scan over a ∈ [−10, 10], b ∈ [−30, 30] finds exactly these two.
- tr(βⁿ) = βⁿ + β⁻ⁿ + 2 cos nθ ∈ Z for n ≤ 30, with relative error ≤ 3·10⁻¹⁵.
- The findings-doc cos formula gives −0.7071 for β₂; the true value is −0.2071.

Reference landmarks that are not Family 153: plastic 1.3247 (Pisot), supergolden 1.4656, φ 1.6180, tribonacci 1.8393, √2, √3, Lehmer's 1.17628 (a Salem number of degree 10; its singularity is open).

## 2. The findings-doc architecture, tested as stated (F2; `salem_explore` B, C)

| Claim | Test | Result |
|---|---|---|
| Diophantine alignment keeps \|ν̂\| from decaying ⇒ "crystallization" | \|ν̂(ξ)\| = Π\|cos(πξβ⁻ʲ)\| for ξ ∈ [0.5, 16] (fold depths a wavefolder can use), across β₁ ± 0.02 | Smooth: the second difference at the detent is 3·10⁻⁹, the same order as at a generic β. Nothing happens at the detent. |
| The mechanism exists | Paper's multipliers ξ = A_k βⁿ, A_k = β^k − β^-k (k = 11 for β₁: \|z^k − z^-k\| = 0.10) | Real: at n = 30 (ξ = 4.8·10⁹), \|ν̂\| is 1.25·10⁻⁶ at β₁ against 6·10⁻¹⁶ / 2·10⁻⁹ at ±10⁻³ and 3·10⁻¹¹ at 1.70. Even at the smallest such ξ (395), \|ν̂\| = 5.5·10⁻³: a −46 dB DC term of a fold with ~940 folds per unit, i.e. white noise. |
| Sweeping β "abruptly crystallizes the noise floor" | Literal engine (192 kHz; error-feedback sign encoder → β⁻¹ accumulator + r e^{iθ} resonator → sin(π(y + 2g Re w))), spectral flatness 20 Hz–20 kHz, noise and sine inputs, β grid with 0.0025 steps plus ±0.0003…±0.03 around both detents | No signature. Flatness at β₁ is 0.554 against neighbours 0.565 ± 0.012; at β₂ it is 0.565 against 0.561 ± 0.005. The dense sweep's only dips (1.63–1.64, 1.73) are not at detents; they come from the resonator angle hitting low-order rational frequencies. |

**Why it fails:**
- **Asymptotic, measure-zero property.** Singularity of ν_{1/β} is a statement about infinite sign sequences and unbounded frequencies.
- **Finite systems can't see it.** Every finite-precision, finite-time audio quantity is a continuous function of β, so nothing can jump at a single algebraic β.
- **The unit-circle resonator angle is ultrasonic.** At 4× oversampling it sits at 0.363·fs₄ₓ ≈ 70 kHz.

## 3. What does crystallize, and why the design changed (F3; `salem_explore` D)

**The combination-tone lattice.**
- A fold of a chord with partials F·β^k (k = −2…2) produces combination tones F·Σ n_k β^k.
- These form a lattice of rank deg β (at most 5).
- At an algebraic β, distinct integer vectors land on the same frequency: lines merge and beating stops. That is a finite-time, exactly measurable "lock".
- Its strength falls with the degree:
  - rationals (rank 1: one harmonic series);
  - quadratics (rank 2);
  - cubics (rank 3);
  - quartic Salems (rank 4 — barely different from the generic rank 5).

**Idealized test (hard sign of 5 unit sines, F = 220 Hz, lines within 40 dB):**
- φ: 460 lines vs 1406 at φ + 0.002.
- 3/2: 589 lines.
- β₁: 2006 lines vs 2108 at generic 1.70. No lock.
- β₁ + 0.01 = 1.7321: 881 lines. This is √3 = 1.73205, which does lock.

**Shipped engine (F3; sine on the Root, Crush 70, Fold 60, Crystal 100, Ring 2 s; lines within 30 dB, 40 Hz–4 kHz):**

| Landmark | β | On the landmark | β ∓ 0.003 | Ratio | Verdict |
|---|---|---|---|---|---|
| 3:2 | 1.5000000 | 297 | 456 / 448 | 0.66 | locks |
| Golden (Pisot) | 1.6180340 | 86 | 260 / 203 | 0.42 | locks hard |
| √3 | 1.7320508 | 202 | 470 / 466 | 0.43 | locks hard |
| Salem I (Family 153) | 1.7220838 | 519 | 437 / 513 | 1.19 | no lock |
| Salem II (Family 153) | 1.8832035 | 498 | 496 / 433 | 1.15 | no lock |

**Design consequences:**
1. **Pure choir partials.**
   - First prototype: noise-rung resonators. They measured no lock anywhere (flatness 0.21–0.22 flat across every landmark), because their partials are narrowband noise and smear the lattice.
   - Shipped instead: phase-coherent phasors, voiced by the input envelope.
2. **The detent catalogue covers every class that actually locks,** with the class published so the UI can be truthful. The Family 153 detents are kept and highlighted as the plugin's signature: there the reciprocal quartic is exactly integral and the constellation is the true Galois orbit.
3. **For a product decision (ADR):** the most dramatic, honest "dust → choir" demo is a sweep into Golden or 3:2, not into Salem I. I kept the default β = Salem I, the brief's family identity, and generated a third fixture `salem_lock.models.json` at Golden so the UI can show a real lock.

## 4. Shipped architecture (`plugins/salem_fractalizer/dsp/`)

```
in ─┬──────────────────────────── dry delay (= latency) ────────────────────────────┐
    └ sanitise ─ halfband ↑M ─ env (1/80 ms) ─ 1-bit β-encoder ─ crushed = x + blend(y − x) ─┐ │
                        Galois choir: 5 phasors Root·β^k, amp = env (5 ms / Ring), ±kθ·Spread/2 ┤ │
                        fold u = crushed + Crystal·choir → sin(πAu)/min(πA,1), residual ADAA1 ┘ │
      ─ halfband ↓M ─ DC block 5 Hz ─ equal-power Mix ◄─────────────────────────────────────────┘
      ─ Output ─ bypass crossfade 20 ms (to the latency-aligned dry)
```

- **1-bit β-encoder:**
  - ε = sgn(x − y/β), then y ← y/β + ε·c(1 − 1/β)·env.
  - y is a Bernoulli-convolution partial sum steered by the input.
  - β near 1 behaves like a delta modulator (smooth, slope-overload "tape").
  - β = 2 behaves like binary-weighted crunch.
  - Crush 0–50 % blends the reconstruction in at c = 1.25; Crush 50–100 % raises the step c from 1.25 to 4.
- **Clean silence:**
  - The step is ∝ env, so digital silence gives exactly 0.0 out.
  - Any residual idle toggling is at fs₄ₓ/2 and is removed by the decimator.
  - The engine is positively homogeneous at Fold 0: input × 2⁻¹⁴ gives output × 2⁻¹⁴ bit-exactly. The "noise floor" is part of the signal and never a fixed hiss.
- **Galois choir:**
  - Voice k at Root·β^k, phase-continuous under any β/Root automation.
  - Left channel reads Re(z e^{−ikθ·Spread/2}); right reads e^{+ikθ·Spread/2}.
  - θ is the unit-circle conjugate of β's reciprocal quartic, so the stereo image is the Galois action. Spread 100 % gives L/R correlation 0.24.
  - Level: RMS = 0.7·env at Crystal 100 %; release T60 = Ring.
- **Fold:**
  - A = 3·Fold^1.5; Fold 0 is the exact identity (no droop, no half-sample delay).
  - First-order ADAA applies only to the residual f − u. Its antiderivative is written as 2 sin²(·)/(πA·min(πA,1)) − u²/2, so there is no cancellation at small A.
  - It is re-anchored whenever A changes (control rate).
- **Oversampling and latency:**
  - Halfband up+down pairs delay by 2J − 3/2 samples of their base rate. One alignment sample at the internal rate makes the total an integer.
  - Under 64 kHz: 4× (J = 16 and J = 8 stages), latency **38**.
  - 64–128 kHz: 2×, **31**.
  - 176.4/192 kHz: 1×, **0**.
  - `getLatencySamples()` reports it from `prepareToPlay`.
- **Detent magnet (`applyDetent`):**
  - Capture radius 0.006, or 45 % of the gap to the nearest landmark (plastic/4:3 → 0.0039, Salem I/√3 → 0.0045).
  - At Detent s, offsets |d| ≤ 0.6·s·r land exactly on the landmark; the rest is stretched linearly back to r.
  - Continuous, monotone, identity outside every window.
  - The knob target is snapped first, then smoothed in the log domain (30 ms), so a capture glides.
- **Real-time safety:** no allocation, locks or I/O in `process()` (F14). Block-size invariant (F10). NaN/Inf never reach the wet path, and the mixed path treats a non-finite dry sample as 0. Mix 0 % and bypass pass the input bit-exactly.

## 5. Parameters (`params.*`, HostID = index + 1)

| HostID | `params.*` id | Name | Range | Default | Skew centre | Display | Smoothing |
|---|---|---|---|---|---|---|---|
| 1 | `beta` | Beta | 1.05 – 2.00 | 1.7220838 (Salem I) | linear | `1.7221` (also parses `salem1`, `salem2`, `phi`) | 30 ms, log, after the magnet |
| 2 | `detent` | Detent | 0 – 100 % | 50 | linear | `50%` | none (shapes the target) |
| 3 | `crush` | Crush | 0 – 100 % | 70 | linear | `70%` | 20 ms |
| 4 | `fold` | Fold | 0 – 100 % | 40 | linear | `40%` | 20 ms (control rate) |
| 5 | `crystal` | Crystal | 0 – 100 % | 50 | linear | `50%` | 20 ms |
| 6 | `root_hz` | Root | 40 – 1000 Hz | 220 | 200 Hz (skew 0.371) | `220 Hz A3` (parses `A3`, `c#4`, `Bb2`, `0.5 kHz`) | 30 ms, log |
| 7 | `ring_ms` | Ring | 50 – 4000 ms | 800 | 600 ms (skew 0.329) | `800 ms` / `1.20 s` | 50 ms |
| 8 | `spread` | Spread | 0 – 100 % | 50 | linear | `50%` | 30 ms |
| 9 | `mix` | Mix | 0 – 100 % | 100 | linear | `100%` | 20 ms, equal power |
| 10 | `output_db` | Output | −24 – +12 dB | 0 | linear | `0.0 dB` | 20 ms (OutputGain category) |
| 11 | `bypass` | Bypass | 0 / 1 | 0 | stepped | `Off` / `On` | 20 ms crossfade (host bypass parameter) |

State: DataTree `SalemFractalizerState` v1, restored by string ID with safe defaults. AU subtype `SlFr`, manufacturer `Susa`, VST3 `Fx|Distortion`.

**About `PLUGIN_MANUFACTURER_CODE`:** YUP has no such keyword (see `cmake/plugins/yup_plugin_args.cmake`). An unknown keyword falls into `UNPARSED_ARGUMENTS`. The manufacturer code is `PLUGIN_AU_MANUFACTURER "Susa"`, as in every suite plugin. `sousa_salem_ui` is linked directly into `salem_fractalizer_vst3_plugin`, `salem_fractalizer_au_plugin` and `salem_fractalizer_standalone_plugin`.

## 6. Telemetry (`telemetry.*`, `SalemTelemetryModel`; frame every 256 host samples, published at 60 Hz)

| Name | Type | Meaning / range |
|---|---|---|
| `sequence` | number | frame counter |
| `sampleRate`, `latencySamples`, `oversampling` | number | host rate; latency (38/31/0); 4/2/1 |
| `betaKnob` | number | Beta parameter (before the magnet) |
| `beta` | number | effective β the engine plays (after magnet + glide) |
| `lambda` | number | 1/β: the Bernoulli-convolution contraction |
| `detent`, `crush`, `fold`, `crystal`, `spread`, `mix` | number | 0..1 (smoothed; `mix` = target) |
| `foldDepth` | number | A in sin(πAu), 0..3 |
| `rootHz`, `ringMs` | number | smoothed |
| `landmarkIndex` | number | nearest landmark, index into the static arrays (0..14) |
| `landmarkBeta`, `landmarkOffset` | number | its β; β − landmarkBeta |
| `landmarkClass` | number | 0 rational, 1 quadratic, 2 Pisot, 3 **Salem-4 (Family 153)**, 4 Salem deg > 4 |
| `lock` | number | (1 − \|offset\|/captureRadius)², 0..1; 1 = exactly on |
| `captured` | number | 1 when the magnet holds β exactly on the landmark |
| `quarticA`, `quarticB` | number | reciprocal quartic x⁴ − a x³ + b x² − a x + 1 read off β (a = 1 below β₁, 2 above β₂, linear between) |
| `salemResidual` | number | \|a − round a\| + \|b − round b\|; 0 ⇔ integral (Salem) quartic: only at β₁, β₂ |
| `cosTheta`, `theta` | number | unit-circle conjugates e^{±iθ}, θ ∈ [0, π] |
| `rootRe[4]`, `rootIm[4]` | array | constellation: β, 1/β, e^{+iθ}, e^{−iθ} |
| `voiceHz[5]` | array | Root·β^k, k = −2..2 |
| `voiceLevel[5]` | array | choir voice RMS, 0..1 over −72..0 dBFS (equal across voices) |
| `bitDensity` | number | share of +1 bits (left encoder), ~0.5 on zero-mean input |
| `dustRms`, `dustDb` | number | 1-bit reconstruction error y − x (left, internal rate) |
| `inputPeak`, `outputPeak`, `inputRms`, `outputRms`, `wetRms`, `wetDb` | number | levels (peaks max-accumulated per tick) |
| `bypassed` | number | 0/1 |
| `spectrum[48]` | array | wet, 30 Hz–16 kHz log bands (max bin), 0..1 over −96..0 dB; refreshed every 4 frames |
| `histogram[32]` | array | encoder state y/(c·env) over [−1, 1], peak-normalised: the finite-time Bernoulli convolution |
| `foldCurve[33]` | array | f(u)/1.5 at u = −1.5..1.5 (identity spans −1..1) |
| `bits[64]` | array | last 64 sign bits (left, internal rate), 0/1, **oldest first** |
| `wetHistory[64]` | array | wet level 0..1 over −72..0 dB, newest last |
| `betaHistory[64]` | array | effective β per tick, newest last (trail for the detent ruler) |
| `inputPeakL/R`, `outputPeakL/R` | number | per-channel meters (exchanged per tick) |
| `activeVoiceOrModeCount` | number | sounding choir voices 0..5 |
| `live` | boolean | false 250 ms after the last frame (spectrum / histogram / voices fade) |
| `landmarkBetas[15]`, `landmarkClasses[15]`, `landmarkNames[15]` (strings), `captureRadii[15]` | array | static catalogue |
| `spectrumHz[48]` | array | static band centres |

**Fixtures (real engine runs, `tests/dsp/tools/salem_gen_models.cpp`; A pad + kick, captured at 0.80 s; all `"bypass": 0`):**
- **`salem.models.json`:**
  - Settings: knob 1.7224, Detent 100, Crush 60, Fold 45, Crystal 70, Ring 1.2 s, Spread 60.
  - Result: captured on Salem I; a = 1, b = −1, residual 4·10⁻¹⁶; θ = 2.2802; bits 0.489; dust −21.3 dB; wet −5.7 dB.
- **`salem_dust.models.json`:**
  - Settings: β 1.7900, Detent 0, Crush 85, Fold 55, Crystal 35, Ring 600 ms.
  - Result: nearest landmark Tribonacci at 0.049, lock 0; a = 1.4215, b = −0.1775, residual 0.60; dust −16.3 dB.
- **`salem_lock.models.json`** (extra):
  - Settings: knob 1.6184, Detent 100, Crystal 80, Fold 60, Ring 2 s.
  - Result: captured on Golden (class Pisot), a genuine lattice lock; residual 0.24 (not a Salem quartic).

## 7. Validation (`tests/dsp/salem_validation.cpp`, 104/104)

| Section | What | Result |
|---|---|---|
| F1 | Exhaustive Salem scan; landmark polynomials (\|P\| < 10⁻¹⁴·scale); trace identity n ≤ 30; exact β-expansions; reciprocal quartic integral only at β₁, β₂ | pass |
| F2 | \|ν̂\| smooth at ξ ≤ 16; paper mechanism ≥ 100× at ξ = 4.8·10⁹ but < 1 % at ξ = 395; literal engine \|z\| < 3 at both detents | pass (claims refuted as audio claims) |
| F3 | Choir lattice locks at 3:2 / Golden / √3 (ratio < 0.75); no lock at Salem I / II (ratio > 0.85) | pass (0.66 / 0.42 / 0.43; 1.19 / 1.15) |
| F4 | Magnet: identity at 0, monotone, continuous, exact capture; engine glides onto β₁ exactly | pass |
| F5 | Digital silence → 0.0 (4 β × 3 settings); release < −120 dBFS at 3 × Ring (−161 dBFS), exact 0 after 6.0 s; homogeneity bit-exact | pass |
| F6 | Fold 100 % (A = 3), 4.1 kHz sine: worst non-harmonic −108.4 dBc (naive 1× fold −17.2 dBc) | pass |
| F7 | Latency 38/31/0 (≤ 0.87 ms); impulse peak exactly at the latency; transparent path ≡ delayed input; Mix 0 bit-exact delayed dry | pass |
| F8 | DC removed (mean < 10⁻³); Spread 0 ⇒ L ≡ R; Spread 100 ⇒ corr 0.24, balanced; mono ≡ stereo-left | pass |
| F9 | 10,000 randomly automated blocks with +40 dBFS bursts: finite, \|out\| ≤ 2.7 × recent peak; NaN/±Inf input → finite output; β swept 1.05 ↔ 2 at 10 Hz adds no clicks (max step 0.129 vs 0.140 static) | pass |
| F10 | Bit-identical for blocks 1 / 3 / 64 / 512 / random with 60 automation events (stereo + mono) | pass |
| F11 | Parameter and host bypass: bit-exact delayed dry after 20 ms, no added step, un-bypass; Output −6 dB → −6.00 | pass |
| F12 | Cadence (375 frames / 2 s), ranges, constellation on the unit circle, β·β⁻¹ = 1, trace = a; consumer (bits, histories, live timeout, fade, discard) | pass |
| F13 | 11 params, HostIDs, IDs, parse / format round trips (notes, `salem1/2`, `phi`), skew centres | pass |
| F14 | 0 allocations in 2000 automated `process()` calls; unprepared pass-through; 44.1–192 kHz at +40 dBFS finite; re-prepare 44.1 → 96 → 192 → 48 | pass |
| F15 | CPU (opt-in, label `benchmark`): stereo, 512-sample blocks, Apple Silicon, `-O2` | 0.66 % @ 44.1, **0.71 % @ 48**, 0.87 % @ 96 kHz (two runs: ±0.01) |

**MSVC readiness:**
- `_WIN32` `_aligned_malloc` / `_aligned_free` overrides for every `std::align_val_t` form of `operator new`/`delete`.
- Every render loop clamps its final partial block. ASan caught one unclamped test loop, which is fixed.
- No `M_PI`, no `__int128`, no VLAs in the harness.
- Note: the research tool `salem_explore.cpp` uses `__int128` (Clang/GCC only) and is not registered in CMake.

**Build commands:**
```
clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include tests/dsp/salem_validation.cpp -o salem_validation && ./salem_validation
```
`ctest -R salem_validation` runs F1–F14. `-DSOUSA_DSP_BENCHMARKS=ON` adds `salem_validation_cpu` (F15).

## 8. UI guidance for Codex Windows (`salem.yui`, 960 × 600, accent `#efcc69`)

1. **Galois constellation (hero, left).**
   - Draw the complex plane with the unit circle.
   - Plot `rootRe/rootIm`: β and 1/β on the real axis (β outside the circle, 1/β inside), e^{±iθ} on the circle.
   - When `salemResidual` < 10⁻⁶ (only Salem I/II), the four points snap gold and the polynomial x⁴ − a x³ + b x² − a x + 1 prints with integer coefficients.
   - Elsewhere, print b live with decimals (`quarticB`) so the user watches it drift through non-integers. That is the honest picture of "becoming Salem".
2. **Detent ruler (below the Beta knob).**
   - Horizontal 1.05–2.00, ticks at `landmarkBetas` coloured by `landmarkClasses`: Salem-4 in `#efcc69` (labelled "Family 153"), Pisot pale gold, rational white, quadratic grey, Lehmer dim.
   - Show the capture windows (`captureRadii`) as faint brackets.
   - Show the `betaHistory` trail as a short comet. `captured` lights the tick.
   - `lock` drives a glow; reserve a stronger "crystal" glow for classes 0–2, which really lock.
   - Name `landmarkNames[landmarkIndex]`.
3. **Spectrum (right, top).**
   - `spectrum[48]` at `spectrumHz`, log-x.
   - Overlay the five `voiceHz` as accent lines with `voiceLevel` alpha.
   - In `salem_lock` the folded lattice shows as sparse clean lines; in `salem_dust` it is denser.
4. **Fold transfer (right, bottom-left).** `foldCurve[33]` over u ∈ [−1.5, 1.5] with the identity diagonal ghosted.
5. **1-bit tape (bottom strip).** `bits[64]` as a scrolling ±1 square-wave or punch-tape row (oldest left), with `bitDensity` as a small gauge.
6. **Bernoulli-convolution histogram (bottom-right).**
   - `histogram[32]` as a vertical bar "fractal dust" plot over [−1, 1], with label "ν₁/β (finite-time)".
   - Do not claim the Salem histogram is visibly different from its neighbours: at this resolution it is not.
7. **Knobs:** Beta (large, with the ruler), Detent, Crush, Fold, Crystal, Root (note-aware text), Ring, Spread, Mix, Output, Bypass.
8. **Copy suggestions:**
   - "Salem detents: x⁴ − x³ − x² − x + 1 and x⁴ − 2x³ + x² − 2x + 1, the only quartic Salem numbers below 2."
   - "Crystal locks are strongest at low-degree landmarks."

## 9. Not run / open items

- **Not run:** CMake configure and link of the plugin and the standalone test project (the sandbox refused `cmake`), pluginval, MSVC/Windows CTest, host latency-compensation checks.
- **ADR proposals:**
  - lock the 11-parameter contract and the latency values;
  - decide the default β (Salem I for family identity vs Golden for the most dramatic first impression);
  - consider renaming "Salem detents" to "algebraic detents" in marketing, with Family 153 as the signature pair.
- **Possible follow-up:** optional per-voice Galois weights, plus a "Root follows input pitch" mode. With the input on the Root, the lattice includes the input and the locks above apply to it.

## 10. Files

- `plugins/salem_fractalizer/dsp/`
  - `salem_params.h`: contract.
  - `salem_landmarks.h`: catalogue, magnet, reciprocal quartic.
  - `salem_engine.h`: engine.
  - `salem_telemetry.h`: frame.
- `plugins/salem_fractalizer/source/`: `SalemFractalizerProcessor.{h,cpp}`, `SalemFractalizerEditor.{h,cpp}`, `SalemTelemetryModel.{h,cpp}`, `salem_telemetry_consumer.h`.
- `plugins/salem_fractalizer/CMakeLists.txt`; root `CMakeLists.txt` (`SOUSA_PLUGIN_SALEM_FRACTALIZER`).
- `plugins/salem_fractalizer/ui/`: `salem.models.json`, `salem_dust.models.json`, `salem_lock.models.json`.
- `tests/dsp/salem_validation.cpp` (registered in `tests/CMakeLists.txt`).
- `tests/dsp/tools/`:
  - `salem_explore.cpp`: research, sections A–D.
  - `salem_gen_models.cpp`: fixtures.
