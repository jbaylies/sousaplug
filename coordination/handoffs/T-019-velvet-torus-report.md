# T-019 — 07 VELVET TORUS & THORP BUTTERFLY: handoff report (Claude Opus, DSP)

Branch `dsp/T-019-velvet-torus`. Families 144 + 238, accent `palette.velvetTorus` `#d5a2ff`.

## 0. Summary (read this first)

- **Zero pitch warble is real, and now provable, but only after one design change to the findings-doc architecture.**
  - **As literally described, the architecture is not pitch-free.** Fixed single taps + a time-varying unitary mix, measured on the prototype at defaults with a 440 Hz sine at 100 % wet:
    - 0.27 c rms / 0.83 c p99;
    - up to 18 c p99 with phase slips at aggressive settings.
  - **Why:** the gains move, so the phase of Σ wⱼ(t)·e^{−iωdⱼ} moves too. It is much better than Doppler, but it is not zero.
  - **Shipped fix:** every line is read at a **symmetric pair of fixed integer taps D ± δⱼ** around one common centre D. The shuffled path's response is then
    - H(ω, t) = e^{−iωD} · Σⱼ wⱼ(t)·√2·cos(ωδⱼ): a **real** number times a fixed phase;
    - at every frequency and every instant.
  - **Consequence:** a steady sine of any pitch comes out as A(t)·sin(ω(t − D)), which is pure AM. Its phase stays constant to rounding (W3: |Im|/|H| ≤ 3.4·10⁻¹⁰ over 6400 probes).
- **Strobe-tuner measurements** (axis phase, 100 ms window, 30 s, 100 % wet), against a classic chorus:

  | Input | VELVET p99 | Classic chorus (0.5 Hz, ±1.7 ms) |
  |---|---|---|
  | 110 Hz | 0.009 c | 9.25 c |
  | 440 Hz | 0.00004 c | 9.25 c |
  | 1760 Hz | 0.000 c | 9.26 c |
  | 7040 Hz | 0.000 c | 9.22 c |

  - Piano-like chord: every resolvable partial ≤ 0.023 c.
  - Long-term pitch: |mean| ≤ 2·10⁻⁶ c.
- **What is not zero (measured, reported):**
  - **Mixing with the undelayed dry** (Mix 50, the default): 1.08 c p99. A classic 50/50 chorus measures 4.5 c.
  - **Cloud recirculation:** 2.6 c p99 at Cloud 60.
  - **Size crossfades:** PM while the crossfade runs.
  - **AM depth:** a pure sine at 100 % wet swells by up to 36 dB at defaults (13.5 dB at Rate 0.2 / Depth 30). That is the price of zero PM. Mix 50 brings it to 6 dB, against 28 dB for a classic 50/50 chorus.
- **The findings doc's T³ claim does not survive as stated.**
  - **No runnable map has both properties.** "Zero Lyapunov exponent *and* flat Lebesgue spectrum" holds only for the non-constructive Family 144 limit map.
  - **Measured on our twist-and-jitter map (W2):**
    - λ = 0 forces an LFO-like line spectrum (K = 0.2: peak/median 9·10⁵).
    - A flat spectrum needs chaos (shipped K = 2: flatness 0.97, peak/median 1.7, λ = 0.50 nats/step).
  - **Shipped anyway.** The map is chaotic, bounded and integer-exact (a bijection of the 2⁹⁶ lattice, bit-identical on every platform). A C² B-spline makes ψ(t) smooth: no LFO line (peak/median 2.5 against 10⁹ for a sine LFO), and |autocorrelation| ≤ 0.11 over 5–120 s.
- **Family 238 verified (W1):**
  - **Exact Thorp layers:** ψ ∈ {0, π/2} gives exactly the Thorp switch layers in the paper's cyclic-coordinate frame, a signed permutation (checked against 2000 coin draws).
  - **Single-line mixing:** ψ = π/4 spreads one line to exactly 1/32 everywhere after d = 5 stages, and to only 2ˢ lines after s stages.
  - **Contraction:** ‖Bv‖ ≤ ‖v‖ holds for every computed float result (10⁶ draws), with a deliberate κ margin of −0.0007 dB.
- **Passive under arbitrary automation, with a per-sample proof.** It is a Lyapunov storage function (W6): never rises over 1500 randomly automated blocks.
  - **Ingredients:**
    - Cloud loop on the far taps;
    - balanced one-pole Tone, whose state matrix is an orthogonal projection;
    - Size changes as crossfades between fixed tap sets, with a κ pre-scale.
  - **RT60:** 5.89 s measured vs 5.79 s predicted.
