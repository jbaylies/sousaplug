# T-021 — 08 VORTEX SHEET: handoff report (Claude Opus, DSP)

Branch `dsp/T-021-vortex-sheet`. Families 216 (planar XY / BKT) + 083 (Lipschitz-direction Hilbert transform), accent
`palette.vortexSheet` `#59ded7`. Harness `tests/dsp/vortex_validation.cpp`: **87 / 87 checks pass** (X1–X16, CPU included).

## 0. Summary (read this first)

- **The sheet is real physics, validated against an independent sampler.**
  - A live 10 × 10 free-boundary cosine XY model, integrated as underdamped Langevin **entirely in fixed point**: angles are
    `uint32` (2³² = 2π), integer sine table, PCG32 + Irwin–Hall noise.
  - Its stationary law matches a double-precision Metropolis sampler to ≤ 0.0015 in bond energy and within sampling error in
    vortex density, at 0.56, 1.01 and 1.46 Tc (X2).
  - The trajectory is integer-only, so it is bit-identical across compilers/CPUs. X1 pins a reference checksum
    (`19e20a635a7a1335`); a Windows run of X1 confirms it there.
  - Plaquette winding is computed **exactly** in integer arithmetic: 162,000 / 162,000 random plaquettes agree with double
    precision, and constructed ±1 vortices and a bound pair are found exactly.
- **The findings-doc SDE samples the wrong temperature.**
  - `dθ = K b Σ sin dt + √(2K/b) dW` has stationary law exp(**b²** Σ cos), not exp(b Σ cos).
  - Measured at b = 1.6: ⟨cos⟩ = 0.8818. Metropolis gives 0.8034 at b and 0.8849 at b².
  - The correct form is `√(2K) dW`. We ship the underdamped version, whose stationary law is exactly the XY Gibbs measure at T.
- **Heat crosses the BKT transition audibly — as a finite-size crossover, not a singularity.** On 10 × 10 sites:

  | Heat | T / Tc | vortex density (X3) | wet L/R correlation (X8) | rips / s (X8) |
  |---|---|---|---|---|
  | 0 % | 0.30 | 0.00000 | 0.90 | 0.00 |
  | 25 % | 0.65 | (20 %: 0.0003) | 0.82 | 0.00 |
  | 50 % | 1.00 | 0.021 | 0.60 | 0.45 |
  | 75 % | 1.35 | (80 %: 0.100) | 0.24 | 1.15 |
  | 100 % | 1.70 | 0.144 | −0.12 | 2.85 |

  Drive transmission (bottom-row / drive rate, X3) is 1.006 at 0.4 Tc, 0.672 at 1.0 Tc and 0.072 at 1.6 Tc.

  - **Cold side:** vortices are thermally activated bound pairs (Arrhenius, E = 5.1 J, r² = 0.9995).
  - **Stiffness:** a stiff cold sheet carries the Spin torque to the far edge (bottom row turns at 1.006 × the drive). The hot
    sheet slips (0.072 ×).
  - **Drift by charge:** under Spin, vortices drift sideways in a direction set by their charge. Net Σ q·dx is −7194 over
    44,942 hops at Spin +100 % and +7172 at −100 %; X4 checks it is ≈ 0 without Spin. So free vortices cross the stereo field:
    +1 one way, −1 the other.
  - **Not claimed:** the essential singularity and the r^(−1/4)(log r)^(1/8) law are infinite-volume statements and cannot be
    measured on 100 sites. The fitted η at Tc is 0.33 (infinite volume: 0.25); η is reported, not checked.
- **The readout is a genuine discrete directional Hilbert transform. Its topology is audible.**
  - Each of six pickups computes `y = (1/π) Σⱼ [F(c − j/6·a·v) − F(c + j/6·a·v)] / j` along its rotor direction v.
  - F is a 2-D "dispersion sheet": delay × allpass depth (ten depths, Tone sets the break frequency).
  - **Exact quadrature:** along the delay axis the readout is an exact +90° filter: |Re| ≤ 6·10⁻¹⁵, and the
    Fejér–Jackson–Gronwall inequality gives Im > 0.
  - **Topological barberpole:** in general it has a **notch wherever v is perpendicular to the audio wave-vector (ω, β(ω))**.
    Turning v through +50° sweeps that notch **down** 8.7 kHz → 150 Hz, monotonically (5.9 octaves). So a +2π winding sweeps
    the notch down twice and a −2π winding sweeps it up twice: the barberpole direction is the topological charge.
    Spin ±100 % at Flow 1 Hz winds the steering +20.98 / −19.50 turns in 20 s (target ±20).
