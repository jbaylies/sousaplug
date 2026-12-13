# T-023 — 09 ECOSYSTEM GLASS: handoff report (Claude Opus, DSP)

Branch `dsp/T-023-ecosystem-glass`. Families 149 (uniform permanence of weakly reversible mass-action systems) + 227
(critical-quench aging in the Sherrington–Kirkpatrick model), accent `palette.ecosystem` `#b3d978`.
Harness `tests/dsp/ecosystem_validation.cpp`: **185 / 185 checks pass** (E1–E17, CPU included).

## 0. Summary (read this first)

- **Part A — the organism is the findings-doc network, used literally, and it is permanent.**
  - Four band gains x₀..x₃ (Sub, Low-Mid, Presence, Air) evolve under the mass-action cycle
    `2X₀+X₁ → 3X₁ → X₂+2X₃ → 2X₀+X₃ → 2X₀+X₁`.
  - The network is weakly reversible (one 4-cycle), has one linkage class, conserves Σx = 4, and has **deficiency 0**
    (E1 recomputes all of these).
  - Integration uses the modified Patankar–Euler scheme. It is unconditionally positive and exactly conservative at
    any step size (E2: 20,000 boundary starts, dt up to 1000, min x 2·10⁻²⁸ > 0, |Σ−4| ≤ 2·10⁻¹⁵). It is first-order
    accurate: the error ratio is 2.00 per halving, and the error is 1.2·10⁻³ at the 1.5 kHz control rate.
  - **Measured uniform floor:** ε_P = 0.118 under random, greedy-adversarial and dwell-adversarial rate schedules in
    the shipped rate box. The audio-driven floor is x ≥ 0.56 at Hunger ±100, Metabolism 8 Hz, +40 dBFS. The ceiling
    x ≤ 4 is free from conservation. No NaN or Inf anywhere.
  - **Control experiment:** delete the return path and two bands go extinct, algebraically (Σ = 0.029 at 600 s). Weak
    reversibility is what saves them.
- **Three honest corrections to the findings doc (Part A):**
  1. **"Nonlinear limit oscillations" cannot happen in this network.** Deficiency 0 ⇒ complex balanced for every fixed
     rate vector ⇒ one globally attracting equilibrium per class (E1: 100/100 trajectories converge to one complex-balanced
     point).
     - The Jacobian at balance is −7.405κ ± 5.418κ·i (a damped breathing spiral, Q 0.62), −0.190κ (a slow mode) and 0
       (conservation).
     - So the **groove breathing is driven**: band transients modulate the rates, and the organism answers with the spiral.
       It is locked to the groove (cycle-to-cycle r ≥ 0.994) and settles on steady input (≤ 0.12 dB).
  2. **The permanence theorem's ε_P is real but can be musically useless.**
     - The equilibria are log-linear in the rates with a gain of about 6, so ε_P falls like e^(−6L) in the rate span L.
       For k ∈ [κ/8, 8κ], some corner equilibria sit below 10⁻⁴, i.e. a "permanent" band 80 dB down.
     - We ship L = 0.35 (k within a 2:1 box). That is where ε_P = 0.118 comes from.
     - Also measured: the theorem's entry time T(x⁰) is finite but blows up near the boundary, since every monomial is at
       least quadratic in a small species (more than 3000 s from d = 10⁻²). The bounded span keeps the organism far from
       that slow layer.
  3. **Theorem scope:** Theorem 1 of the preprint is for *fixed* rates. Our rates vary in time within bounds. That case is
     covered for one linkage class by the results the preprint cites (Gopalkrishnan–Miller–Shiu 2014, Boros–Hofbauer
     2020), not by Family 149 itself.