- **Cost:**
  - 1.10 % of one core at 48 kHz stereo (80 rotations/sample);
  - 1.28 % with Cloud (160 rotations/sample: the loop reuses the angles on the far taps);
  - the findings doc's "~0.3 %" is optimistic.
  - Latency 0. Mix 0 % and bypass are bit-exact. Block-size invariant. 0 allocations in `process()`.
- **Harness:** `tests/dsp/velvet_validation.cpp` passes **80/80** (W1–W13) at `-O2` and under **ASan + UBSan**, with `-Wall -Wextra -Wpedantic -Wshadow -Wconversion -Werror`. W14 (CPU) is opt-in.
- **YUP `-Werror` syntax check:** passes for all three `source/*.cpp` in the embedded, fallback and hot-reload configurations.
- **Not run:** CMake configure/link and CTest (the session sandbox requires approval for `cmake`), pluginval, MSVC.

## 1. Family 238 — the Thorp butterfly (W1)

N = 32 = 2⁵ lines, d = 5 stages, 16 Givens rotations per stage. Stage s pairs line i with i ⊕ 2ˢ:

```
[v'_i]   [  c  s ] [v_i]     c = κ cos ψ, s = κ sin ψ,  κ = 1 − 2⁻¹⁶
[v'_j] = [ −s  c ] [v_j]     j = i | 2ˢ
```

| Claim | Test | Result |
|---|---|---|
| ψ ∈ {0, π/2} is the Thorp sweep (paper §2: after undoing the cyclic rotation R, shuffles are switch layers along successive coordinates) | 2000 random coin sets → B is a signed permutation, compared with the card-path reference | exact match; columns ±κ⁵ e_j |
| One card is uniform after one sweep (d shuffles) | the 32 coin paths of one card | 32 distinct endpoints |
| Θ(log N): all d stages are needed to mix one line | ψ = π/4 on the first s stages | reaches exactly 2ˢ lines; at s = 5, \|B_ij\|² = 1/32 exactly |
| ‖Bv‖ = ‖v‖ | 10⁶ random (v, ψ, ramp) in float | max ratio 0.99992380 ≤ 1 (κ margin); static min 0.99992361 |

- **Linear ramps between control points stay passive.** The angles change every 32 samples, and (c, s) is interpolated **linearly** in between.
  - A chord of the circle lies inside it, so each 2×2 block is r·(rotation) with r ≤ 1. That is still a contraction for any trajectory.
  - The dip is r = cos(Δψ/2) < 10⁻⁵ at the shipped rates: no audible AM.
- **Why κ:** float rounding of one rotation plus the 32-step ramp drift (≤ 2⁻¹⁹) stays below the 2⁻¹⁶ margin. So "≤" holds for the computed numbers, not only in exact arithmetic.

## 2. Family 144 — the T³ modulator (W2, `tests/dsp/tools/velvet_explore.cpp` A)

**What Family 144 actually gives us.**
- The theorem is an **existence** result: T is the limit of infinitely many explicit passages between integrable twists S(θ, u, a) = (θ + φ(u), u, a). It cannot be run.
- We ship a finite map built from the same pieces. Two twists, plus the spare coordinate `a` as speed jitter:

```
θ' = θ + w1 + (K/2π) sin 2πu + ε sin 2πa      (mod 1)     K = 2.0, ε = 0.11
u' = u + w2 + (K/2π) sin 2πθ'                 (mod 1)
a' = a + α                                    (mod 1)     α = golden-ratio fraction
```

- **Fixed-point arithmetic.** It runs in 32-bit fixed point with a compile-time integer sine table, so each shear is an **exact bijection of the lattice (Z/2³²)³**:
  - volume preservation is exact, not "to rounding";
  - the trajectory is bit-identical on every compiler and CPU (W2 checks a recorded hash; `>>` on negative integers is arithmetic in C++20).

**The Lyapunov ↔ spectrum tradeoff** (ε = 0.11; 16 trajectories × 5 observables; Welch 1024):

| K | λ (nats/step) | flatness | peak / median |
|---|---|---|---|
| 0.0 | 0.0000 | 0.0000 | 4.6·10¹³ |
| 0.2 | 0.0000 | 0.0001 | 8.3·10⁸ |
| 0.5 | 0.0000 | 0.0103 | 1.1·10⁶ |
| 0.8 | 0.0036 | 0.167 | 5640 |
| 1.0 | 0.0289 | 0.381 | 578 |
| 1.3 | 0.151 | 0.676 | 56.7 |
| 1.6 | 0.316 | 0.866 | 7.3 |
| **2.0 (shipped)** | **0.505** | **0.971** | **2.0** |
| 3.0 | 1.033 | 0.970 | 2.1 |
| 5.0 | 1.916 | 0.993 | 1.4 |
| sine LFO | — | 0.0000 | 9.1·10¹⁴ |
| white noise | — | 0.996 | 1.31 |