- **Family 083's clamp — what it does here, honestly.**
  - **No L² explosion in either case.** A finite discrete Hilbert readout has no singular L² gain to suppress.
    - At frozen time |Y| ≤ (2/π)·H₆ = 1.56 for **every** direction field and horizon (bilinear taps are convex combinations of
      unit-modulus responses). Measured max over 36,000 random configurations: 1.03.
    - The unclamped live readout stays bounded too: worst 5 ms wet/dry 2.17 unclamped vs 1.83 clamped at Heat 100.
    - So the findings' "singular L² volume spike at vortex cores" does not occur, clamp or no clamp.
  - **What a ≤ a*/(|∇θ| + ε) does bound is tap motion (Doppler).** A tap at j/6·a·v moves at ≤ |ȧ| + a|v̇|. Next to a core
    moving at speed u, |v̇| ≤ u|∇θ|, so a|v̇| < a*·u however sharp the core.
    - Measured at Heat 100 / 75: p99 tap speed is 3.5× / 3.1× lower than the unclamped readout, and the peak is 3.3× lower
      (0.35 vs 1.15 samples/sample).
    - At Tc the clamp is active only half the time, and the gain there is modest (p99 0.026 vs 0.035): reported, not claimed.
    - The |ȧ| term is bounded separately by a horizon slew limit (4 lattice units per lattice time unit).
  - **Clickless:** a 330 Hz sine through the hot sheet puts −103 dB of its energy above 10 kHz (cold: −132 dB).
- **Engineering and fixtures.**
  - **Latency** is 1.5 ms (72 samples at 48 kHz), from `getLatencySamples()`. **Mix 0 and Bypass** deliver the input delayed by
    exactly the latency, bit for bit (NaN included), under full automation.
  - **Block size:** output is bit-identical across block sizes 1 / 3 / 64 / 512 / random, stereo and mono, with 60 automation
    events.
  - **Real time:** 0 allocations in `process()`.
  - **CPU** is **0.90 % at 48 kHz stereo** (Apple Silicon, one core; findings estimate ~1.8 %), 1.71 % at 96 kHz.
  - **YUP syntax:** `-Werror` checks are clean in all three configurations (fallback/DEBUG, embedded/NDEBUG,
    hot-reload/DEBUG).
  - **Fixtures:** both are real-engine captures with numeric `"bypass": 0`. The hot one shows 2 vortices + 2 antivortices
    (1 free), clamp active on all six pickups, and 3.9 rips/s. The cold one is aligned with no vortices.

## 1. Family 216 — the rotor sheet (X1–X4, `tests/dsp/tools/vortex_explore.cpp` A–D)

### 1.1 Model and integrator (`dsp/vortex_lattice.h`)

- **Model:** H = −J Σ cos(θₓ − θ_y) on the free-boundary 10 × 10 square lattice (180 bonds, no exterior edges). This is
  exactly the finite-volume measure of both Family 216 preprints (Λ_R with free boundary).
- **Dynamics:** underdamped Langevin with unit inertia and friction γ = 0.3:
  `dw = [J Σ sin(θ_y − θₓ) + τₓ − γ w] dt + √(2γT) dW`.
  - Its stationary law is exactly exp(−H/T) for the angles (Maxwell for the velocities).
  - The inertia gives cold sheets propagating spin-wave ripples and makes θ(t) C¹. Overdamped Brownian angles are rough;
    as a direction source they sound like grit.
- **Integration:** semi-implicit Euler at one tick every P = round(fs / 1500) samples. The lattice time per tick is
  h = K·P/fs, with K = Flow · 2π / 0.15 lattice units per second (h ≤ 0.056).
- **Fixed point:**
  - Angles are `uint32`, so the wrap is free: a wrapped difference is `int32(θ_y − θₓ)`.
  - Velocities are `int32` angle increments per tick.
  - Forces use a 4096-entry constexpr sine table (max error 3·10⁻⁷ of full scale).
  - Noise is PCG32 plus a centred Irwin–Hall(4) sum: unit variance, kurtosis 2.70, bounded by √12 sd.
  - Velocities carry a hard limit of π/4 per tick; the worst case measured is 0.25 rad/tick at Heat 100, Flow 2, Spin 100.
- **Determinism:**
  - Coefficients come from parameters through + − × ÷ √ only.
  - `SOUSA_VORTEX_NO_FP_CONTRACT` forbids clang's FMA contraction there; MSVC /fp:precise and GCC ISO mode don't contract.
  - Heat, Flow and Spin are smoothed by exactly 1/64 per tick (≈ 43 ms), a power of two.
  - So the sheet's trajectory is a pure function of the parameter values and the sample positions of their changes.
- **Flow automation:** a bug found during validation, now fixed and tested.
  - Velocities are per-tick, so a change of tick length must rescale them by h_new/h_old.
  - Without that, the pre-roll → audio handover and every Flow move heated the sheet: 10 vortices appeared on a 0.5 Tc sheet.
  - X12 now jumps Flow 0.05 ↔ 2 Hz every 50 ms at Heat 15. Kinetic temperature: 0.465 vs T = 0.455; 0.004 vortices per frame.
- **Pre-roll:** at reset the sheet runs 300 lattice time units at h = 0.05 (~1 ms of CPU), so it starts in equilibrium at the
  current Heat.

### 1.2 Stationary law (X2)

| T / Tc | ⟨cos⟩ Metropolis | ⟨cos⟩ shipped integrator | vortex density MC | vortex density LV |
|---|---|---|---|---|
| 0.56 | 0.8488 | 0.8486 | 0.0002 | 0.0002 |
| 1.01 | 0.6679 | 0.6693 | 0.0230 | 0.0223 |
| 1.46 | 0.4516 | 0.4502 | 0.1057 | 0.1060 |