- **Part B — the glass is a fixed 64-spin SK sample at criticality, read out through the preprint's own edge coordinates.**
  - The coupling matrix is J = Jᵀ ∈ {±1}, W = J/8. The seed was chosen from 2048 for an ordinary edge (λ₁ = 1.934, g₁ =
    16(2−λ₁) = 1.05, 4 modes in the edge window g ≤ 6).
  - Soft spins follow the TAP-paramagnet dynamics `m ← m + a(tanh(βWm − β²m + βh) − m)` at β = 1. Linearised, mode a
    relaxes at exactly d_a = 2 − λ_a: critical slowing, with the edge 25× slower than the bulk.
  - |m| < 1 is a strict discrete invariant.
  - **Thaw theorem (proved in the header, checked in E6):** m = 0 is the only fixed point at h = 0, so every frozen glass
    thaws.
  - **Readout:** φ = x₀/x₀,full, where x₀ = N^(−1/3)⟨u₀, m⟩ is the slowest critical coordinate. The theorem's quench law
    starts at δ₀ (young: edge coordinates vanish) and fills in with waiting time. A note held for s seconds gives
    φ = 1 − e^(−(s−δ)/AgeTime) (E7: within 0.016 for holds ≥ 0.5 s; δ = 0.17 s is the tonal-recognition delay).
  - φ sets the decay of 64 chromatic sympathetic voices (A1…G#6): T60 = Decay^(1−φ) · Fossil^φ.
- **Audible aging (E9, defaults, A-major chord):**

  | hold | T20 | T30 | T60 |
  |---|---|---|---|
  | 80 ms (pluck) | 0.15 s | 0.23 s | 0.46 s |
  | 0.25 s | 0.20 s | 0.31 s | 0.59 s |
  | 0.5 s | 0.33 s | 0.48 s | 0.95 s |
  | 1 s | 0.61 s | 0.88 s | 1.70 s |
  | 2 s | 1.14 s | 1.59 s | 2.64 s |

  - Monotone in the hold: **T30 × 6.9, T60 × 5.8** for 2 s vs 80 ms.
  - Freeze 100 % takes the 2 s hold's T30 to 3.44 s.
  - Strictly bounded: each voice ≤ the input peak (constant-peak-gain resonators). Clickless.
- **The theorem's own dynamics, on our J (E8):** a literal Ising heat-bath at β = 1, n = 64, T_n = 16, run for 3000
  histories. B_n(s,t) increases with waiting time s at every lag (aging at n = 64), and B(4,·) approaches the stationary
  A(·) (sup error 0.039 vs 0.237 for s = 1/4), as part 4 of the theorem says.
  - **Not claimed:** n = 64 is far from the GOE-edge limit (only 4 edge modes), and the plugin glass is deterministic
    mean-field.
- **"Held" means sustained pitched sound (a design decision, found by the fixtures).**
  - A level-based presence let a drum loop age the glass, so everything fossilised (φ 0.85).
  - The field is now the **held tonal power**: per voice, min(instantaneous, 150 ms average) power, counted only where
    it is a stable spectral peak.
  - Measured: drums φ ≤ 0.03, pink noise 0.015, and 80 ms plucks over a groove 0.04 (voice T60 0.45 s). Sustained chords
    still follow the clock.
- **Engineering:**
  - **Latency:** 0.
  - **Mix 0 % and Bypass:** bit-exact, NaN included, with 20 ms clickless crossfades.
  - **Block size:** bit-identical for blocks 1 / 3 / 64 / 512 / random, stereo and mono, with 60 automation events.
  - **Real time:** 0 allocations in `process()`.
  - **CPU (Apple Silicon, one core):** 0.53 % at 48 kHz stereo, 0.84 % with Drive, 0.82 % / 1.44 % at 96 kHz.
  - **YUP:** `-Werror -Wshadow` clean in all 3 configurations.
  - **Fixtures:** both are real-engine captures with numeric `"bypass": 0`.
  - **MSVC readiness:** `_aligned_malloc` / `_aligned_free` overloads, clamped final blocks, and no `M_PI`,
    `__int128` or VLAs.

## 1. Part A — Family 149: the weakly reversible organism

### 1.1 Network (`dsp/ecosystem_network.h`)

| reaction | from → to | flux | transfers (pairwise PDS form) | rate owned by |
|---|---|---|---|---|
| R0 | 2X₀+X₁ → 3X₁ | k₀x₀²x₁ | X₀→X₁ ×2 | Sub |
| R1 | 3X₁ → X₂+2X₃ | k₁x₁³ | X₁→X₂ ×1, X₁→X₃ ×2 | Low-Mid |
| R2 | X₂+2X₃ → 2X₀+X₃ | k₂x₂x₃² | X₂→X₀, X₃→X₀ | Presence |
| R3 | 2X₀+X₃ → 2X₀+X₁ | k₃x₀²x₃ | X₃→X₁ (X₀ catalyses) | Air |

- **Structure:**
  - All complexes have degree 3, so Σx is conserved and S = {Σv = 0}, dim 3.
  - Deficiency = 4 complexes − 1 linkage class − 3 = **0**.
  - With all rates equal the network is complex balanced at x = (1,1,1,1). That is the balanced organism: every gain
    is 0 dB.
- **Integrator:** modified Patankar–Euler. Solve (I + dt·A) x⁺ = x with A a column-sum-zero M-matrix, by 4×4 Gaussian
  elimination without pivoting; every pivot is ≥ 1. A rescale to Σ = 4 removes rounding (≤ 2·10⁻¹⁵).
- **Fixed points:** the scheme's fixed points are exactly the zeros of f, so the discrete equilibria are the true ones.
- **Large steps:** E1 found that a first-order Patankar step can linger near equilibria at very stiff steps. The test
  polishes with a small step; the engine's step (κ·dt ≤ 0.04) is far from that regime.

### 1.2 Rates, drive and gains (`dsp/ecosystem_engine.h`)

- **Contrast:** per band, peak envelopes are tracked at the 1.5 kHz control rate. Fast: 2 ms attack, 40 ms release.
  Slow: 400 ms. Then c_b = tanh(ln((fast+10⁻⁴)/(slow+10⁻⁴))/1.5).
- **Prominence weight:** c_b is multiplied by min(1, fast_b / max fast). Without it, crossover leakage and onset clicks
  saturate every quiet band's contrast, because their slow envelopes sit at the floor. Found by E4's isolated-kick test.
- **Rates:** k_r = κ_eff · exp(0.35 · Hunger · c_r). Here κ = 2π·Metabolism/5.418, so Metabolism is the frequency of the
  breathing spiral, and κ_eff = κ(1 − φ/2): **hibernation**, a frozen glass halves the organism's metabolism.
- **Gain:** g_b = x_b^(Depth/6.02 dB), so Depth is the dB per doubling of a population. It is ramped per sample
  (−133 dB of HF splatter on a sine under Depth-12 breathing).
- **Bands:** an LR4 tree of 11 TPT-SVF sections per channel at Low / Mid / High X, all-pass compensated. The unity
  organism is flat to < 10⁻⁴ dB (E5).
- **Drive:** a level-preserving tanh drive per band, `x + w·(ADAA[tanh(dx)/d] − ADAA[id])`. Unity small-signal gain;
  Drive 0 is the exact identity. I wrote this instead of reusing `sousa_dsp::AsymTanhADAA`, whose amount also adds up to
  +15 dB of gain.

### 1.3 What the music does to it (E4)

- **Default groove**, 120 BPM kick/snare/hats (Hunger +80, Depth 18 dB, Metabolism 2 Hz):

  | band | swing | groove-locked |
  |---|---|---|
  | Sub | ±1.4 dB | yes |
  | Low-Mid | 1.2 dB | yes |
  | Presence | 1.4 dB | yes |
  | Air | 2.2 dB | yes |

  Every 1 s cycle correlates with the mean cycle at r ≥ 0.994.
- **Circulation**, from one isolated 50 Hz kick on silence:
  - In the first 80 ms Sub sheds −0.079. Mass shows up downstream: Low-Mid +0.026, Presence +0.010, Air +0.043. Low-Mid
    is a cubic autocatalytic hub (R1 ∝ x₁³), so it passes mass on at once, 1 : 2 to Presence : Air.
  - By 300 ms the mass is back in Sub (+0.078). That is one trip around the reaction cycle: "Sub transients catalyse
    Presence bite … recycles back into Sub warmth", measured.
  - After that the contrast turns negative for about 1 s, and the slow mode (τ = 5.3/κ) carries the rest. The cascade is a
    forced response, not a free orbit.
- **Hunger sign:** at Hunger +100 a band *sheds* on its own transients (Sub −1.23 dB in the 150 ms after the kick:
  compression that feeds the cycle). At −100 it *hoards* (+1.07 dB: expansion).
- **No self-oscillation:** on steady pink noise the gains settle to ≤ 0.12 dB std, as deficiency 0 predicts.

### 1.4 Permanence, measured (E3)

- **Schedules tried:** random log-uniform rates held for 1–300 ms (300 s); a greedy one-step adversary choosing among
  the 16 box corners (100 s); and a dwell adversary holding random corners for 0.05–3 s (600 s). All at the fastest
  Metabolism (8 Hz).
- **Result:** min x = 0.399 / 0.440 / 0.118. The worst corner equilibrium is 0.128, and switching between corners
  undercuts it by 8 %, so the floor is a dynamic quantity.
- **Absorption from the boundary (fixed rates):** from d = 0.1 every start is absorbed into min x > 0.5 within 68 s and
  never leaves. From d = 10⁻² some starts are not absorbed within 3000 s.
- **Engine extremes:** a +40 dB groove, a 40 Hz impulse train at +20 dBFS, silence and gated +30 dB noise, at Hunger ±100
  and Metabolism 8 Hz, give min x = 0.56 and Σ = 4.000000000000.

## 2. Part B — Family 227: the critical glass memory

### 2.1 Sample (E6) and dynamics (`dsp/ecosystem_glass.h`)

- **Couplings:** splitmix64 seed `0x5EC0C1A57D7`, chosen by `ecosystem_explore G1` from 2048 seeds. Of those, 96 % have
  λ₁ < 2, and the g₁ quartiles are 1.38 / 2.14 / 2.83.
  - Selection criteria: an ordinary edge (0.6 ≤ g₁ ≤ 2.5), a separated slowest mode (g₂ ≥ g₁ + 1.5), and the strongest
    uniform-field overlap.
  - This sample: 1049 / 2016 couplings are +1. λ ∈ [−1.80, 1.934]. g = 1.05, 3.72, 4.99, 5.83 (the edge window), then 7.24,
    10.3, …
  - c₀² = 0.136, against 1/N = 0.016 for a typical mode.
  - Exact check: Σλ²/N = (N−1)/N to 10⁻¹².
- **Eigen-decomposition:** Jacobi in double at construction (about 1 ms, never in real time). Residual < 10⁻¹⁰.
- **Clock:** τ = AgeTime · g₁/16, so the slowest coordinate's linear clock is exactly Age Time. The bulk is 25× faster.
- **Small field:** Hmax = 0.01. The critical gap d₀ = 0.066 is fragile: at Hmax = 0.04 the tanh cubic term already raised
  the edge rate by about 60 %, and φ ran 25 % ahead of the clock (found in E7).
- **Why the reaction term stays at the paramagnet:** the full TAP reaction −β²(1−q)m admits frozen fixed points with
  q > 2 − λ₁, i.e. a glass that never thaws. We keep the paramagnetic term, and the thaw theorem holds. E6: 50 random
  frozen starts at β = 1 and β = λ₁/2 all reach |m| = 0.
- **Cold clock:** while no tonal sound is present the glass clock runs at 1/(1 + 7·Freeze). The fossil persists (φ 0.47
  at +3 s) and then thaws (0.003 at +30 s).

### 2.2 Two-time functions

- **E7, the plugin glass after a zero-field quench from random ±10⁻³ spins.** It matches the exact spectral solution to
  1.1·10⁻⁷. Older glasses stay more correlated at every lag; times are in critical units T_n·τ:

  | s \ t | 1/16 | 1/8 | 1/4 | 1/2 | 1 | 2 |
  |---|---|---|---|---|---|---|
  | 1/16 | 0.565 | 0.378 | 0.219 | 0.112 | 0.050 | 0.016 |
  | 1/4 | 0.822 | 0.694 | 0.526 | 0.347 | 0.188 | 0.064 |
  | 1 | 0.925 | 0.858 | 0.740 | 0.558 | 0.326 | 0.114 |

- **E8, the theorem's literal dynamics** (Ising heat-bath, rate-one clocks, β = 1, n = 64, same J, uniform quench,
  3000 histories). B_n(s,t) = n^(−2/3) E[σ(sT_n)·σ((s+t)T_n)]:

  | s \ t | 0.125 | 0.25 | 0.5 | 1 | 2 |
  |---|---|---|---|---|---|
  | 0.25 | 2.045 | 1.445 | 0.974 | 0.584 | 0.325 |
  | 1 | 2.219 | 1.677 | 1.215 | 0.789 | 0.464 |
  | 4 | 2.237 | 1.678 | 1.209 | 0.839 | 0.489 |
  | A_n(t) | 2.231 | 1.682 | 1.205 | 0.800 | 0.461 |

  - Aging is visible at n = 64.
  - B(4,·) is within 0.039 of A, while B(1/4,·) is off by 0.237 (Theorem part 4).
  - The limit object B_g (GOE edge process, conditioned Gaussian measure Π_g) is an N → ∞ statement and is not claimed.