**Reading the table.**
- The findings doc's "zero Lyapunov exponent yet purely flat spectrum" holds for the Family 144 limit only.
- For any finite map we can run, λ = 0 means KAM tori and quasi-periodic lines: an LFO.
- Positive λ on a compact torus cannot "explode", and fixed point makes it reproducible, so chaos is harmless here.
- **Honest note:** spectrally, the shipped modulator is indistinguishable from smoothed white noise. A seeded PRNG would sound the same. The T³ map earns its place as:
  - a deterministic, platform-exact, phase-staggered generator with Family 144's anatomy;
  - and as a beautiful, truthful UI object.

**Engine modulation.**
- 16 trajectories, one per butterfly pair index p. 5 mean-zero observables, one per stage s: fₛ = sin 2π(pθ + qu + ra + φₛ), none a function of `a` alone, since that would be a pure line at α.
- ψ_{s,p}(t) = Diffusion·π/4 + Depth·π/4 · Bspline(fₛ(x_p(n))). The uniform cubic B-spline is C², non-negative, and a partition of unity, so ψ stays inside base ± amp.
- Map ticks run at Rate/0.3205 Hz, which places the sinc⁴ −3 dB point at Rate.
- The reset pre-rolls 32 map steps, so the UI orbit trail is full from the first frame.
- **Measured at Rate 2 Hz, Depth 100:**
  - **Smoothness:** max |Δψ| 4.80·10⁻³ rad and max |Δ²ψ| 5.58·10⁻⁵ rad per 32 samples, both at the spline's analytic bounds (6.5·10⁻³ / 5.4·10⁻⁵). No steps, no kinks.
  - **Spectrum in the 0–Rate band:** flatness 0.94, peak/median 2.47. A sine LFO measures 3·10⁻⁷ / 9.9·10⁸.
  - **No repetition:** max |autocorrelation| over lags 5–120 s is 0.108.

## 3. Zero pitch warble — the theorem, the measurements, the tradeoffs (W3, W4, W5)

**Theorem (shuffled path, Cloud 0, Size idle).**
- Line j carries one input channel x. Output = Σⱼ wⱼ(t)·[x(t − D + δⱼ) + x(t − D − δⱼ)]/√2 with **real** w(t) = B(t)ᵀc.
- For x = e^{iωt}: y = e^{iω(t−D)}·A(ω, t), where A = Σ wⱼ√2 cos ωδⱼ ∈ ℝ.
- So the instantaneous phase is constant mod π. A crosses zero only at zero amplitude, where the sign flips; that is not a frequency.
- No read pointer ever moves, so there is no −τ′(t) Doppler term at all.

**Measurements** (strobe = Hann 100 ms complex demodulation, 5 ms hop, axis phase arg(z²)/2, 30 s, first 1 s skipped):

| Case | p99 | rms | long-term mean | AM (p1..p99) |
|---|---|---|---|---|
| VELVET 100 % wet, 110 Hz | 0.0089 c | 0.0012 c | +0.000002 c | 41 dB |
| VELVET 100 % wet, 440 Hz | 0.00004 c | 0.00001 c | 0.000000 c | 36 dB |
| VELVET 100 % wet, 1760 Hz | 0.00000 c | 0.00000 c | 0.000000 c | 37 dB |
| VELVET 100 % wet, 7040 Hz | 0.00000 c | 0.00000 c | 0.000000 c | 28 dB |
| classic chorus 0.5 Hz ±1.7 ms, 100 % wet (any pitch) | 9.25 c | 1.4–6.5 c | 0 | 0 dB |
| VELVET defaults (Mix 50, Bass Lock 90), 440 Hz | 1.08 c | 0.39 c | — | 6.0 dB |
| classic 50/50 chorus, 440 Hz | 4.47 c | 3.20 c | — | 28.1 dB |
| VELVET 100 % wet + Cloud 60, 440 Hz | 2.65 c | 0.54 c | −0.005 c | — |
| *prototype (single fixed taps, not shipped), defaults, 440 Hz* | *0.83 c* | *0.27 c* | — | *10.6 dB* |
| *prototype, Rate 2 / Depth 100, 440 Hz* | *18 c (phase slips)* | *2.5 c* | *−0.41 c* | *26 dB* |

- The 110 Hz residue comes from the tuner window during 40 dB fades.
- **Piano-like chord** (C4 E4 G4, 8 inharmonic partials each, B = 4·10⁻⁴, 100 % wet; W4): all 14 resolvable partials ≤ 0.023 c p99, with a 400 ms window gated at −10 dB. Ungated, the window's leakage from louder neighbours during a deep fade of the measured partial reads up to 0.06 c. That is a measurement artifact: W3 (a) proves each partial's path is exactly real.