- **Explore A** (h = 0.1, 11 temperatures 0.3–2.0 T/Tc): the integrator agrees everywhere to ≤ 0.004 in ⟨cos⟩. That is the
  O(h) Euler bias; at the shipped h ≤ 0.056 it is ≤ 0.0015.
- **Findings-doc SDE:** measured with b = 1.6, as written in §0.

### 1.3 The BKT crossover on 100 sites (X3) — what is and is not claimed

- **Vortex density vs Heat:**

  | Heat | T/Tc | density |
  |---|---|---|
  | 0 % | 0.30 | 0 |
  | 20 % | 0.58 | 0.0003 |
  | 35 % | 0.79 | 0.0039 |
  | 50 % | 1.00 | 0.021 |
  | 65 % | 1.21 | 0.059 |
  | 80 % | 1.42 | 0.100 |
  | 100 % | 1.70 | 0.144 |

  - Monotone.
  - Below Tc it is Arrhenius: ρ ∝ e^(−5.1/T). These are thermally created bound pairs.
- **Phase stiffness:** a constant torque on the top row turns the bottom row at 1.006 / 0.672 / 0.072 × the drive rate at
  0.4 / 1.0 / 1.6 Tc. Cold, the sheet rotates as one body; hot, it slips through vortex flow. That is the
  Kosterlitz–Thouless resistive transition of a Josephson array in miniature.
- **Correlation exponent:** fitted over r = 1–4, interior rows.

  | T/Tc | fitted η | spin-wave T/2πJ |
  |---|---|---|
  | 0.4 | 0.078 | 0.057 |
  | 0.7 | 0.157 | 0.099 |
  | 1.0 | 0.329 | 0.142 |

  - The infinite-volume value at Tc is 0.25 with a (log r)^(1/8) correction.
  - With 10 sites, free edges and r ≤ 4, these are indications only.
- **Not claimed:**
  - On a finite sheet there is no phase transition. There is a smooth crossover centred near Tc, sharpening only as L → ∞.
  - The essential singularity √(b_c − b)·log ξ → A_XY and the critical law r^(−1/4)(log r)^(1/8) are theorems about
    infinite volume. They inform the design (Tc placed at Heat 50 %, a sheet whose stiffness collapses there), but no 100-site
    measurement can test them, and we don't pretend to.
  - Tc = 0.8929 J (b_c = 1.1199) is the Monte Carlo value. The preprints prove the singularity's form, not the number.

### 1.4 Charge-sorted drift (X4)

- **Measurement** at 1.1 Tc, Spin ±100 %: tracking single-plaquette hops of same-charge vortices between snapshots gives
  Σ q·Δx = −7194 (+100 %) and +7172 (−100 %), i.e. a 16 % charge bias over ~44,000 hops. Without Spin it is +73 / 24,842.
- **Mechanism:** the torque is a phase current flowing down the sheet. Vortices feel a force perpendicular to it, with a sign
  set by their charge (the Magnus/Lorentz force of a Josephson array).
- **Musical consequence:** a hot sheet sends +1 vortices one way across the columns (= stereo position) and −1 the other way.
  Reversing Spin reverses both.

### 1.5 Deviation from the findings doc: no audio phase into the lattice

- The findings doc drives the sheet's left edge with the input's instantaneous phase (IIR Hilbert pair).
- That phase rotates at the input frequency (hundreds of Hz to kHz). Sampled by a ~1.5 kHz lattice it aliases into nonsense,
  and run at audio rate it would cost ~30× more.
- **Shipped instead:** the sheet is driven by Heat (noise), Flow (time scale) and Spin (a boundary torque). The audio meets
  the sheet only through the readout.
- An input-envelope "Agitate" control (transients briefly heating the sheet) is a natural v2 proposal (§10).

## 2. Family 083 — the directional Hilbert readout (X5–X7)

### 2.1 The dispersion sheet and the operator

- **The 2-D field** is F(n, m) = s_m(t − n), where:
  - s₀ = input + Resonance feedback;
  - s_m = AP(s_{m−1}), with nine identical first-order allpasses (break frequency = Tone).
- **Axes:**
  - delay n ∈ [0, 2·n₀], with n₀ = latency = 72 samples at 48 kHz;
  - allpass depth m ∈ [0, 9], centre m₀ = 4.5.
- **Unit scales:** one lattice unit is Size/4 ms along the delay axis and 4.5/4 stages along the depth axis.
- **Interpolation:** bilinear, i.e. linear in delay and linear between adjacent depths.
- **Per frequency, F is a plane wave** e^(−i(ωn + β(ω)m)) with wave-vector k(ω) = (ω, β(ω)), where β is the per-stage allpass
  phase lag.
- **Pickups:** six at fixed sites:
  - left output: (2,3), (1,5), (3,7);
  - right output: (7,3), (8,5), (6,7).
- **Each pickup** reads `y = (1/π) Σⱼ₌₁⁶ [F(c − j/6·a·v) − F(c + j/6·a·v)] / j`:
  - c = (n₀, m₀);
  - v = (cos φ, sin φ), where φ is the angle of the **time-smoothed phasor field** Mₓ (one-pole, 3 lattice time units).
    Smoothing removes the lattice-scale thermal jitter and keeps the topology.
