# T-002 Handoff — IGNITION solver polish, 24-voice SIMD bank, Color stage, models fixture

- **Author:** Claude Opus (DSP Lead) · **Branch:** `dsp/T-001-ignition-validation` · **Date:** 2026-12-13
- **Hardware / toolchain:** Apple M4, Apple clang, `-std=c++20 -O2 -Wall -Wextra` (no `-march`), **0 warnings**
- **Result:** `ignition_validation` **277 / 277** checks · `ignition_bank_validation` **83 / 83** checks
- **24-voice SIMD bank: 0.47 % of one M4 core at 48 kHz** (4.0 ns per voice-sample), 0.55 % including Color

| File | What |
|---|---|
| `plugins/ignition/dsp/quintic_lienard.h` | Solver fixed and factored out (`ImplicitCoeffs`, `computeImplicitCoeffs`, `solveImplicit`); scalar voice is now a thin wrapper and the test oracle |
| `plugins/ignition/dsp/ignition_voice_bank.h` | **New.** 24-voice SoA SIMD bank, contract mapping, smoothing, panning, gain comp, soft clip, telemetry producer |
| `plugins/ignition/dsp/ignition_telemetry.h` | Layout unchanged (520 B, locked). Comments only: ring capacity 64, `VoiceState` thresholds (§2.4) |
| `libs/sousa_dsp/include/sousa_dsp/simd4.h` | **New.** Portable 4-lane float (`F4`/`M4`): GNU vector extensions → NEON / SSE; plain-array fallback for MSVC |
| `libs/sousa_dsp/include/sousa_dsp/adaa_shaper.h` | **New.** `AsymTanhADAA` Color waveshaper (1st-order ADAA, 0 latency) |
| `plugins/ignition/ui/ignition.models.json` | **New.** Fixture: 16 params + every telemetry field, generated from a real bank run |
| `tests/dsp/ignition_validation.cpp` | T3 rewritten, new T3b, T4 histogram; section filter (`… T3 T4`) |
| `tests/dsp/ignition_bank_validation.cpp`, `tests/dsp/dsp_test_util.h` | **New.** T10–T15 (bank, gain/pan/quench, soft clip, Color, telemetry, CPU) |

---

## 0. Acceptance criteria

| Criterion | Result |
|---|---|
| Normal audio-rate solves converge in ≤ 4 iterations | **Max 4, mean 1.0–3.0, 0 bisections**, over 44.1/48/96 kHz × 20 Hz–16 kHz (T3). Bank: max 2 vector corrections and 0 scalar fallbacks in a 24-voice musical run (T10) |
| Stress trials converge cleanly | **0 / 960 000 unconverged** (was 30 456 + 25 952), 0 non-finite, 0 bisections, max 7 iterations (T4). Bank under hostile input: 0 non-finite, **0 scalar fallbacks** (T10) |
| Document f0 > fs/7 behaviour | Locking happens **only at f0/fs ∈ {1/6, 1/4, 1/3}** (proof and tongue widths in §1.3). T3 asserts accordingly |
| 24-voice SoA SIMD bank, stereo panning, 1/√(latched+1), 16-sample sub-blocks | Done (§2). **Bit-identical output for host blocks 1/7/16/64/333/4096** with automation (T10) |
| 1st-order ADAA Color, input tanh soft clip | Done (§4, §2.6). Color 0 % is a bit-exact bypass. ADAA cuts aliasing by 6–20 dB. Spikes up to ×1000 cause 0 samples of Nyquist chatter |
| Measured 24-voice SIMD CPU | **0.465 % of one M4 core @ 48 kHz** (§3) |
| `ignition.models.json` | Done (§5), matching the T-003 `IGNITION_UI_SPEC.md` paths |

---

## 1. Solver (T3 / T4 findings)