### 2.3 The audible mapping

- **Voices:** 64 complex demodulating resonators at A1 · 2^(i/12) · 2^(Tune/1200), 55 Hz … 2.09 kHz. Voice i is spin i,
  laid out on the 8×8 lattice in row-major order.
  - Update: A ← R·A + (1−R)·mid·e^(−jωn), output 2·Re(A·e^(jωn)). Peak gain is 1, |A| ≤ max|mid|.
  - The voices are panned by a golden-angle spread and fed from the organism's output mid: the ecosystem colours what
    the glass remembers.
- **Decay:** ρ = ρ_young · (ρ_fossil/ρ_young)^φ, with ρ = 6.91/T60, T60_young = Decay and T60_fossil = 30^Freeze s.
- **Field:** h = Hmax · p, where p is the **held tonal presence**:
  - Voice powers come from a separate 60 ms demodulator, so the voices' own ring never feeds back.
  - Held power per voice = min(instantaneous, 150 ms average): a decaying pluck or kick drops out within about 0.1 s.
  - A voice counts only as far as its held power exceeds 2× its quieter neighbour's average (a stable spectral peak).
  - Then p = min(1, 1.25 E_t / (E_t + E_gate + 0.25 E_tot)), with the gate at −50 dB.
  - This is a deliberate musical definition of "holding", recorded as a design decision. It is not part of the theorem.