**Where pitch-exactness ends (all bounded, all far below a chorus):**
1. **Mix < 100 %.**
   - **Mechanism:** the dry is undelayed (0 latency), so dry + e^{−iωD}A(t) rotates as A moves.
   - **Alternative, not shipped:** delaying the dry by D would make every Mix exact, but would cost D of latency (11 ms at defaults) that moves with Size.
   - **Use it like this:** use VELVET as a 100 % wet send when a tuner-exact wet is the goal. A mixer sum then has the same interference, so the honest claim is "the wet is pitch-exact".
2. **Cloud.**
   - **Mechanism:** recirculated signal is re-mixed through the asymmetric loop delays.
   - **Measured:** 2.65 c p99 at Cloud 60, 440 Hz, with no drift.
3. **Size changes.** A crossfade between two fixed tap sets (50 ms) has a different centre on each side.
4. **Bass Lock crossover region.**
   - **Mechanism:** the LR4 low band is undelayed.
   - **Extent:** exactness holds well above the crossover (−55 dB leakage at 4.9 × f_c).
   - **"Off" (minimum):** disengages the split smoothly, so everything is shuffled and pure AM holds down to DC. With a 20 Hz LR4 still in, the −59 dB low-band leak dominated during −74 dB fades at 110 Hz.
- **Telemetry reports this live as `pitchLock`:**
  - 2 = exact (Mix 100, Cloud 0, idle);
  - 1 = wet exact;
  - 0 = Cloud / fading.

**AM tradeoff (W5).**
- Zero PM means all the motion is AM. Each partial's real gain A(t) swells and can cross zero.
- Steady 440 Hz sine at 100 % wet: 36 dB level range at defaults (Rate 0.5 / Depth 50); 13.5 dB at Rate 0.2 / Depth 30.
- On rich material this is the "velvet shimmer": every partial breathes independently, and L and R differ.
- Broadband power is constant (W5: ±0.05 dB over 0.5 s windows of white noise at Depth 100, Rate 4). Each line carries one channel at unit gain, near/far taps are uncorrelated, and ‖w‖ = 1.
- **Suggested follow-up (not shipped): an "Anchor" control,** a fixed centre tap α·x(t − D) inside the wet.
  - **What it fixes:** it bounds the AM depth at 100 % wet.
  - **What it keeps:** pure AM, because the anchor is itself symmetric about D.

## 4. Passivity under arbitrary automation (W6)

The Cloud loop runs on the **far** taps only (register length D + δⱼ). The near taps are output reads, so they are not in the loop.

**Every block of the loop is an ℓ² contraction for any time variation:**
- **Lines:** lossless shift registers.
- **B(t):** κ·rotation, or a chord between two (r ≤ 1).
- **Tone:** a one-pole lowpass in balanced form: [y; s′] = M[z; s], M = [[1 − a, √(a(1−a))], [√(a(1−a)), a]].
  - M is an orthogonal projection (eigenvalues 1, 0), so y² + s′² ≤ z² + s² for every a(t).
  - The textbook form y = (1 − a)z + a·y⁻¹ is only H∞-bounded for constant a.
  - Tone "Open" (a = 0) is the exact identity.
- **Size:** never moves a read pointer. It crossfades (50 ms) between two fixed tap sets whose centre and offsets each move ≤ L/16, so every intermediate set is still symmetric.
  - A crossfade can read a sample twice. Its ℓ² gain is ≤ √(L/(L − S)) for a far-tap step of S samples: write each read as a sum of tents and sum the partition of unity at spacing L − S.
  - So the feedback is pre-scaled by κ_fade = √(1 − S/L) ≥ √(7/8) = 0.935, ramped in and out over L/4: no gain step, no click.
- **Feedback:** g = 0.975·√Cloud ≤ 0.975, so the small-gain theorem gives loop gain ≤ g < 1.
  - The loop is ℓ² stable for any parameter trajectory.
  - The wet is scaled by √(1 − g²), which keeps broadband loudness roughly constant across Cloud.

**Storage certificate (Size idle).**
- S = Σ line register contents² + Σ Tone states² satisfies S′ − S ≤ (g² − 1)‖u‖² ≤ 0 per sample.
- **W6 (a):** after a noise burst, with zero input and Rate / Depth / Diffusion / Cloud / Tone / Width / Bass Lock randomly re-set every 64 samples for 1500 blocks, S never rose. Worst rise 0 · S₀; S went from 1.0·10⁵ to 5.5·10⁻³⁰.
- **W6 (b):** at Cloud 100, Size 50, Tone Open, RT60 (T30) is 5.89 s measured vs 5.79 s predicted (3·mean(far)/−log₁₀ g).
- **W6 (c):** 3000 blocks with everything automated, including Size jumps:
  - peak out 1.08 against peak in 1.45;
  - min κ_fade 0.935;
  - telemetry `butterflyGain` ≤ 0.99993.