### 1.1 Diagnosis
- **T3 low f0 (13–16 iterations, even though the mean was 1.0–1.8):** traced to x² = 3a₃/(10a₅). That point is where f′ is minimal, so R′(x) equals `margin` exactly; it is also an inflection of f, so R″ = 0. The T-001 a-priori bracket `xn ± |r|/margin` is therefore *exactly tight* there, and the perfect Newton step lands on the bracket edge. The test `xNext < hi` was strict, so rounding rejected that step. The solver then degraded into 16 pure bisections that each halve the residual (trace: r = 8.8e-11 → 5.4e-15 over 14 steps). It happens once per pass through that x, which is why the mean stayed low while the max hit the cap.
- **T4 stress (~30 k unconverged):** three separate causes.
  1. The tolerance ignored the k|f(x)| term, which dominates R's rounding floor for |x| ≈ 8.
  2. **Nyquist-chatter states (x₁ ≈ −x₀ at k ≈ 4–9):** the predictor lands near 0, where R′ is smallest. Newton overshoots to |x| ≈ 400–900, then converges *linearly* at 4/5 per step on the x⁵ branch (16 steps reach only |x| ≈ 30). The a-priori bracket was ±10⁶, so bisection never triggered.
  3. Bracket updates assigned `hi = xn` instead of `hi = min(hi, xn)`, which discarded tighter bounds.
- **T3 inner radius "nan" at 20 Hz** was not a solver failure. The T-001 harness skipped the separatrix search below 100 Hz to save runtime and printed `nan`. It now runs: 0.500002, matching the continuous reference to 1e-11.

### 1.2 Fix (shared by the scalar voice and the SIMD bank)
`solveImplicit` is safeguarded Newton with three brackets and three cheap rules:
1. **A priori**, widened ×2, with inclusive edges: |x* − xn| ≤ 2|R(xn)|/margin.
2. **Free sign bracket:** R(0) = −b and R is increasing, so sign(x*) = sign(b).
3. **Far-field root bound**, applied only if the predictor bracket is wider than 0.25·(1+|xn|), with a restart from ±B:
   |x*| ≤ min( |b|/φ_min , max( √(2a₃/a₅), (2|b|/(k a₅))^{1/5} ) ).
   *Proof.* Write R(x)+b = x·φ(x) with φ = A + k(a₁ − a₃x² + a₅x⁴).
   - Minimising over x² gives φ ≥ φ_min = A + k·min(0, a₁ − a₃²/(4a₅)). This is ≥ margin > 0 because 1/4 < 9/20. Hence |x*| = |b|/φ(x*) ≤ |b|/φ_min.
   - For x² ≥ 2a₃/a₅, a₅x⁴ − a₃x² ≥ a₅x⁴/2, so φ ≥ k a₅ x⁴/2 (since a₁ ≥ 0). Therefore |b| ≥ k a₅|x*|⁵/2, which gives the second bound. ∎
   - R″ = 2kx(10a₅x² − 3a₃) > 0 beyond √(0.3a₃/a₅) < B, so Newton started from the outside descends monotonically.
   - The bound costs one `pow` and runs only on this path.
- **Edge step:** if Newton exits through a bracket edge that has never been evaluated, step onto that edge once; otherwise bisect. This was needed on the locked fs/4 orbit, where the root sits at ~1e-14 right on the free edge x = 0 and concave Newton overshoots it by a hair every sample.
- **Collapsed bracket ⇒ converged.** The slow-progress (rtsafe) bisection rule applies only after 2 corrections, because at large k the early steps are legitimately pre-quadratic.
- **Scale-aware tolerances:** |R| ≤ 32ε(A|x| + k|f(x)| + |b|), or a relative correction ≤ 32ε.

Measured iteration histograms (480 k trials each; T4):
- double: 1:651 · 2:16 952 · 3:28 448 · 4:17 467 · 5:363 301 · 6:52 683 · 7:498
- float: max 6

The 5–7 iteration cases are the absurd states (|x| ≈ 8 r₂ with Nyquist chatter). Normal orbits take ≤ 4 (T3).