## 3. Shipped architecture (`plugins/ecosystem_glass/`)

- `dsp/ecosystem_network.h` — complexes, fluxes, vector field, the Patankar step.
- `dsp/ecosystem_glass.h` — the J generator, Jacobi eigen, `GlassSample` and `SpinGlass` (TAP step, critical coordinates,
  Ψ, q, edge-local field).
- `dsp/ecosystem_params.h` — the 15-parameter contract and the musical mappings.
- `dsp/ecosystem_telemetry.h` — `EcosystemTelemetryFrame` (~1.3 KB, trivially copyable).
- `dsp/ecosystem_engine.h` — the stereo engine. Per sample: the LR4 tree, VCAs, optional drive, and 64 SIMD (`F4`) voices.
  Per 1.5 kHz tick: smoothing, contrast → rates → one Patankar step, tonal analysis → field → one glass step, voice decay,
  phasor re-sync from double accumulators.
- `source/EcosystemGlassProcessor.{h,cpp}`, `EcosystemGlassEditor.{h,cpp}` (960 × 600 YuiView plus fallback),
  `EcosystemTelemetryModel.{h,cpp}`, `ecosystem_telemetry_consumer.h`.
- `CMakeLists.txt`: `PLUGIN_NAME "ECOSYSTEM GLASS"`, `PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "EcGl"`,
  `PLUGIN_VST3_CATEGORIES "Fx" "Dynamics"`.
  - `sousa_ecosystem_ui` is linked directly into the vst3, au and standalone targets.
  - Root option `SOUSA_PLUGIN_ECOSYSTEM_GLASS`.