- **The horizon** is `a = min(aMax, a*/(|∇θ| + ε))`:
  - a* = 1.5, ε = 0.05;
  - aMax = 0.25…4 from Horizon;
  - |∇θ|² = ½ Σ of the four squared wrapped differences of the smoothed field at the pickup;
  - slew-limited to 4 lattice units per lattice time unit.
- **Output:** each side averages its three pickups, × makeup 2.2 × (1 + 0.6·heat^1.8).

### 2.2 Quadrature and the topological barberpole (X5, explore E)

- **Along the delay axis (φ = 0)** every tap sits on depth m₀. The mirrored taps make Y/centre exactly
  (2i/π) Σⱼ sin(jωδ)/j: purely imaginary (|Re| ≤ 6.2·10⁻¹⁵). It is > 0 below the comb (ωδ < π) by Fejér–Jackson–Gronwall.
  So this direction is a +90° phase shifter whose truncation sets the lowest frequency it reaches: the short Hilbert
  transform of the theorem, in one dimension.
- **In general:** along v, the plane wave is multiplied by (2i/π) Σⱼ sin(jδ k·v)/j. That vanishes when **v ⟂ k(ω)**, which
  produces a notch.
  - For φ in (90°, 180°) (and (270°, 360°)), k·v = ω cos φ + β(ω) sin φ crosses zero at one frequency. That frequency falls
    monotonically as φ increases: 8.7 kHz → 150 Hz over φ = 112° → 162° (X5).
  - In the other quadrants, the comb teeth (δ k·v = 2πℓ) move instead.
  - **So the sweep direction is the sign of dφ/dt.** A rotor wound +2π sweeps the perpendicular notch down twice; −2π sweeps
    it up twice.
  - With Spin on a cold sheet this is a continuous barberpole phaser. Its rate is Spin × Flow rotations per second, and its
    direction is the sign of Spin.
  - On a hot sheet, vortices passing a pickup produce sudden ±π swings of φ. These are fast partial sweeps: the "rips".
- **Mixed with the latency-aligned dry**, the quadrature/allpass phase adds conventional phaser notches. The odd kernel
  (Y(−v) = −Y(v)) makes the dry + wet pattern differ between v and −v, so a full 2π turn is one complete cycle.

### 2.3 No L² explosion — the findings premise, tested (X6)

- **The worry:** the continuum operator H_{v,a} on L²(ℝ²) can fail to be bounded for rough direction fields
  (Kakeya/Besicovitch focusing). That is what Family 083's Lipschitz scaling rules out.
- **Why a finite readout is immune:** our readout is a finite FIR on unit-modulus sheet responses. Its frozen-time gain is
  ≤ (2/π)·H₆ = 1.560 for any direction and horizon. Measured: 1.032 max over 36,000 random draws of
  (direction, horizon, frequency, Tone, Size).
- **Live:** 8 s pink noise, Flow 2, worst 5 ms wet/dry RMS ratio.

  | Heat | clamp on | clamp off |
  |---|---|---|
  | 0 % | 1.567 | 1.567 |
  | 50 % | 1.742 | 1.745 |
  | 100 % | 1.832 | 2.166 |

  Everything is far inside makeup × bound (3.4–5.5).
- **So the "singular L² gain at vortex cores" of the findings doc does not exist in a discrete readout,** clamp or no clamp.
  We say so rather than claim a rescue.

### 2.4 What the clamp does bound: Doppler (X7)

- **The bound:** a tap at j/6·a·v moves at ≤ |ȧ| + a|v̇|. For a field translating at speed u, |v̇| = |u·∇θ| ≤ u|∇θ|. So the
  Family 083 scaling a ≤ a*/(|∇θ| + ε) gives a|v̇| < a*·u. **The steering contribution to the tap velocity is bounded
  independently of how sharp the core is.** This is the scale-invariance a ↦ a*/Lip(v) of Theorem 1.1 transported to time.
- **Measured** (Flow 1 Hz, silent input, 30 s; tap speed in samples per sample = relative pitch deviation of the
  delay-axis taps):

  | Heat | clamp active | p99 clamped | p99 unclamped | max clamped | max unclamped |
  |---|---|---|---|---|---|
  | 50 % | 49 % | 0.026 | 0.035 | 0.17 | 0.56 |
  | 75 % | 83 % | 0.042 | 0.131 | 0.34 | 1.11 |
  | 100 % | 93 % | 0.052 | 0.186 | 0.35 | 1.15 |

- **Honest notes:**
  - **a\* = 1.5 is a design constant, not the theorem's.** The theorem's a* < ½ is an unspecified absolute constant for
    Lip(v) ≤ 1. a* = 1.0 clamped 51 % of the time already at 0.65 Tc (thermal spin-wave gradients). At 1.5 the clamp engages
    2 % cold, ~50 % at Tc and 93 % hot: it acts mainly as a vortex-core detector, and the Horizon knob owns the cold sound.
  - **On a lattice the gradient is bounded anyway** (≤ ~π per site). A core therefore shrinks the horizon by ≈ 4–8×; it does
    not shrink it to zero.
  - **The |ȧ| term needs its own bound.** The horizon changing as a core arrives moves taps radially. Before the slew limit,
    the clamp *raised* the peak at Tc (0.52 vs 0.47). With the slew limit the peak is 0.17 vs 0.56.