## 5. Shipped architecture (`plugins/velvet_torus/dsp/`)

```
in ─┬──────────────────────────────────────────────────────────────────── dry (0 latency) ───────┐
    └ sanitise ─ Bass Lock LR4 ── LP4 (undelayed) ────────────────────────── low ──┐            │
                   │ HP4 (Off: split disengaged, everything shuffled)               │            │
      line j ← hp_L (even j) / hp_R (odd j) + g κ (B u)_j, through balanced Tone    │            │
      v_j = (x_j(t−D+δ_j) + x_j(t−D−δ_j))/√2  ─► B(t) ─► y_L = c_L·Bv, y_R = c_R·Bv  │            │
      u_j = x_j(t−D−δ_j) ─► B(t) (same angles; only when Cloud > 0) ─► feedback     │            │
      wet = low + Width(√(1−g²)(y_L, y_R)) ◄─────────────────────────────────────────┘            │
      ─► equal-power Mix ◄────────────────────────────────────────────────────────────────────────┘
      ─► Output ─► bypass crossfade 20 ms
```

- **Geometry:**
  - D = 4 ms·12.5^Size (4–50 ms; 10.98 ms at the default 40 %).
  - δⱼ = (0.05 + 0.9xⱼ)·D, with xⱼ spread by the bit-reversed line index so that hypercube neighbours are far apart in delay, plus a golden jitter. Offsets are strictly increasing, so all far taps are distinct.
  - Wet span at defaults: 0.77–21.2 ms.
- **Output vectors:** c_L uses the even (left-fed) lines and c_R the odd (right-fed) lines, ±¼ with zero sum per side. They are orthonormal. A mono source still comes out wide (L/R correlation −0.01, W5).
- **Mono:** both line families are fed from L, and wet = (y_L + y_R)/√2.
- **Real-time safety and invariance:**
  - **Allocation:** 0 in `process()` (W13).
  - **Block size:** output is bit-identical for any block size (W8, 60 automation events).
  - **Non-finite input:** NaN/Inf never enter the lines (W10).
  - **Bit-exact paths:** Mix 0 % and bypass are bit-exact, NaN included (W7, W9).
  - **Denormals:** flushed in the lines, Tone states and crossover.
- **Telemetry cost:** the pitch probes (8 × 32 complex taps) are computed once per 256-sample frame.

## 6. Parameters (`params.*`, HostID = index + 1)

| HostID | `params.*` id | Name | Range | Default | Skew centre | Display | Smoothing |
|---|---|---|---|---|---|---|---|
| 1 | `rate` | Rate | 0.05 – 8 Hz | 0.5 | 0.8 Hz | `0.50 Hz` | 50 ms (control) |
| 2 | `depth` | Depth | 0 – 100 % | 50 | linear | `50%` | 50 ms |
| 3 | `diffusion` | Diffusion | 0 – 100 % | 70 | linear | `70%` | 50 ms |
| 4 | `size` | Size | 0 – 100 % | 40 | linear | `40%` | crossfades between fixed tap sets (50 ms steps, ≈1 s for 0 → 100 %) |
| 5 | `cloud` | Cloud | 0 – 100 % | 0 | linear | `0%` | 50 ms |
| 6 | `tone_hz` | Tone | 1 – 20 kHz | 12 000 | 5 kHz | `12.0 kHz`, `Open` at max (parses `open`) | 30 ms |
| 7 | `width` | Width | 0 – 150 % | 100 | linear | `100%` | 30 ms |
| 8 | `bass_lock_hz` | Bass Lock | 20 – 500 Hz | 90 | 120 Hz | `90 Hz`, `Off` at min (parses `off`) | 30 ms |
| 9 | `mix` | Mix | 0 – 100 % | 50 | linear | `50%` | 20 ms, equal power |
| 10 | `output_db` | Output | −24 – +12 dB | 0 | linear | `0.0 dB` | 20 ms (OutputGain category) |
| 11 | `bypass` | Bypass | 0 / 1 | 0 | stepped | `Off` / `On` | 20 ms crossfade (host bypass parameter) |

**What the knobs mean:**
- **Diffusion** is the static angle π/4·Diffusion. At 0 the butterfly is the identity (a static comb); at 100 % it is the full Hadamard-like butterfly.
- **Depth** sets the T³ excursion, ±π/4·Depth.
- **Rate** is the modulation bandwidth.