- Signal flow: `out = Output · [(1−Mix)·AP(x) + Mix·(Σ bands·g + Glass·voices)]`, then the Mix-0 switch (20 ms → raw
  input), then Bypass (20 ms → raw input).
  - **Why Mix blends against AP(x), not raw dry:** the LR4 all-pass is −180° at each crossover, so a raw-dry blend would
    notch the crossovers at 50 %.
  - **Mix = 0** therefore switches to the raw input bit-exactly through its own crossfade.

## 4. Parameters (`params.*`, HostID = index + 1, IDs permanent)

| # | id | name | range | default | unit / display | notes |
|---|---|---|---|---|---|---|
| 1 | `metabolism_hz` | Metabolism | 0.1–8 | 2.0 | Hz, skew centre 1 | breathing-spiral frequency; κ = 2π f/5.418 |
| 2 | `hunger` | Hunger | −100–100 | +80 | % signed | + a band sheds on its transients (feeds the cycle), − it hoards |
| 3 | `depth_db` | Depth | 0–24 | 18 | dB per doubling | 0 = unity organism (all-pass tree) |
| 4 | `drive` | Drive | 0–100 | 0 | % | per-band tanh drive, up to +24 dB into the shaper, level-preserving; 0 = identity |
| 5 | `xover_low_hz` | Low X | 40–400 | 120 | Hz, skew 120 | Sub / Low-Mid |
| 6 | `xover_mid_hz` | Mid X | 300–3000 | 1000 | Hz, skew 1000 | Low-Mid / Presence |
| 7 | `xover_high_hz` | High X | 2000–12000 | 5000 | Hz, skew 5000 | Presence / Air (crossovers kept ≥ 1.5× apart) |
| 8 | `glass` | Glass | 0–100 | 40 | % | voice level, 100 % = +3 dB |
| 9 | `age_time_s` | Age Time | 0.2–4 | 1.0 | s, skew 1 | hold time constant of the critical clock |
| 10 | `freeze` | Freeze | 0–100 | 60 | % | fossil T60 = 30^Freeze s (1–30 s); silent-glass clock 1/(1 + 7·Freeze) |
| 11 | `decay_s` | Decay | 0.1–2 | 0.4 | s, skew 0.4 | young (pluck) voice T60 |
| 12 | `tune_cents` | Tune | −50–50 | 0 | cents | voice grid offset from A = 440 |
| 13 | `mix` | Mix | 0–100 | 100 | % | 0 = raw input, bit-exact |
| 14 | `output_db` | Output | −24–12 | 0 | dB | OutputGain category |
| 15 | `bypass` | Bypass | 0/1 | 0 | toggle | host bypass (withBypass) |