### 1.3 Grid locking above fs/7: exactly three points, f0/fs ∈ {1/6, 1/4, 1/3}
**Why only these three.** The per-step energy change is k(x₀+x₁)(f(x₀)+f(x₁)). On a sampled orbit x = s·sin(φ+nθ) it contains only **even** harmonics of the phase, up to 6θ (f is odd, degree 5). Averaging over n removes the harmonic e^{i2j(φ+nθ)} unless 2jθ ≡ 0 (mod 2π). With j ≤ 3 and θ ≤ 0.9π, the only solutions are θ ∈ {π/3, π/2, 2π/3}. Everywhere else, including 1/5, 1/7, 2/7, 3/8 and 2/9, the T-001 §2.4 averaging result holds exactly at first order. Measured (T3b):
- radius within 2e-4 and pitch within 0.16 c at μ = 0.05
- higher-order residue at μ = 0.2: radius within 3e-3, pitch within 2.4 c

**At the three points** the damping depends on the orbit phase, so the phase locks to the sample grid (T3b, fs 48 k, ρ 0.5):

| | fs/6, fs/3 | fs/4 |
|---|---|---|
| Level, tongue centre | **+0.59 dB** (r = 1.0708) | **−0.66 dB** (r = 0.9273) |
| Pitch inside tongue | pulled exactly to the rational | same |
| Tongue half-width, μ = 0.05 | 3–10 c | 3–10 c |
| Tongue half-width, μ = 0.2 | 10–30 c | 10–30 c |
| Worst case near tongue | — | secondary locked branch at **+2.3 dB** (+3 c, μ 0.05); just outside, ≈ 2.5 dB p-p amplitude ripple (+10 c) |

**Where this happens:**
- 44.1 k: 7350 / 11 025 / 14 700 Hz
- 48 k: 8000 / 12 000 / 16 000 Hz
- 96 k: 16 000 Hz only

The nearest 12-TET (A440) notes are ≥ 21 c away from all of these. At the default Bloom (μ ≤ 0.05, tongue < 10 c), **chord voices never lock**. At μ = 0.2, or with Single mode's continuous Frequency knob, a voice above 7.35 kHz can lock: ≤ 0.7 dB level shift and a pitch pull ≤ the tongue width (≤ 2.3 dB on the rare secondary branch).

**Recommendation:** accept and document. This is inherent to a 1× core (ADR-006) and confined to three narrow bands above 7.35 kHz. If product objects, the cheap mitigation is to scale μ down for voices within ±30 c of the three points, since tongue width ∝ μ. Avoid oversampling the core, which would break 0 latency.

T3 now asserts:
- ±1 % radius and ±0.5 c pitch everywhere except within 50 c of the three points
- |level| < 0.7 dB at the points
- T3b asserts the full tongue behaviour

### 1.4 Retrospective correction to T-001 §2.5
With the fixed solver, the unclipped ×1000 spike in T6 settles in **6 samples (peak 6.6), not 1336 (peak 14.1)**. Most of the "Nyquist chatter" reported in T-001 was the old solver failing in the far field: an inaccurate x₁ injects energy. The trapezoid's lack of L-stability is real but small. The soft clip is still worthwhile (peak 1.13 and 0 settle samples, in T6 and through the bank in T12).

---

## 2. 24-voice SoA SIMD bank (`IgnitionVoiceBank`)

### 2.1 Structure
- 24 voices = 6 groups × 4 float lanes (`sousa::dsp::F4`).
- State (x, y, u_prev), per-lane coefficients (including precomputed 3c₃, 5c₅, 1−k², 2k), pans and input weights are all SoA `std::array`s. The bank is 4.5 KB with **no heap**.
- Per sample and group: predictor, brackets 1–3, then ≤ 8 masked vector corrections implementing exactly the §1.2 rules with lane masks. Lanes still unconverged go to the scalar `solveImplicit` (measured 0 in both normal and hostile runs).
- Fully inactive groups are skipped.

### 2.2 Contract mapping and smoothing (`mapping::designFor`)

