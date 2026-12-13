# T-001 Handoff — IGNITION (Family 143) DSP Feasibility Report

- **Author:** Claude Opus (DSP Lead) · **Branch:** `dsp/T-001-ignition-validation` · **Date:** 2026-12-12
- **Deliverables:**
  - `plugins/ignition/dsp/quintic_lienard.h`: header-only C++20 core (ZDF trapezoid, safeguarded Newton, warp compensation, quench, uniqueness clamp)
  - `plugins/ignition/dsp/ignition_telemetry.h`: proposed telemetry frame (trivially copyable, 520 B)
  - `tests/dsp/ignition_validation.cpp`: standalone self-checking harness (T1–T9)

> **Evidence status — please read first.** This session's permission settings blocked running *any*
> binary (`clang++`, `c++`, `python3`, even `uname`), and the session was non-interactive, so nobody
> could approve them. So **everything marked _Proven_ below is a closed-form derivation**
> (fully written out, independent of the brief). Anything marked **PENDING-RUN** is a quantitative
> prediction that the harness checks but that has **not been executed yet**. No numbers in this report
> came from a test run. To execute (≈ 10–30 s):
>
> ```sh
> clang++ -std=c++20 -O2 -I. tests/dsp/ignition_validation.cpp -o /tmp/ignition_validation && /tmp/ignition_validation
> ```
> The harness also hasn't been compiled. I reviewed it carefully, but expect possible trivial compile fixes on first build.

---

## 0. Verdict on the research brief's claims

| Brief claim | Verdict | Section |
|---|---|---|
| Averaged displacement `Q(s,0) = −πs²(s²−1)(s²−4)`, slopes `6π`, `−48π` | ✅ **Correct** (re-derived) | §1.1 |
| α₁ = r₁²r₂², α₃ = 4/3(r₁²+r₂²), α₅ = 8/5 places cycles at r₁, r₂ | ✅ **Correct to first order**; error is **O(ε²)** (proven, stronger than the brief needed) | §1.1–1.2 |
| "Exact" r₁ / r₂ | ⚠️ Only as ε→0. Finite-ε drift is O(ε²); size PENDING-RUN (T2) | §1.2 |
| "Fat, tube-saturated", "guitar-amp harmonically rich" singing orbit | ❌ **False in the regime where r₁/r₂ are accurate.** The latched tone is a near-pure sine: THD ≈ **0.60 ε** (brief units), i.e. 0.6 % at ε = 0.01 | §1.3 |
| Ghost notes get "lush, clean resonant filtering" independently of threshold | ❌ **Coupled.** Sub-threshold Q = 1/(ε r₁² r₂²). Threshold, ring time, and latch speed are not independent | §1.4 |
| `g_in·u(t)` input | ❌ **Pitch-dependent threshold** (∝ f₀, ~40 dB spread 50 Hz→5 kHz). Fix: scale input by ω₀ | §1.5 |
| Quench = "collapse r₁ → r₂ saddle-node, drone evaporates instantly" | ❌ **Does not quench.** r₁ = r₂ leaves a semi-stable cycle that *keeps singing*; r₁ > r₂ just swaps labels. Correct mechanism: add linear damping κ > Δ. Release is **not** instant near the saddle-node (bottleneck ∝ 1/√(κ−Δ)) | §1.6 |
| "No 3rd/4th parasitic cycle can ever appear under parameter modulation" | ⚠️ Overstated. The theorem covers the **autonomous continuous** system only, not forced, modulated, or discretised systems. For small ε, plain averaging already gives exactly ≤ 2 cycles | §1.7 |
| ZDF trapezoid, 1-D Newton, 0.0 ms latency | ✅ **Sound, with a uniqueness condition the brief omits**: with the brief's coefficients the implicit equation has **3 roots** for ε > 0.235 near f₀ = fs/4. The normalised design below is provably unique | §2.2 |
| "Converges in 2–3 iterations, ~25 FLOPs/sample" | ⚠️ Iterations plausible (PENDING-RUN T3). FLOPs **undercounted ~3×** (≈ 70–80 + 3 divides) | §2.3, §4 |
| `< 0.3 %` CPU for 24 modes | ⚠️ **Only with a SIMD voice-interleaved bank.** Naive scalar per-voice loops are latency-bound, est. **5–10 %** (PENDING-RUN T9) | §4 |
| Oversampling not mentioned | ✅ **Core needs none** for μ ≤ ~0.1 (harmonics ≤ −50 dBc). Aliasing risk moves to the proposed post-waveshaper | §2.6 |