## 5. Telemetry (`telemetry.*`, `EcosystemTelemetryModel`; one frame per 256 host samples, published at 60 Hz)

| name | type | meaning |
|---|---|---|
| `sequence`, `sampleRate`, `latencySamples` | number | frame counter, fs, 0 |
| `metabolismHz`, `kappa`, `kappaEff`, `hibernation` | number | breathing frequency; base and effective rate (1/s); κ_eff/κ = 1 − φ/2 |
| `hunger`, `depthDb`, `drive` | number | −1..1, dB per doubling, 0..1 |
| `xoverLowHz`, `xoverMidHz`, `xoverHighHz` | number | effective (ordered) crossovers |
| `glass`, `ageTime`, `freeze`, `fossilT60`, `youngT60`, `tuneCents`, `mix` | number | glass controls (0..1, s, 0..1, s, s, ct, 0..1) |
| `totalMass` | number | Σx (always 4) |
| `minPopulation`, `permanenceFloor` | number | min_i x_i now; running minimum since reset (the measured ε) |
| `orbitX`, `orbitY`, `breathRate` | number | (x₀−x₂, x₁−x₃): position in the breathing plane (0,0 = balanced); its angular rate (Hz) |
| `fossilFraction` | number | φ ∈ [0,1], the hold age |
| `glassAge` | number | −AgeTime · ln(1−φ): the hold length that φ corresponds to, in s |
| `holdSeconds` | number | how long tonal sound has been continuously present |
| `presence`, `glassClock` | number | held tonal presence p ∈ [0,1]; clock factor (1 while sounding, cold in silence) |
| `psi`, `overlapQ` | number | Σ_edge x_a² (critical units); \|m\|²/N |
| `voiceT60`, `activeVoices` | number | current voice T60 (s); voices above −60 dBFS |
| `inputPeak`, `outputPeak`, `inputRms`, `outputRms`, `glassRms`, `glassDb`, `bypassed` | number | meters (linear; dB; 0/1) |
| `population[4]` | array | x_i (Sub, Low-Mid, Presence, Air) |
| `gainDb[4]` | array | Depth · log₂ x_i |
| `bandLevel[4]` | array | band input level, 0..1 over −72..0 dBFS |
| `contrast[4]` | array | prominence-weighted transient contrast, −1..1 |
| `rate[4]` | array | ln(k_r/κ_eff)/L ∈ [−1, 1], L = 0.35 (+1 = top of the rate box) |
| `flux[4]` | array | J_r/κ_eff (1 = balanced flux) — arrow thickness |
| `spin[64]` | array | soft spins m_i ∈ (−1,1); site i = row·8 + col = voice i |
| `fossil[64]` | array | edge (critical-window) part of m_i, −1..1 (the frozen pattern) |
| `voice[64]` | array | voice level, 0..1 over −72..0 dBFS |
| `edgeX[8]` | array | critical coordinates x_a / x₀,full, slowest first (0 beyond `edgeModes`) |
| `spectrum[48]` | array | output, 30 Hz–16 kHz log bands, 0..1 over −96..0 dB |
| `populationHistory[256]` | array | band-major 4 × 64 ticks of x/4 (0.25 = balanced), newest last |
| `fossilHistory[64]`, `orbitHistoryX[64]`, `orbitHistoryY[64]` | array | φ trace; orbit trail |
| `inputPeakL/R`, `outputPeakL/R`, `activeVoiceOrModeCount` | number | MeteringSnapshot |
| `live` | boolean | false after 250 ms without frames |
| `voiceHz[64]`, `edgeG[8]`, `edgeModes`, `spectrumHz[48]`, `complexes[16]` | static | voice pitches at Tune 0; edge gaps g_a (1.05, 3.72, 4.99, 5.83, 0…); 4; band centres; stoichiometry complex-major (`complexes[c·4 + species]`) |