| Control | Physics | Smoother |
|---|---|---|
| Ignite Threshold (dB) | g = μ·Φ(ρ)/U_th, Φ(ρ) = U_th(μ=1, g=1, κ=0) | 30 ms |
| Hysteresis h | ρ = 0.85·(0.25/0.85)^h | 50 ms |
| Bloom | μ = clamp(0.005, 0.2) | 50 ms |
| Quench q | q ≤ ½: κ = Δ·2q. q > ½: κ = Δ + (0.55/μ − Δ)·t², t = 2q−1 | 5 ms |
| Voice pitch | log₂ glide | 20 ms |

All one-pole smoothers run per 16-sample sub-block, and coefficients are recomputed only when something moved. Measured through the bank (T11):
- κ_kill reaches −60 dB in **3.95 cycles** (predicted 3.9).
- A 0 → 100 % Quench jump through the 5 ms smoother takes 8.4 cycles at 440 Hz (19 ms).

### 2.3 Routing and panning
- **Chord:** every voice gets (L+R)/2. Pans use equal power (cos/sin), with an **alternating fan** so neighbouring pitches sit on opposite sides: even voices fill the left half, odd voices the right, width ±0.7. Width is an internal constant, not a contract parameter.
- **Single:** voice 0 = L in → L out, voice 1 = R in → R out (zero leakage, T11), constant gain 1/√2 so one latched voice has the same level in both modes.
- **Voice count:** new voices start at rest. Removed voices stop receiving input, fade with the 20 ms pan ramp, are cut at −80 dB (~185 ms) and reset. Their group stops being processed.

### 2.4 Latch semantics and gain compensation (refinements, please acknowledge)
- **"Latched" tracks the current singing cycle.** Below the saddle node, Quench moves the attracting cycle inward to r_out = √(m + √(Δ−κ)), with m = (1+ρ²)/2. The measured values are 0.9414 and 0.8556 vs predicted 0.9406 and 0.8548.
  - A fixed "r ≥ 0.9" rule would show a still-singing voice as *Igniting* and drop it from gain comp.
  - Latched is now r ≥ 0.9·r_out(κ). Past the saddle no cycle exists, so voices above r₁ are *Quenching*.
  - At Quench 0 this is identical to the T-001 definition.
- **Gain compensation:** 1/√(L+1), with **L = Σ min(1, r_v²)**.
  - This equals the ADR-006 latched count whenever voices are latched (r ≈ 1) or silent: T11 measures 1.0000 / 0.7072 / 0.5774 / 0.4473 / 0.3334 for 0/1/2/4/8.
  - It stays continuous through transitions. A hard count would jump the gain from 1/3 to 1 when Quench crosses the saddle while 8 voices are still ringing (+9.5 dB pump).
  - Measured: the release envelope never exceeds the steady chord level (T11).

### 2.5 Sub-blocking and host-block independence
Control updates happen on a fixed 16-sample grid counted in **absolute samples**. Pan and gain move by per-sample linear ramps that snap exactly at sub-block ends. Output is therefore **bit-identical for any host block size**, provided automation events are applied at the same sample positions (T10: blocks 1, 7, 16, 64, 333, 4096 vs 512). The processor should split host blocks at automation-event offsets, or accept the 16-sample control granularity (≤ 0.33 ms at 48 k).

### 2.6 Input soft clip
`2·tanh_pade(u/2)`, with tanh_pade(z) = z(27+z²)/(27+9z²) on |z| ≤ 3, ±1 beyond:
- C¹, monotone, |out| ≤ 2
- max |tanh_pade − tanh| = 0.0235
- −0.16 dB at −6 dBFS
- NaN/Inf → 0
- 2 divides per sample instead of 2 `tanh` calls