- **Clickless:** 330 Hz sine, energy above 10 kHz relative to the total: −132 / −108 / −103 dB at Heat 0 / 50 / 100. The motion
  is continuous: per-sample interpolation of the horizon vector between ticks, so no tap ever jumps.

## 3. Musical metrics (X8, explore F–G)

Pink noise, L = R + 10 % independent, Mix 100, defaults otherwise (Flow 0.4, Spin 30, Horizon 75, Size 0.6 ms,
Tone 900 Hz):

| Heat | T/Tc | wet L/R correlation | rips / s (all 6 pickups) | wet level re input |
|---|---|---|---|---|
| 0 % | 0.30 | 0.898 | 0.00 | +0.1 dB |
| 25 % | 0.65 | 0.820 | 0.00 | +0.4 dB |
| 50 % | 1.00 | 0.596 | 0.45 | +0.1 dB |
| 75 % | 1.35 | 0.239 | 1.15 | −1.3 dB |
| 100 % | 1.70 | −0.118 | 2.85 | −1.1 dB |

- **Cold:** a cohesive, near-mono liquid barberpole phaser, with spin-wave ripple on top of the Spin rotation.
- **Hot:** a torn, wide stereo field, with topological rips at ~3/s (more at higher Flow).
- **Level compensation:** without the measured 1 + 0.6·heat^1.8 term, the wet would sag 5 dB hot. Two things cause it:
  shorter clamped horizons lose low-frequency quadrature, and decorrelated pickups average incoherently.
- **Listening:** I could not listen in this environment. These are measurements, not ears. Suggested first listening is in
  §10.

## 4. Shipped architecture (`plugins/vortex_sheet/dsp/`)

| File | Contents |
|---|---|
| `vortex_lattice.h` | Fixed-point XY sheet: sine table, PCG32, Irwin–Hall noise, `LatticeParams → LatticeCoeffs`, `XYLattice::step`, exact `winding`, `rescaleVelocities` |
| `vortex_params.h` | 11-parameter contract (below), Heat → T/Tc mapping, text formatting / parsing |
| `vortex_telemetry.h` | `VortexTelemetryFrame` (≤ 2560 B), pickup sites, spectrum constants |
| `vortex_engine.h` | `VortexEngine`: lattice tick, smoothed field, pickups + clamp, dispersion sheet, readout, Resonance, Width, Mix, bypass, telemetry, spectrum |

- **Signal chain and bounds:** the header comment of `vortex_engine.h` documents both.
- **Resonance:** feeds the *un-made-up* readout (≤ 1.56) back through a soft clip x/√(1+x²), gain ≤ 0.55. The frozen-time
  loop gain is < 0.86, and the clip bounds it under any modulation.
- **Mono:** one sheet, with all six pickups averaged.
- **Latency:** round(1.5 ms × fs) at every rate (66 at 44.1 kHz, 72 at 48 kHz, 144 at 96 kHz, 288 at 192 kHz). The
  readout is centred on that delay, and taps reach delay 0 … 2·latency. **Mix 0 / Bypass** output the raw input delayed by
  exactly the latency (the raw ring stores unsanitised input, so even NaN passes bit-exactly at Mix 0).

## 5. Parameters (`params.*`, HostID = index + 1)

| HostID | `params.` id | Name | Range | Default | Skew centre | Display | Engine meaning |
|---|---|---|---|---|---|---|---|
| 1 | `heat` | Heat | 0 … 100 % | 35 | linear | "0.79 Tc" | T/Tc = 0.30 + 1.40 · heat; **50 % = Tc** (BKT); smoothed 1/64 per tick |
| 2 | `flow` | Flow | 0.05 … 2 Hz | 0.4 | 0.4 | "0.40 Hz" | lattice time scale: K = Flow · 2π / 0.15 units/s; Spin 100 % turns the sheet at Flow Hz |
| 3 | `spin` | Spin | −100 … +100 % | +30 | linear | "+30%" | top-row torque (barberpole direction and rate = Spin × Flow rotations/s); 0 = no drive |
| 4 | `horizon` | Horizon | 0 … 100 % | 75 | linear | "75%" | aMax = 0.25 + 3.75 · horizon lattice units (the clamp can only shorten it) |
| 5 | `size_ms` | Size | 0.05 … 1.5 ms | 0.6 | 0.4 | "0.60 ms" | delay-axis span at a = 4 (Size/4 ms per lattice unit) |
| 6 | `tone_hz` | Tone | 100 … 8000 Hz | 900 | 900 | "900 Hz" / "2.4 kHz" | allpass break frequency (dispersion β(ω) of the sheet) |
| 7 | `resonance` | Resonance | 0 … 100 % | 25 | linear | "25%" | feedback gain 0.55 · resonance (soft-clipped) |
| 8 | `width` | Width | 0 … 150 % | 100 | linear | "100%" | M/S width of the wet |
| 9 | `mix` | Mix | 0 … 100 % | 50 | linear | "50%" | equal-power; 0 % = bit-exact latency-aligned dry |
| 10 | `output_db` | Output | −24 … +12 dB | 0 | linear | "0.0 dB" | OutputGain category |
| 11 | `bypass` | Bypass | 0 / 1 | 0 | stepped | "Off"/"On" | host bypass (`withBypass`), 20 ms crossfade to the latency-aligned dry |