**Fixtures** (`plugins/ecosystem_glass/ui/`, from `tests/dsp/tools/ecosystem_gen_models.cpp`, defaults with Glass 60):

| fixture | scene | populations x | gains | glass state |
|---|---|---|---|---|
| `ecosystem.models.json` | groove + held A-major pad, captured at 3.02 s | (1.004, 0.972, 1.051, 0.973) | (+0.1, −0.8, +1.3, −0.7) dB | φ 0.73, voice T60 3.5 s, 40 voices |
| `ecosystem_pluck.models.json` | groove + 80 ms plucks on every beat, captured at 2.05 s | (0.970, 0.974, 1.043, 1.013) | — | φ 0.03, voice T60 0.44 s |

## 6. Validation (`tests/dsp/ecosystem_validation.cpp`, 185 / 185)

| § | what | key numbers |
|---|---|---|
| E1 | structure | deficiency 0; spiral −7.405 ± 5.418i (Q 0.62); 100/100 converge, imbalance 3·10⁻¹³ |
| E2 | Patankar | positive (2·10⁻²⁸ > 0), conservative (2·10⁻¹⁵), order 1.00, 1.2·10⁻³ at control rate |
| E3 | permanence | ε_P 0.118; engine 0.56; boundary entry; extinction control |
| E4 | groove | swings 1.2–2.8 dB, r ≥ 0.994, cascade Sub → LM → Air/Pres → Sub in 300 ms, Hunger sign, settles, hibernation |
| E5 | LR4 | flat < 10⁻⁴ dB; probes ≥ 90 % in own band |
| E6 | glass sample | exact trace identity, eigen residual < 10⁻¹⁰, λ₁ < 2, thaw from 50 frozen starts |
| E7 | two-time | spectral match 1.1·10⁻⁷; aging monotone; φ within 0.016 of the clock; pluck φ 0.009 |
| E8 | Ising heat-bath | B_n increases with s; B(4) → A |
| E9 | audible aging | T30 × 6.9, T60 × 5.8; Freeze 0.41 → 3.44 s; drums / noise / plucks stay young; thaw |
| E10 | bounds, clicks | voice ≤ input peak; −133 / −93 dB HF |
| E11 | latency, Mix 0, bypass | 0 samples; bit-exact (NaN / Inf too); continuous fades |
| E12 | block size | bit-identical (5 schedules × stereo / mono, 60 events) |
| E13 | non-explosion | +40 dBFS, NaN / Inf storms, 10,000 automated blocks: finite, min x 0.86, Σ = 4 |
| E14 | telemetry | 1 frame / 256 samples, ranges, engine agreement, consumer histories |
| E15 | contract | HostIDs 1–15, unique IDs, text round trips, skew centres |
| E16 | real time | 0 allocations; unprepared pass-through; 44.1–192 kHz; deterministic re-prepare |
| E17 | CPU | 0.53 % (48 k), 0.84 % with Drive, 0.82 % / 1.44 % (96 k) |

Build: `clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include
tests/dsp/ecosystem_validation.cpp`. ctest: `ecosystem_validation` (E1–E16, functional, ~12 s) and
`ecosystem_validation_cpu` (E17, opt-in `SOUSA_DSP_BENCHMARKS`).

## 7. UI guidance for Codex Windows (`ecosystem.yui`, 960 × 600, accent `palette.ecosystem` `#b3d978`)

- **Left half — the organism, a 4-node reaction-cycle diagram.**
  - Draw the four *complexes* (`complexes[16]`, e.g. "2·Sub + LowMid") as nodes on a ring, with arrows R0 → R1 → R2 → R3.
  - Arrow thickness = `flux[r]`; arrow glow = `rate[r]`, warm when > 0.
  - Inside the ring, four band "cells" (Sub, Low-Mid, Presence, Air) with radius ∝ `population[i]` and a label of
    `gainDb[i]`. They should visibly swell and shrink with the groove.
  - Draw `populationHistory` as four stacked moss-lime traces under the diagram. Their sum is constant, so a stacked area
    chart reads beautifully: mass flowing between bands.
  - Plot `orbitX` / `orbitY` with the `orbitHistory` trail as a small "breathing orbit" scope.
  - Show `permanenceFloor` as a thin floor line labelled "ε". It should never get close to 0; that is the theorem's promise.