**Build and state:**
- State: DataTree `VelvetTorusState` v1, restored by string ID with safe defaults.
- AU subtype `VlTr`, manufacturer `Susa`, VST3 `Fx|Modulation`, `SOUSA_PLUGIN_VELVET_TORUS`.
- `sousa_velvet_ui` is linked directly into `velvet_torus_vst3_plugin`, `velvet_torus_au_plugin` and `velvet_torus_standalone_plugin`.

## 7. Telemetry (`telemetry.*`, `VelvetTelemetryModel`; frame every 256 host samples, published at 60 Hz)

| Name | Type | Meaning / range |
|---|---|---|
| `sequence` | number | frame counter |
| `sampleRate`, `latencySamples` | number | host rate; 0 |
| `rate`, `tickHz` | number | smoothed Rate (Hz); T³ map iterations per second (Rate / 0.3205) |
| `depth`, `diffusion`, `cloud` | number | smoothed 0..1 |
| `size`, `mix` | number | target 0..1 |
| `toneHz`, `bassLockHz` | number | smoothed Hz |
| `width` | number | 0..1.5 |
| `mapSteps` | number | T³ iterations so far (wraps at 2²⁴) |
| `loopGain` | number | g·κ_fade (< 1 always) |
| `rt60` | number | predicted Cloud decay, s (0 = no feedback) |
| `butterflyGain` | number | max ‖Bv‖/‖v‖ over the frame: the passivity meter, ≈ 0.99992 (≤ 1) |
| `spreadLines` | number | effective number of lines feeding the left output, (Σw²)²/Σw⁴, 1..32 |
| `centreMs`, `spanLoMs`, `spanHiMs` | number | D; earliest / latest tap |
| `fading` | number | 1 while a Size crossfade runs |
| `phaseError` | number | max \|Im(H e^{iωD})\|/\|H\| over the probes: 0 (≈10⁻¹⁴) = pure AM |
| `pitchLock` | number | 2 exact (Mix 100, Cloud 0, idle) · 1 wet exact · 0 Cloud / fading |
| `wetCorrelation` | number | L/R correlation of the shuffled path (−1..1) |
| `inputPeak`, `outputPeak`, `inputRms`, `outputRms`, `wetRms`, `wetDb` | number | levels (peaks max-accumulated per tick) |
| `bypassed` | number | 0/1 |
| `torusTheta[16]`, `torusU[16]`, `torusA[16]` | array | the 16 trajectories now, each in [0, 1) |
| `trailTheta[32]`, `trailU[32]`, `trailA[32]` | array | last 32 iterates of trajectory 0, **oldest first** (consecutive iterates jump: it is a map) |
| `angles[80]` | array | ψ/(π/2) per rotation, index stage·16 + pair (0 straight, 1 full swap, < 0 the other way) |
| `stageSwap[5]` | array | mean sin²ψ per stage: energy share crossing |
| `tapL[32]`, `tapR[32]` | array | signed tap weights w = Bᵀc (unit norm) |
| `offsetMs[32]` | array | δⱼ (each line reads centreMs ∓ offsetMs) |
| `probeAmp[8]` | array | real AM gain A at `probeHz` (signed; crosses zero, never rotates) |
| `spectrum[48]` | array | wet, 30 Hz–16 kHz log bands, 0..1 over −96..0 dB (every 4 frames) |
| `wetHistory[64]` | array | wet level 0..1 over −72..0 dB, newest last |
| `ampHistory[64]` | array | A at 440 Hz per tick, newest last: the "needle never moves, level breathes" trace |
| `inputPeakL/R`, `outputPeakL/R` | number | per-channel meters (exchanged per tick) |
| `activeVoiceOrModeCount` | number | 32 (lines) |
| `live` | boolean | false 250 ms after the last frame (spectrum fades) |
| `probeHz[8]` | array | static: 55, 110, 220, 440, 880, 1760, 3520, 7040 |
| `spectrumHz[48]` | array | static band centres |
| `pairLo[80]`, `pairHi[80]` | array | static: the two lines rotation k couples (pairHi = pairLo \| 2^stage) |

**Fixtures** (real engine runs, `tests/dsp/tools/velvet_gen_models.cpp`). Input: a piano-like C major chord (C3–E4, 10 inharmonic partials, decays) plus an A4 pluck at 0.6 s. Both fixtures have numeric `"bypass": 0`.
- **`velvet.models.json`** — lush ensemble, captured at 0.9 s:
  - Settings: Rate 0.6, Depth 60, Diffusion 70, Size 40, Cloud 0, Tone 12 kHz, Width 120, Bass Lock 90, Mix 100.
  - Result: `pitchLock` 2, `phaseError` 1.7·10⁻¹⁴, spread 9.6 lines, D 10.98 ms, span 0.77–21.19 ms, wet −23.5 dB.