### 2.7 Telemetry production
- One `IgnitionTelemetryFrame` every 256 absolute samples via `tryPush` (never blocks).
- Masks and events are evaluated at 16-sample resolution; events are OR-ed over the frame.
- `voiceRadius` = frame maximum. The trace is the focus voice's (x, y) every 8th absolute sample.
- Unassigned slots report 0 Hz.
- T14: 187 frames/s at 48 kHz, no sequence gaps, ignition of the driven voice reported with no spurious events, trace points within the frame-max radius.

### 2.8 Equivalence to the scalar oracle (T10)
24 voices, 55 Hz–14 kHz plus 12 kHz (locked fs/4), 1 s of chord partials plus noise bursts, compared against 24 × `QuinticLienardCore<double>`:
- max |x_simd − x_ref| = 1.95e-2 (float phase drift on the 10.9 kHz lane)
- max |r_simd − r_ref| = 1.7e-3
- **identical latch states**
- mean vector corrections 0.73 per group-sample, max 2

---

## 3. CPU (T15; M4, `-O2`, best of 3 × 10 s, 256-sample blocks, ⅓ of voices latched, noise input)

| Configuration | ns / sample | ns / voice-sample | % of one core @ 48 k |
|---|---:|---:|---:|
| **Chord, 24 voices** | 96.8 | 4.03 | **0.465 %** (≈ 0.93 % @ 96 k) |
| Chord, 24 voices + Color (L/R) | 114.1 | 4.75 | 0.548 % |
| Chord, 12 voices | 44.2 | 3.68 | 0.212 % |
| Chord, 6 voices (default) | 27.5 | 4.59 | 0.132 % |
| Single (2 voices) + Color | 35.6 | — | 0.171 % |
| *Scalar reference, same robust solver (T9), float* | — | 20.9 | 2.41 % for 24 mono voices |

- **SIMD speedup is 5.2× per voice.** `-O3` gives the same numbers as `-O2`. Color costs ≈ 17 ns/sample stereo (0.08 %).
- **Loop order matters.** Group-outer/sample-inner measured 5.7 ns (0.66 %), and that path is *latency-bound*. One group-sample is a dependent chain of 2 divides plus ~6 polynomial evaluations, about 70 cycles. Sample-outer/group-inner lets the out-of-order core overlap the 6 independent group chains: 4.0 ns.
- **Tried and rejected:** an unconditional first correction, intended to remove a coin-flip branch, was 20 % slower because the extra divide sits on the critical path.
- **Versus my T-001 estimate:** I estimated 0.5–1 ns/voice-sample; the measured 4 ns comes from that latency chain. The budget is still met with 2× headroom against the 1 % plan line.
- **If more is ever needed:**
  1. 8 voices per group (2 interleaved F4s) to double the independent chains
  2. `vrecpe` + 1 Newton–Raphson step in place of `fdiv`
  3. Skip lanes exactly at rest with zero input
- **Not measured yet:** x86 (SSE path compiles from the same code), base M1/M2, and Windows/MSVC fallback speed.

---

## 4. Color stage (`sousa::dsp::AsymTanhADAA`)

y = x + c·HPF₁₀Hz( ADAA₁[ W − id ](x) ), where W(x) = [tanh(d x + β) − t]/S, d = 1+5c, t = tanh β = 0.2c, and S normalises the mean peak at |x| = 1.

**Why ADAA only the residual W − id.** 1st-order ADAA of the identity is the 2-tap average: a half-sample delay and −3 dB at fs/4. With voices up to 16 kHz that droop would be audible and would not null against dry. All the harmonics live in W − id, so alias suppression is unchanged. The result is 0 latency, a **bit-exact bypass at c = 0**, and DC blocking only on the residual.

**Automation:** shape changes are applied at 16-sample boundaries, and the stored antiderivative is recomputed at each change so the difference quotient never mixes two shapes. The sweep shows no spikes. The ill-conditioned branch (|Δx| < 1e-5) uses the midpoint.

Measured on a unit sine at 48 kHz (tones chosen off fs submultiples so aliases fall between harmonics):