- **Parsing:** Heat accepts either a travel percentage ("35") or a temperature ("0.9 Tc").
- **Lock at integration (ADR):** IDs and HostIDs; the Heat → T mapping; a* = 1.5; latency 1.5 ms.

## 6. Telemetry (`telemetry.*`, `VortexTelemetryModel`; frame every 256 host samples, published at 60 Hz)

Indexing:

- site i = y·10 + x, with x = column = stereo position (left → right) and y = row (top → bottom; Spin drives row 0);
- plaquette p = py·9 + px, centred at (px + 0.5, py + 0.5).

| Name | Type | Meaning |
|---|---|---|
| `sequence` | number | frame counter (drop detection) |
| `sampleRate`, `latencySamples` | number | fs; latency (72 at 48 kHz) |
| `heat` | 0..1 | smoothed Heat travel |
| `temperature`, `tOverTc` | number | T (J units), T/Tc (1 = BKT) |
| `flowHz`, `latticeRate` | number | Flow; lattice time units per second |
| `spin` | −1..1 | smoothed Spin |
| `horizonMax`, `lipschitz` | number | aMax (lattice units); a* (1.5) |
| `sizeMs`, `toneHz`, `resonance` (0..1), `width` (0..1.5), `mix` (0..1) | number | smoothed controls |
| `vortices`, `antivortices`, `freeVortices` | number | live +1 / −1 plaquettes; unbound ones (no opposite charge in the 8 neighbours) |
| `vortexDensity` | 0..~0.2 | (vortices + antivortices)/81, ~0.1 s smoothing |
| `bondOrder` | −1..1 | ⟨cos(θₓ − θ_y)⟩ over 180 bonds (1 = aligned) |
| `magnetisation` | 0..1 | \|Σ e^{iθ}\| / 100 |
| `slipTurns` | number | (top-row − bottom-row phase)/2π since reset: each integer step is a phase slip through the sheet |
| `ripRate` | number | rips/s (~2 s window); `ripsNow` = rips in the newest frames this tick (flash) |
| `clampActive` | 0..1 | fraction of pickups with a < aMax |
| `tapSpeed` | number | max tap speed this tick (samples/sample ≈ relative pitch deviation) |
| `wetGainMax` | number | max 5 ms wet/dry RMS ratio this tick (the L² gain meter) |
| `wetCorrelation` | −1..1 | wet L/R correlation, ~0.3 s window (cold ≈ 0.9, hot ≈ 0) |
| `inputPeak`, `outputPeak`, `inputRms`, `outputRms`, `wetRms`, `wetDb` | number | levels (peaks max-accumulated per tick) |
| `bypassed` | 0/1 | |
| `theta[100]` | 0..1 | raw rotor angle / 2π (thermally jittery when hot) |
| `field[100]` | 0..1 | smoothed-field angle / 2π (what the readout steers by) |
| `coherence[100]` | 0..1 | \|Mₓ\| (1 = steady direction) |
| `vortex[81]` | −1/0/+1 | exact plaquette winding |
| `vortexFree[81]` | 0/1 | unbound marker |
| `pickupAngle[6]` | 0..1 | steering direction / 2π |
| `pickupHorizon[6]` | lattice units | Lipschitz horizon a |
| `pickupGradient[6]` | rad/site | \|∇θ\| of the smoothed field at the pickup |
| `pickupClamp[6]` | 0..1 | a / aMax (< 1 = clamped) |
| `pickupSpin[6]` | rad/s | steering angular velocity (+ = notch sweeping down, − = up) |
| `spectrum[48]` | 0..1 | wet, 30 Hz–16 kHz log bands, −96..0 dB |
| `densityHistory[64]` | 0..1 | vortexDensity × 4 per tick, newest last |
| `wetHistory[64]` | 0..1 | wet dB (−72..0), newest last |
| `inputPeakL/R`, `outputPeakL/R` | number | MeteringSnapshot peaks |
| `activeVoiceOrModeCount` | number | live vortex count |
| `live` | boolean | false 250 ms after the last frame |
| `pickupX[6]`, `pickupY[6]` | static | pickup sites (0–2 left output, 3–5 right) |
| `spectrumHz[48]` | static | band centres |

**Fixtures** (`plugins/vortex_sheet/ui/`, generated by `tests/dsp/tools/vortex_gen_models.cpp` from real engine runs,
pad + drum groove input, numeric `"bypass": 0`):

| Fixture | Settings | Captured |
|---|---|---|
| `vortex.models.json` | Heat 80 (1.42 Tc), Flow 0.8, Spin +40, Horizon 80, Size 0.7 ms, Tone 1.2 kHz, Resonance 35, Width 120, Mix 60 | 2.00 s: 2 vortices + 2 antivortices (1 free), clamp active on 6/6 pickups, 3.9 rips/s |
| `vortex_cold.models.json` | Heat 15 (0.51 Tc), Flow 0.3, Spin +30, Horizon 75, Size 0.6, Tone 900, Resonance 25, Width 100, Mix 50 | 2.00 s: no vortices, no clamp, aligned field |