- **`velvet_cloud.models.json`** — deep velvet cloud, captured at 1.6 s in the tail:
  - Settings: Rate 0.3, Depth 40, Diffusion 90, Size 80, Cloud 85, Tone 7 kHz, Width 140, Bass Lock 120, Mix 45.
  - Result: `pitchLock` 0, loopGain 0.899, rt60 2.93 s, D 30.17 ms, span 2.10–58.23 ms, L/R correlation −0.22.

## 8. Validation (`tests/dsp/velvet_validation.cpp`, 80/80)

| Section | What | Result |
|---|---|---|
| W1 | Butterfly ≤ 1 in float (10⁶); {0, π/2} = Thorp layers (2000 draws); one-card uniformity; π/4 → 1/32 exactly; 2ˢ lines after s stages; c_L, c_R orthonormal zero-sum | pass |
| W2 | 10⁶-point exact inverse; sine table 3·10⁻⁵; recorded hash `62b6abfd6c0dc41f`; K = 0.2 → λ = 0 with lines (9·10⁵); K = 2 → λ 0.50, flatness 0.97, peak/median 1.7; ψ(t) at the B-spline bounds; spectrum vs sine LFO; autocorrelation ≤ 0.108 | pass |
| W3 | \|Im\|/\|H\| ≤ 3.4·10⁻¹⁰ (6400 probes); tuner at 110/440/1760/7040 Hz ≤ 0.009 c p99, phase dev ≤ 0.008 rad, mean ≤ 2·10⁻⁶ c; classic > 9 c; Mix 50 < ½ classic with less AM; Cloud 60 bounded, no drift | pass |
| W4 | Piano-like chord, 14 resolvable partials ≤ 0.023 c | pass |
| W5 | Broadband power ±0.05 dB; L/R correlation −0.001 (independent L/R input) and −0.01 (mono source); Width 0 ⇒ L ≡ R; AM depth reported | pass |
| W6 | Storage never rises under automation; RT60 5.89 vs 5.79 s; Size jumps + full automation bounded; κ ≥ 0.935; butterflyGain ≤ 1 | pass |
| W7 | Latency 0; Mix 0 bit-exact (NaN included) under automation; impulse: 0.7071 at n = 0, wet from 37 samples | pass |
| W8 | Bit-identical for blocks 1 / 3 / 64 / 512 / random, 60 events, stereo + mono | pass |
| W9 | Parameter and host bypass: bit-exact after 20 ms, back; Output −6 dB | pass |
| W10 | +40 dBFS with NaN/±Inf at Cloud 100: finite; 10,000 automated blocks; Size swept 0..100 at 1 Hz: energy > 3 kHz −91 dB (static −130 dB): no clicks | pass |
| W11 | 375 frames / 2 s; ranges; angles within Diffusion ± Depth; trail / torus / probe consistency; lock flags; consumer (drain, peaks, histories, live timeout, fade, discard) | pass |
| W12 | 11 params, HostIDs, IDs, parse/format (`open`, `off`, kHz), skew centres | pass |
| W13 | 0 allocations in 2000 automated calls; unprepared pass-through; 44.1–192 kHz at +40 dBFS with everything at max; re-prepare | pass |
| W14 | CPU (opt-in): stereo, 512 blocks, Apple Silicon, `-O2` | 44.1: 1.02 / 1.17 %; **48: 1.10 / 1.28 %**; 96: 2.20 / 2.57 % (Cloud 0 / 60) |

**MSVC readiness:**
- `_WIN32` `_aligned_malloc`/`_aligned_free` overrides for every `std::align_val_t` form of `operator new`/`delete`.
- Every render loop clamps its final partial block.
- No `M_PI`, `__int128` or VLAs in the harness.
- The T³ map uses only `int64`/`uint32` arithmetic and a constexpr table (no libm), so fixtures and tests are bit-reproducible on MSVC.

**Build and run:**
```
clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include tests/dsp/velvet_validation.cpp -o velvet_validation && ./velvet_validation
```
- `ctest -R velvet_validation` runs W1–W13. `-DSOUSA_DSP_BENCHMARKS=ON` adds `velvet_validation_cpu` (W14).
- Research tool `tests/dsp/tools/velvet_explore.cpp` (not registered in CMake): section A is the K table, section B the tuner comparison.

## 9. UI guidance for Codex Windows (`velvet.yui`, 960 × 600, accent `#d5a2ff`)

1. **T³ torus orbit (hero, left).**
   - Embed (θ, u) on a torus surface: x = (R + r cos 2πu) cos 2πθ, y = (R + r cos 2πu) sin 2πθ, z = r sin 2πu. Use slow auto-rotation, wireframe at 10 % accent.
   - Plot the 16 `torusTheta/U` points as glowing beads. Map `torusA` (the jitter phase) to bead hue: accent → white.
   - Draw `trail*[32]` as fading dots, oldest dim.
   - Do not connect consecutive iterates with a smooth curve: the map jumps at `tickHz` (≈ 1.5/s at defaults). Ease each bead between frames instead.
   - Caption: "Family 144 · twist + jitter on T³".