**Bottom line:** IGNITION is mathematically sound and very feasible, and it's a good first vertical slice.
The brief's *sonic* promises need two engineering additions that are not in Family 143: an ω₀-scaled input
and a separate harmonic "Color" stage. Quench also needs to be redesigned. All three fixes are cheap.

---

## 1. Continuous-time mathematics

Model (normalised time τ = ω₀t; the brief's equations are exactly this after the substitution):

  ẋ = y − f(x) + g·u,  ẏ = −x,  f(x) = a₁x − a₃x³ + a₅x⁵ (ε folded into the aᵢ)

### 1.1 Averaging integral — *Proven*
With x = s sin τ and ∫sin² = π, ∫sin⁴ = 3π/4, ∫sin⁶ = 5π/8:

  ∫₀^{2π} x f(x) dτ = π s² (a₁ − ¾a₃s² + ⅝a₅s⁴).

Write ⅝a₅ = μ (so the brief's α₅ = 8/5 is μ = ε). Matching roots S = s² ∈ {r₁², r₂²}:

  **a₅ = 8μ/5, a₃ = (4/3)μ(r₁²+r₂²), a₁ = μ(r₁²r₂² + κ)**

  ⇒ averaged amplitude flow **ds/dτ = −(μ/2)·s·[(s²−r₁²)(s²−r₂²) + κ]**  (κ = quench term, §1.6)

At (r₁,r₂,μ) = (1,2,ε) this is exactly the paper's `4x − 20/3x³ + 8/5x⁵`, with Q_s(1) = 6π and Q_s(2) = −48π ✔.
Signs: s<r₁ decays (origin stable), r₁<s<r₂ grows, s>r₂ decays ⇒ bistable ✔. (Harness T1 checks the
integral numerically to 1e-12 for six parameter sets.)

**Normalisation used from here on: r₂ = 1, ρ = r₁/r₂ ∈ (0,1), μ = nonlinear rate per radian.**
(The brief's (r₁,r₂) = (1,2) at ε corresponds to ρ = ½ and μ = 16ε after rescaling x → x/2, so ε = 0.1 is
already μ = 1.6, which is deep in the relaxation regime.)

### 1.2 Accuracy of the cycle placement — *Proven: error is O(μ²), not O(μ)*
For **any** F, if (x(t), y(t)) solves the system with parameter ε, then (x(−t), −y(−t)) solves it with −ε.
That reflection preserves max|x|, mean radius and period. Each cycle branch is unique near μ = 0 (by the
implicit function theorem, since Q_s ≠ 0), so the amplitude Aᵢ(μ) is **even** in μ, which gives
**Aᵢ = rᵢ + O(μ²)**, and similarly the pitch shift is O(μ²). Harness T2 checks that the error ratio
e(0.1)/e(0.033) ≈ 9.
**PENDING-RUN (T2):** the actual drift table vs μ ∈ [0.001, 3], and where (if anywhere) the inner cycle
disappears. My expectation: < 0.5 % for μ ≤ 0.1 and noticeable drift by μ ≈ 0.3–1. I recommend capping the
user range at **μ ≤ 0.2**.

### 1.3 Harmonic content of the latched tone — *Proven (first order)*
x'' + x = −d/dτ f(x). Forcing the sin 3τ / sin 5τ components of f(s sin τ) through 1/(n²−1) gives

  H₃/H₁ = μ|2ρ²−1| / 16,  H₅/H₁ = μ/48  (normalised design; only odd harmonics)
  Brief units (1,2,ε): H₃/H₁ = ε/2, H₅/H₁ = ε/3 ⇒ **THD ≈ 0.60 ε**.

At ρ = ½ and μ = 0.05: H₃ = −56 dBc, H₅ = −60 dBc. **In the accurate regime the singing orbit is a
sine wave.** "Tube/guitar-amp richness" only appears in the relaxation regime (μ ≳ 1), where r₁/r₂ are no
longer where you set them. (Curiosity: at ρ = 1/√2 the 3rd harmonic cancels at first order.)
**Engineering fix:** keep the core in the accurate, near-sinusoidal regime and add a post-core **Color**
waveshaper (asymmetric tanh/poly, ADAA or 2× OS). The core still governs *when* a voice sings and the
Color stage governs *how it sounds*. Harness T2/T5 verify the H₃/H₅ predictions to ±2 dB.

### 1.4 Threshold / ring / latch-speed coupling — *Proven*
Linearising at the origin: x'' + a₁x' + x = 0 ⇒ **sub-threshold Q = 1/a₁ = 1/(μ(ρ²+κ))**.
Given the degree-5 constraint, (μ, ρ) fix all three coefficients, so ring time cannot be set independently.
Examples: ρ = 0.5, μ = 0.05 ⇒ Q = 80; ρ = 0.1, μ = 0.05 ⇒ Q = 2000. **Deep state-space thresholds force
very high sub-threshold Q.** Fix: don't express the user's threshold through ρ. Use the input gain instead
(§1.5) and keep ρ ∈ [0.25, 0.85] as a "Hysteresis/character" control.

### 1.5 Input scaling and the ignition threshold — *Proven*
The brief adds g_in·u to dx/dt in *real* time. Its resonant gain is then g/(a₁ω₀), so the input level
needed to ignite scales ∝ f₀: about **40 dB** between 50 Hz and 5 kHz. In Chord mode the low voices would
latch first, every time. **Fix:** inject in τ-time (g·ω₀·u), which the prototype does. The steady-tone
threshold is then pitch-independent and has a closed form (first-order averaging, phase-locked drive):

  **U_th = (μ/g) · Φ(ρ,κ),  Φ = max_{0<s<s_in} s[(ρ²−s²)(1−s²) − κ]**,
  attained at s*² = [3(1+ρ²) − √(9(1+ρ²)² − 20(ρ²+κ))]/10. (Small ρ: Φ ≈ 0.385ρ³, i.e. U_th ≈ 0.385·ρ/(g·Q).)

ρ = ½ gives Φ = 0.04434. This lets the plugin expose **Ignite Threshold in dBFS** directly:
g = μΦ(ρ,0)/U_th. Harness T7 checks that a sine at 0.85·U_th never latches and one at 1.15·U_th does.
Transient (click) ignition depends on the transient's spectral energy near f₀ and is
intentionally not given a closed form.

### 1.6 Quench — *Proven: the brief's mechanism does not quench*
The design is **symmetric in r₁, r₂**. At r₁ = r₂ the averaged flow is −(μ/2)s(s²−r²)² ≤ 0, a
**semi-stable** cycle that a latched voice keeps riding (it keeps singing). Pushing "r₁ past r₂" just
relabels the two cycles. The real saddle-node is reached by adding κ to a₁ (pure extra linear damping):
cycles at S = m ± √(Δ−κ), with m = (r₁²+r₂²)/2 and Δ = ((r₂²−r₁²)/2)². **They annihilate at κ = Δ.**
Just past it, a ghost bottleneck slows the release:

  release ≈ **1 / (2μ m √(κ−Δ)) cycles**. Example: ρ = ½, μ = 0.05, κ−Δ = 0.01Δ gives ~430 cycles (≈1 s at 440 Hz).

So "evaporates instantly" is false near the bifurcation. **Proposed Quench curve:** 0–50 % ramps κ to Δ
(the drone becomes fragile). 50–100 % adds κ up to κ_kill = 0.55/μ (≈ −60 dB in ~4 cycles). κ only adds
positive slope to f′, so it can never break solver uniqueness. Harness T8 tabulates measured vs predicted
release.

### 1.7 Scope of the Family 143 theorem
"At most two limit cycles" holds for the **autonomous, continuous** system with deg F ≤ 5, for every ε.
It says nothing about a forced system (any input), time-varying parameters, or the discrete map we actually
run. For small μ, first-order averaging alone already gives ≤ 2 cycles (the averaged polynomial is quadratic
in S). The theorem's real added value is the large-μ regime (no extra relaxation cycles), which is exactly
the regime I recommend not exposing. It's still a great story for marketing, but it's not a safety guarantee
for the DSP.

---

## 2. Discretisation

### 2.1 Scheme
Trapezoid in τ with prewarped step 2k, k = tan(πf₀/fs). Substituting y₁ = y₀ − k(x₀+x₁) gives one scalar
quintic per sample:

  **R(x₁) = (1+k²)x₁ + k f(x₁) − b = 0**, b = (1−k²)x₀ + 2ky₀ − k f(x₀) + k g (u₀+u₁)

The undamped part is a Cayley rotation by exactly ω₀T, so the small-signal pitch is exact at all f₀, and
|z| is preserved under pitch glides (a latched voice keeps its level when retuned).

### 2.2 Root uniqueness — *Proven; brief misses this*
R′ = 1+k² + k f′(x), and min f′ = a₁ − 9a₃²/(20a₅) = **μ[κ − (r₁⁴+r₂⁴)/2]**. Since k/(1+k²) ≤ ½,

  **unique root for every f₀  ⇐  μ[(r₁⁴+r₂⁴)/2 − κ] < 2.**

- **Brief's coefficients:** min f′ = −8.5ε ⇒ uniqueness fails for **ε > 0.235** in a band around f₀ = fs/4.
  At ε = 0.3, f₀ = fs/4 the map has **3 real roots** (T4 exhibits them). The "ZDF filter" is then ill-posed:
  Newton picks a root depending on its initial guess, which causes clicks and hysteresis artifacts.
- **Normalised design (r₂ = 1):** the condition is μ(1+ρ⁴)/2 < 2, so **every μ ≤ 2 is safe**. With warp
  compensation (§2.4) it becomes μ·θ·(1+ρ⁴)/2 < 2 (θ = ω₀T), still safe for μ ≤ 0.5 up to 16 kHz at 44.1k.
  The prototype also enforces R′ ≥ 0.1(1+k²) by a closed-form μ clamp, as a belt-and-braces guard.

### 2.3 Solver — safeguarded Newton with a *provable* bracket
- Predictor: f linearised at x₀. Its denominator 1+k²+kf′(x₀) ≥ margin > 0, so it never divides by ~0.
- Bracket: R′ ≥ margin ⇒ root ∈ [xₙ − |R|/margin, xₙ + |R|/margin]. Newton steps that leave it are replaced
  by bisection, so the solver **cannot diverge or produce NaN** for any finite state/input.
- Non-finite input is sanitised to 0; a non-finite state resets; |x|,|y| < 1e-15 snaps to exact 0
  (the "−∞ dB silence" claim, and no denormals).
- Expected 1–3 iterations at audio-rate step sizes (quadratic convergence from an O(k²) predictor).
  **PENDING-RUN (T3/T4):** mean and max iterations across 44.1/48/96 kHz × 20 Hz–16 kHz, plus 960k random
  stress trials (states ±8, spikes ±1000, μ up to 1, float and double), with zero non-finite outputs.

### 2.4 Discrete cycle placement — *Proven (first order): trapezoid preserves r₁, r₂ at every pitch*
Per step, Δ|z|² = −k(x₀+x₁)(f₀+f₁). For a sampled orbit x = s sin(φ+nθ) and any monomial xᵐ,
⟨(a+b)(aᵐ+bᵐ)⟩ = 2⟨sin^{m+1}⟩(1+cos θ). That's the **same factor for every power**. So the discrete
averaged polynomial is the continuous one times k(1+cos θ) = sin θ, versus θ in continuous time:
- **Roots (r₁, r₂) are unchanged at any f₀/fs.** Only the rates scale by sin θ/θ (0.41 at 16 kHz/48k).
- The input-drive term scales by the same factor, so U_th is also unchanged.
- **Warp compensation:** multiply μ and g by θ/sin θ (prototype default `compensateWarp = true`).
  Without it, high voices ring and bloom ~2.4× slower than designed.
- Caveat: exact for f₀ < fs/7 (≥ 7 samples per cycle, degree-6 products). Above that, sample-grid aliasing
  of the damping product gives an O(μ) phase-dependent term. Expect small radius ripple and weak locking to
  rational f₀/fs. **PENDING-RUN (T3)** measures radius error vs the continuous reference and the pitch error
  in cents.

### 2.5 Large transients: trapezoid is A-stable but not L-stable
A huge spike drives |x| to where k·f′(x) ≫ 1, and then x₁ ≈ −x₀: **Nyquist-rate chatter** that decays only
slowly (step ≈ 1/(4kμx³) per sample). This is inaudible as a tone but large in amplitude, and it can trip
downstream limiters and meters. Mitigation (cheap, also musical): **soft-clip the input before the core**,
e.g. 2·tanh(u/2) after drive, so the per-sample kick is bounded. If chatter still matters, use a TR-BDF2
step only when |x| > 2r₂. **PENDING-RUN (T6)** compares spikes of 1…1000 with and without the clip.

### 2.6 Aliasing & oversampling
The x³/x⁵ products sit in the **damping path inside the resonator**, so generated harmonics are attenuated
by 1/(n²−1)·n: H₃ ≈ μ/32 and H₅ ≈ μ/48 (ρ = ½). At 48 kHz, H₅ folds back for f₀ > 4.8 kHz and H₃ for
f₀ > 8 kHz, at about −50…−60 dBc for μ = 0.05. A fold landing close to f₀ gets resonator gain of a few dB.
**Recommendation: run the core at 1× (0 latency, no OS) for μ ≤ 0.1.** Offer 2× only if Bloom goes above ~0.1
with f₀ > 5 kHz. The real aliasing source is the proposed Color waveshaper, which should use 1st-order ADAA
(0 latency) or a 2× minimum-phase polyphase IIR (~1–3 samples of group delay).
**PENDING-RUN (T5):** worst alias dBc at 1×/2×/4× (ideal decimation) for f₀ = 1–15 kHz, μ ∈ {0.05, 0.3}.
The check asserts < −40 dBc at 1× for μ ≤ 0.05.

---

## 3. Proposed parameter contract (for Neon to lock)

The engine maps (Threshold, Hysteresis, Bloom, Quench) → (g, ρ, μ, κ) using the closed forms above. Each
user knob therefore does one perceptual thing, and the coupling in §1.4 stays hidden.

| HostID | String ID | Name | Range / values | Default | Skew / unit | Smoothing | Modes |
|---:|---|---|---|---|---|---|---|
| 1 | `mode` | Mode | {Single, Chord} | Single | choice | 20 ms output crossfade | both |
| 2 | `freq` | Frequency | 20 – 16 000 Hz (clamped ≤ 0.45 fs) | 110 Hz | log; Hz | 20 ms in log₂ domain | Single |
| 3 | `ignite_db` | Ignite Threshold | −60 – 0 dBFS | −24 dBFS | linear dB | 30 ms | both |
| 4 | `hysteresis` | Hysteresis | 0 – 100 % → ρ = 0.85·(0.25/0.85)^(p) | 50 % (ρ ≈ 0.46) | % | 50 ms | both |
| 5 | `bloom` | Bloom | μ = 0.005 – 0.2 | 0.03 | log | 50 ms | both |
| 6 | `quench` | Quench | 0 – 100 % (§1.6 curve; 50 % = saddle-node) | 0 % | % | 5 ms | both |
| 7 | `color` | Color | 0 – 100 % post-core ADAA waveshaper | 25 % | % | 20 ms | both |
| 8 | `output_db` | Output | −48 – +12 dB (r₂ = 1 ↦ −12 dBFS at 0 dB) | 0 dB | dB | 20 ms | both |
| 9 | `mix` | Mix | 0 – 100 % (dry is 0-latency aligned) | 100 % | % | 20 ms | both |
| 10 | `voices` | Voices | 1 – 24 | 6 | int | — (new voices start at rest) | Chord |
| 11 | `chord_source` | Chord Source | {MIDI held notes, Root+Scale} | MIDI | choice | — | Chord |
| 12 | `chord_root` | Root | C … B | C | choice | — | Chord |
| 13 | `chord_scale` | Scale | {Maj, Min, Maj7, Min7, Major, Minor, Pentatonic, Chromatic} | Min7 | choice | — | Chord |
| 14 | `chord_octave` | Base Octave | 0 – 6 | 2 | int | — | Chord |
| 15 | `chord_spread` | Spread | 1 – 4 octaves | 2 | int | — | Chord |
| 16 | `bypass` | Bypass | host bypass (`withBypass(true)`) | off | bool | 10 ms crossfade | both |

Notes:
- Chord voices share all non-chord params. Output is scaled by 1/√(latched voices + 1) to avoid summed
  overload, and per-voice retuning glides at 20 ms (|z| is preserved, §2.1).
- Coefficients are recomputed per 16-sample sub-block from smoothed values. tan/sin cost is negligible
  at that rate.
- Derived read-outs for the GUI (not parameters): sub-threshold Q = 1/(μρ²) and quench saddle-node position.
- Stereo: Single mode runs an independent voice per channel. Chord mode runs the bank on L+R by default.
  A stereo bank doubles CPU and should be decided by product (open question).

## 4. CPU

Per voice-sample: f/f′ at x₀ (~8), b (~7), predictor (~6 + div), and per Newton iteration ~18 flops + div.
With 2 iterations that's **≈ 70–80 flops + 3 divides** (the brief says ~25). Scalar code that loops over
voices on the outside is latency-bound by the dependent divide/FMA chain. I estimate 25–50 ns/voice-sample
on M-series, i.e. **~5–10 % of one core for 24 voices stereo at 48 kHz.** The `< 0.3 %` target needs a
**structure-of-arrays bank** (voices on SIMD lanes, 4×NEON / 8×AVX2, fixed 2 Newton iterations with a
masked residual check and rare scalar fallback, reciprocal-estimate + 1 NR refinement for the divide).
My estimate for that is ~0.5–1 ns/voice-sample ≈ 0.1–0.3 %. **PENDING-RUN (T9)** measures the naive scalar
reference only. The SIMD bank is a follow-up task (I'd budget **1 %** in the plan until it's measured).

## 5. Telemetry proposal

`plugins/ignition/dsp/ignition_telemetry.h` → `IgnitionTelemetryFrame` (520 bytes, trivially copyable,
standard layout), pushed via `sousa::LockFreeTelemetryRing<IgnitionTelemetryFrame, 64>` once every
**256 samples**, independent of host block size (188 frames/s at 48k; the GUI drains all frames each 60 fps
paint; 64 slots ≈ 170 ms of slack at 96k).

| Field | Purpose |
|---|---|
| `sequence` | drop detection |
| `sampleRate`, `rho`, `quench`, `quenchSaddleNode` | draw the r₁ ring (radius ρ), r₂ ring (= 1), quench marker |
| `inputPeak`, `outputPeak` | frame peaks (the shared `MeteringSnapshot` still carries host meters) |
| `mode`, `numVoices`, `focusVoice` | layout |
| `latchedMask`, `aboveThresholdMask`, `ignitionEventMask`, `releaseEventMask` | 24-bit masks: steady state + one-shot "ignite/release flash" events that can't be missed between paints |
| `traceX[32]`, `traceY[32]` | focus voice (x, y), every 8th sample, normalised r₂ = 1 |
| `voiceRadius[24]`, `voiceFreqHz[24]`, `voiceState[24]` | chord lattice view (`Silent/Resonating/Igniting/Latched/Quenching`) |

A useful property for the GUI: decimated (x, y) samples **always lie on the true orbit**, so the phase
portrait is exact at any f₀. Only the trail order becomes stroboscopic at high pitch. A matching
`ignition.models.json` fixture should be authored under `plugins/ignition/` (outside my allowed paths, so
I'll write it on request).

## 6. Recommendations & next steps

1. **Run the harness** (one command above) and paste the output into this report. Any CHECK failure is a
   finding, not a nuisance. I'll own fixes.
2. **Lock** the §3 parameters and §5 telemetry once T2/T5/T9 confirm: (a) μ cap = 0.2, (b) no core
   oversampling, (c) CPU budget.
3. Follow-up DSP tasks: SIMD SoA voice bank + benchmark; Color waveshaper with ADAA; input soft-clip;
   parameter-smoothing & sample-accurate automation tests; `*.models.json` fixture.
4. Product/marketing copy: change "exact r₁/r₂ + roaring harmonics" to "provably bistable latch + Color
   stage". Change "instant Quench" to "Quench (fast above 50 %)".

### Open questions for Antigravity Neon
- Chord mode stereo: mono-sum bank (24 voices) or per-channel (48 voice-solves/sample)?
- Is a post-core Color stage acceptable within the IGNITION concept (it's outside Family 143's math)?
- I need permission to run `clang++` in `/tmp`, which this session lacked, to close the PENDING-RUN items.