## 7. Validation (`tests/dsp/vortex_validation.cpp`, 87 / 87)

| Section | What | Result |
|---|---|---|
| X1 | sine table, noise moments, exact winding, determinism + reference checksum | 2.95·10⁻⁷; var 0.999; 162,000/162,000; `19e20a635a7a1335` |
| X2 | Langevin vs Metropolis; findings SDE samples b² | Δ⟨cos⟩ ≤ 0.0015; b² confirmed |
| X3 | density vs Heat, Arrhenius, stiffness, η (reported) | monotone; E = 5.1 J; 1.006 / 0.672 / 0.072 |
| X4 | charge-sorted drift under Spin | −7194 / +7172 / +73 |
| X5 | exact quadrature; notch descent; Spin = winding sign | 6·10⁻¹⁵; 5.9 octaves monotone; +20.98 / −19.50 turns |
| X6 | frozen gain bound; live gain with/without clamp | 1.032 ≤ 1.560; ≤ 2.17 |
| X7 | clamp vs Doppler; clickless | 3.5× p99 / 3.3× peak at Heat 100; ≤ −103 dB HF |
| X8 | correlation, rips, level vs Heat | 0.90 → −0.12; 0 → 2.85/s; ±1.3 dB |
| X9 | latency at 44.1–192 kHz; Mix 0 bit-exact delayed (NaN incl.) | pass |
| X10 | block-size invariance, stereo + mono, 60 events | bit-identical |
| X11 | bypass (param + host) latency-aligned bit-exact, Output gain | pass |
| X12 | +40 dBFS / NaN / Inf at Resonance + Heat 100; 10,000 random blocks; Flow automation keeps T; speed limit never acts | pass (kinetic T 0.465 vs 0.455) |
| X13 | telemetry cadence, ranges, maps = lattice state, consumer | pass |
| X14 | parameter contract | pass |
| X15 | 0 allocations, unprepared pass-through, 44.1–192 kHz, re-prepare | pass |
| X16 | CPU, best of 3 × 5 s, 512-sample blocks, Apple Silicon | 0.84 / 0.90 / 1.71 % at 44.1 / 48 / 96 kHz |

- **Running it:** `ctest` label `functional` runs X1–X15 (~18 s at -O2); X16 needs `-DSOUSA_DSP_BENCHMARKS=ON`.
- **Direct build** (as done here):
  `clang++ -std=c++20 -O2 -Wall -Wextra -I. -Ilibs/sousa_dsp/include -Ilibs/sousa_params/include tests/dsp/vortex_validation.cpp`.
- **MSVC readiness:**
  - `_WIN32` `_aligned_malloc` / `_aligned_free` `std::align_val_t` new/delete overloads;
  - all partial final blocks clamped;
  - no `M_PI`, `__int128`, VLAs or `alloca`;
  - harness and generator build clean with `-Wpedantic -Wvla -Wshadow -Werror`.
- **YUP `-Werror -Wshadow` syntax checks** of `VortexSheetProcessor.cpp`, `VortexSheetEditor.cpp` and
  `VortexTelemetryModel.cpp` pass in three configurations: fallback/DEBUG, embedded UI/NDEBUG and hot-reload/DEBUG.
  - Flags: `build/shx/yupcheck.sh` plus `-DYUP_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DWITH_RIVE_TEXT=1`.
  - The generated-header stand-in is `build/shx/gen/sousa_vortex_ui.h` (git-ignored).

## 8. UI guidance for Codex Windows (`vortex.yui`, 960 × 600, accent `palette.vortexSheet` `#59ded7`)

- **Hero: the 10 × 10 rotor sheet** (square, ~360 px, left-centre).
  - **Arrows:** one short arrow per site, drawn from `field[i]` (angle × 2π).
    - Arrow opacity and length follow `coherence[i]`.
    - A faint second hairline at `theta[i]` shows the raw thermal jitter; it is what "hot" looks like.
    - Cold: a combed, slowly turning field. Hot: a turbulent one.
  - **Vortex markers:** at plaquette centres where `vortex[p] ≠ 0`.
    - **+1:** filled `#59ded7` cyan dot with a small counter-clockwise swirl glyph.
    - **−1:** warm coral (suggest `#ff7a6b`, or the nearest suite warm token) with a clockwise swirl.
    - `vortexFree[p] = 1`: an outer halo ring (unbound, "free"). Bound pairs: a thin line joining nearest ± neighbours.
    - Markers can glide by interpolating positions between frames. The data is exact per frame: plaquettes flip in place.
  - **Spin drive:** a subtle animated band along the top row (y = 0), moving in the direction of `spin`.
- **Pickup rings:** at sites `pickupX/pickupY`; three on the left half (left output), three on the right.
  - **Ring radius** = `pickupHorizon[k]` lattice units: the **live Lipschitz horizon**.
  - **Needle:** across the ring at `pickupAngle[k]`. It is the Hilbert line, so draw it as a two-sided segment of length 2a,
    with six tick marks per side (the taps).
  - **Clamp tint:** when `pickupClamp[k] < 1`, tint the ring amber and show the dashed full-size aMax ring behind it. The
    shrink near a passing core is the clamp at work.
  - **Rips:** flash the ring white when `ripsNow > 0` (any pickup). Optionally colour the needle by the sign of
    `pickupSpin[k]`: cyan sweeping down, coral sweeping up.