2. **Thorp butterfly (centre).**
   - 32 horizontal lines × 5 stage columns. Rotation k sits in column k/16 between lines `pairLo[k]` and `pairHi[k]`.
   - Draw the cross-link with alpha sin²(`angles[k]`·π/2) and the straight-through with alpha cos².
   - Tint the left edge by `offsetMs` (short → long). Make the right edge glow by `tapL²` / `tapR²`.
   - Put `stageSwap[5]` as tiny bars under the columns, and `spreadLines` as "energy spread over N lines".
   - At Diffusion 0 the diagram is straight lines; at 100 % it is the full hypercube. Caption: "Family 238 · d = log₂32 = 5 stages".
3. **Pitch-lock badge + strobe (top right).**
   - Badge by `pitchLock`:
     - 2 → solid "PITCH-EXACT";
     - 1 → outline "WET PITCH-EXACT";
     - 0 → dim "CLOUD · MODULATED".
   - Strobe disc: keep the pattern static in modes 2/1 and let its brightness follow |`ampHistory`|. "The needle never moves; the level breathes."
   - Show `phaseError` as small mono text (e.g. "phase error 2·10⁻¹⁴").
   - Do not animate any strobe drift in modes 2/1: there is none.
4. **AM probes (right).** Eight signed bars at `probeHz` (55 Hz – 7 kHz) showing `probeAmp`: above or below a centre line, crossing zero, never rotating. Plot `ampHistory[64]` as a signed trace.
5. **Spectrum (bottom right).** `spectrum[48]` at `spectrumHz`, log-x.
6. **Cloud strip.** `loopGain` and `rt60` readouts; `butterflyGain` as "‖Bv‖/‖v‖ = 0.99992 ≤ 1" (passivity meter); `fading` as a subtle "resizing" pulse.
7. **Knobs:** Rate, Depth, Diffusion, Size, Cloud, Tone (`Open` at max), Width, Bass Lock (`Off` at min), Mix, Output, Bypass.
8. **Copy (honest):**
   - "Zero Doppler: every tap is fixed. The wet is pure amplitude motion; a strobe tuner reads the input pitch exactly."
   - Avoid "zero Lyapunov": the shipped map is chaotic by design (§2).

## 10. Not run / open items

- **Not run:**
  - CMake configure/link of the plugin and the standalone test project (the session sandbox requires approval for `cmake`);
  - pluginval;
  - MSVC/Windows CTest;
  - host automation in a DAW;
  - listening tests.
- **ADR proposals:**
  1. Lock the 11-parameter contract and latency 0.
  2. Record the symmetric-tap design as the reason for the pitch claim. The single-tap architecture in the findings doc measures 0.27–2.5 c rms.
  3. Mark the findings doc's "zero Lyapunov exponent + flat spectrum" and "~0.3 % CPU" as not reproduced (measured: λ 0.50 is required for flatness; 1.1 %).
  4. Decide on an "Anchor" control to bound AM depth at 100 % wet while staying pitch-exact.
  5. Decide whether a latency-D "aligned dry" mode is worth offering, to make every Mix pitch-exact.
- **Possible optimisations, if needed:**
  - SIMD the 5 stages (16 independent rotations per stage vectorise as 4 × float4);
  - drop the per-sample ‖v‖ metering to every 4th sample.

## 11. Files

- `plugins/velvet_torus/dsp/`:
  - `velvet_params.h`: contract;
  - `velvet_torus_map.h`: fixed-point T³ map, observables, double mirror plus Lyapunov;
  - `velvet_butterfly.h`: continuous Thorp butterfly;
  - `velvet_engine.h`: engine;
  - `velvet_telemetry.h`: frame.
- `plugins/velvet_torus/source/`: `VelvetTorusProcessor.{h,cpp}`, `VelvetTorusEditor.{h,cpp}`, `VelvetTelemetryModel.{h,cpp}`, `velvet_telemetry_consumer.h`.
- `plugins/velvet_torus/CMakeLists.txt`; root `CMakeLists.txt` (`SOUSA_PLUGIN_VELVET_TORUS`).
- `plugins/velvet_torus/ui/`: `velvet.models.json`, `velvet_cloud.models.json`.
- `tests/dsp/velvet_validation.cpp` (registered in `tests/CMakeLists.txt`).
- `tests/dsp/tools/`:
  - `velvet_explore.cpp`: research, A and B;
  - `velvet_gen_models.cpp`: fixtures.