| f0 | Color | H2 / H3 dBc | worst alias, naive → ADAA |
|---|---|---|---|
| 1234 Hz | 50 % | −36.8 / −17.1 | −95 → −101 |
| 5003 Hz | 50 % | −37.3 / −18.8 | −33 → −45 |
| 7919 Hz | 50 % / 100 % | −38.1 / −22.0 | −25 → −46 / −16 → −35 |
| 10 987 Hz | 100 % | −32.1 / — | −10 → −22 |

DC after blocker < 2e-14.

**Caveat for product:** at full Color, tones above ~8 kHz still alias at −22 to −35 dBc (unit amplitude; real chord levels sit 3–10 dB lower). If that is too dirty, options are 2nd-order ADAA, or 2× minimum-phase IIR oversampling *of the Color stage only* (~1–2 samples group delay).

---

## 5. `plugins/ignition/ui/ignition.models.json`

**Format** follows Codex macOS's `docs/IGNITION_UI_SPEC.md` (commit `5b423a7`):
- top-level `params` (all 16, permanent string IDs)
- `telemetry` (every frame field except `reserved`, fixed-length arrays of 32 / 24)
- the `MeteringSnapshot` projections (`inputPeakL/R`, `outputPeakL/R`, `activeVoiceOrModeCount`)

**Values come from a real bank run**, not hand-typed: Chord, C Min7, octave 2, spread 2, 6 voices, default dynamics, frame `sequence` 521.
- Voices 0 and 2 Latched; voice 1 *Igniting* with its ignition event in this frame (`ignitionEventMask` = 2); voices 3–5 Resonating; slots 6–23 empty (0 Hz, Silent).
- The focus-0 trace lies on the unit orbit.

**Units used:**
- Hz, dB and μ raw
- percentages 0–100 (hysteresis, quench, color, mix)
- choices as zero-based indices
- bypass as a bool

Codex: if the processor stores fractions instead, rescale the four percentage fields. This is a single fixture. The scene variants in the spec (sweeps, 24-voice masks, gaps) can be derived from it, or I can generate them from the bank on request.

## 6. How to run (repo root)
```sh
clang++ -std=c++20 -O2 -Wall -Wextra -I. tests/dsp/ignition_validation.cpp -o /tmp/ignition_validation
clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include \
    tests/dsp/ignition_bank_validation.cpp -o /tmp/ignition_bank_validation
/tmp/ignition_validation && /tmp/ignition_bank_validation   # ~3 min total; optional section args, e.g. T15
```

## 7. For Antigravity Neon
1. **Please acknowledge the two refinements in §2.4**: latch threshold tracks r_out(κ), and gain comp uses an energy-weighted L. Both are identical to ADR-006 in steady state and fix real transition artefacts. Telemetry layout is unchanged.
2. **Please confirm the fs/6, fs/4, fs/3 policy:** accept and document (recommended), or apply the μ-scaling mitigation (§1.3).
3. **CTest registration** is outside my allowed paths (`tests/CMakeLists.txt`). Suggested:
   ```cmake
   add_executable (ignition_validation dsp/ignition_validation.cpp)
   target_include_directories (ignition_validation PRIVATE ${PROJECT_SOURCE_DIR})
   add_executable (ignition_bank_validation dsp/ignition_bank_validation.cpp)
   target_include_directories (ignition_bank_validation PRIVATE ${PROJECT_SOURCE_DIR})
   target_link_libraries (ignition_bank_validation PRIVATE sousa::dsp)
   add_test (NAME ignition_validation COMMAND ignition_validation)
   add_test (NAME ignition_bank_validation COMMAND ignition_bank_validation)
   ```
4. **Next DSP tasks:**
   - processor integration (YUP parameters, Output/Mix/Bypass crossfades, MeteringSnapshot)
   - the chord voice allocator (MIDI held notes; Root+Scale/Octave/Spread → `setVoiceFrequency`)
   - sample-accurate automation splitting
   - an x86/Windows CPU run
5. **No third-party code or assets** were added. Everything is original GPL-3.0-or-later.