- **Right half — the glass, an 8×8 spin lattice** (site i = row·8 + col; voice i = A1 + i semitones; consider labelling
  rows by octave).
  - Cell colour = sign / magnitude of `spin[i]`: cool blue −, moss-lime +.
  - Cell frost / crystallisation = |`fossil[i]`|. This is the frozen pattern, and it grows with hold age.
  - Inner dot brightness = `voice[i]`.
  - Frustration is the point: neighbours disagree. Do not smooth it away.
- **The hold-age gauge, the centrepiece.**
  - An arc from "young" to "fossil" driven by `fossilFraction`, with readouts of `glassAge` ("aged 1.5 s") and `voiceT60`
    ("rings 3.5 s").
  - `fossilHistory` as a thin trace under it.
  - `presence` as a small "held" indicator: it lights only for sustained pitched notes, not drums.
  - `glassClock` < 1 can dim the gauge, showing "cooling" in silence.
  - `edgeX` / `edgeG` as a tiny critical-spectrum strip of 4 bars at positions g_a, heights |x_a|.
- **Controls.**
  - Organism row: Metabolism, Hunger (bipolar), Depth, Drive, and three crossover handles on the spectrum (`spectrum[48]`,
    with `xover*Hz` markers).
  - Glass row: Glass, Age Time, Freeze, Decay, Tune.
  - Global: Mix, Output, Bypass.
  - Show `hibernation` < 1 (the organism slowing while the glass is frozen) as a subtle slow-pulse on the organism ring.
- **Fixtures:** use `ecosystem.models.json` for the living, aged state and `ecosystem_pluck.models.json` for the young
  state. Their gauges differ (φ 0.73 vs 0.03; T60 3.5 vs 0.44 s).

## 8. What changed from the findings doc (and why)

| findings doc | shipped | evidence |
|---|---|---|
| "nonlinear limit oscillations" from the cycle | impossible here (deficiency 0); breathing is driven, and relaxes along a Q 0.62 spiral | E1, E4 |
| permanence "without hard clippers" for any rate range | true but ε_P ~ e^(−6L): k ∈ [κ/8, 8κ] gives "permanent" bands at −80 dB; rate box L = 0.35 ⇒ ε_P 0.118 | E3, explore N2 |
| permanence theorem for k(t) ∈ [k_min, k_max] | Family 149 is fixed-rate; the time-varying case comes from GMS 2014 / BH 2020 (single linkage class) | header note |
| SK resonator "at β = 1 with tanh feedback" | TAP paramagnet (not full TAP, which can freeze forever); critical rates d_a = 2 − λ_a; small field (critical slowing is fragile) | E6, E7 |
| relaxation depends on waiting time | measured on the theorem's dynamics (E8) and audibly (E9); the readout is the theorem's edge coordinate | E7–E9 |
| "zero envelope-follower heuristics" | not literally: deciding what counts as "holding" needs a tonal-presence analysis (otherwise drums fossilise everything) | E9 |

## 9. Not run / open items

- **Not run:** CMake configure, ctest, the plugin link (VST3 / AU / standalone), MSVC, a DAW, and listening tests. YUP
  checks were syntax-only, with `build/shx/gen/sousa_ecosystem_ui.h` standing in for the generated header.
- **ADR needed:**
  - the parameter contract;
  - the rate box L = 0.35;
  - the default Depth of 18 dB (the worst-case adversarial floor is −55 dB, the audio floor about −15 dB);
  - the held-tonal-presence definition;
  - the glass seed.
- **Listening:**
  - Is the 6.9× aging ratio "dramatic" enough? Freeze 100 gives a 3.4 s T30.
  - Hunger default +80 vs +100.
  - Voice set: 64 chromatic voices stop at 2.09 kHz. A choir of higher partials could be a v2.
- **Determinism:** the glass and organism use float/double with libm `tanh` / `exp`. Both are contracting systems, so
  cross-platform differences stay at rounding level (no chaotic amplification), but outputs are not bit-identical across
  compilers. No reference checksum is pinned, unlike VORTEX.

## 10. Files

- `plugins/ecosystem_glass/{CMakeLists.txt, dsp/*.h, source/*, ui/ecosystem.models.json, ui/ecosystem_pluck.models.json}`
- `tests/dsp/ecosystem_validation.cpp`, `tests/dsp/tools/ecosystem_explore.cpp` (G1 seed scan, N1 Jacobian, N2 ε vs
  span, G2 hold sweep, A1 / B1 engine probes), `tests/dsp/tools/ecosystem_gen_models.cpp`
- `CMakeLists.txt` (`SOUSA_PLUGIN_ECOSYSTEM_GLASS`), `tests/CMakeLists.txt` (harness registration)