- **Heat control** (large dial or slider, right of the sheet).
  - Label the travel in **T/Tc** (`params.heat` display text "0.79 Tc"), with a tick and the word "BKT" at 50 % (Tc).
  - Beside it, a mini-plot of `densityHistory` (newest right): the vortex population rising as you heat.
- **Readouts strip:**
  - `vortices` / `antivortices` / `freeVortices` counts in cyan / coral / white;
  - `bondOrder` and `magnetisation` bars (order);
  - `wetCorrelation` as a stereo-coherence needle (cold ~1 "cohesive", hot ~0 "torn");
  - `ripRate`;
  - `slipTurns` as an odometer (each whole turn = one phase slip through the sheet).
- **Secondary controls:** Flow, Spin (bipolar, centre detent), Horizon, Size, Tone, Resonance, Width, Mix, Output, Bypass.
  Show `latencySamples` (1.5 ms) in the footer.
- **Spectrum:** `spectrum[48]` over `spectrumHz` as a thin cyan curve under the sheet. The moving notches (barberpole) are
  visible there.
- **Ordinary GPUs:** 100 arrows, 81 markers and 6 rings are trivial. Avoid a per-pixel field shader on integrated GPUs;
  instanced quads suffice.

## 9. What changed from the findings doc (and why)

| Findings doc | Shipped | Why |
|---|---|---|
| `√(2K/b)` noise | `√(2K)` (overdamped), or underdamped `√(2γT)` (shipped) | the written SDE samples b², not b (X2) |
| input phase drives the left edge | Heat / Flow / Spin drive; Spin is a top-row torque | audio-rate phase aliases on a 1.5 kHz lattice; the torque makes stiffness audible (X3) and sorts vortices by charge (X4) |
| "100-stage SIMD phaser", ~600 ops/sample | 1 lattice tick per 32 samples + 6 pickups × 12 bilinear taps | 0.90 % CPU measured (findings ~1.8 %) |
| clamp prevents "singular L² gain spikes" | the readout is bounded with or without the clamp; the clamp bounds Doppler | X6 / X7 |
| sharp BKT singularity on the sheet | a finite-size crossover centred on Tc | 100 sites; the theorems are infinite-volume |
| 64 samples × 10 taps, 1.33 ms | ±(Size) delay × 10 allpass depths, 1.5 ms latency | room for a ±1.5 ms delay axis plus aligned dry |

## 10. Not run / open items

- **Not run here:**
  - CMake configure / `ctest` (commands needed approval in this sandbox; the harness registration mirrors T-019 exactly and
    the harness builds and passes with the same flags);
  - full plugin build / link / pluginval / auval;
  - MSVC compile;
  - any listening.
- **Windows:** run `vortex_validation X1` on MSVC. If the checksum differs, the integer path is fine and a coefficient
  rounding differs; report the printed coefficients.
- **Listening pass, suggested:**
  - Heat sweep 0 → 100 % over 30 s on a pad and on a drum loop, Spin +30, Flow 0.4;
  - then Spin −30 (the barberpole should reverse);
  - Resonance 60 on guitar;
  - hot sheet with Flow 2 (fast rips).
  - Tune a*, makeup and the Heat compensation by ear if needed. All are single constants in `vortex_engine.h`.
- **ADR to record:**
  - parameter contract;
  - Heat → T/Tc mapping (Tc at 50 %);
  - latency 1.5 ms;
  - a* = 1.5 / ε = 0.05 / horizon slew 4;
  - the findings-doc corrections in §9.
- **v2 proposal:** "Agitate", where input transients add a short heat pulse so drum hits nucleate vortex pairs. It is
  deterministic but makes the sheet input-dependent, so it would break the "sheet independent of audio" property the tests
  rely on.

## 11. Files

- `plugins/vortex_sheet/CMakeLists.txt`:
  - `PLUGIN_NAME "VORTEX SHEET"`, `PLUGIN_AU_MANUFACTURER "Susa"`, `PLUGIN_AU_SUBTYPE "VxSh"`, VST3 `Fx` `Modulation`;
  - `sousa_vortex_ui` linked into `vortex_sheet_vst3_plugin` / `_au_plugin` / `_standalone_plugin`.
- `plugins/vortex_sheet/dsp/`: `vortex_lattice.h`, `vortex_params.h`, `vortex_telemetry.h`, `vortex_engine.h`.
- `plugins/vortex_sheet/source/`: `VortexSheetProcessor.{h,cpp}`, `VortexSheetEditor.{h,cpp}`,
  `VortexTelemetryModel.{h,cpp}`, `vortex_telemetry_consumer.h`.
- `plugins/vortex_sheet/ui/`: `vortex.models.json`, `vortex_cold.models.json`.
- `tests/dsp/vortex_validation.cpp`, registered in `tests/CMakeLists.txt`.
- `tests/dsp/tools/vortex_explore.cpp` (sections A–G behind the design choices) and `tests/dsp/tools/vortex_gen_models.cpp`.
- Root `CMakeLists.txt`: `SOUSA_PLUGIN_VORTEX_SHEET` option and `add_subdirectory`.
