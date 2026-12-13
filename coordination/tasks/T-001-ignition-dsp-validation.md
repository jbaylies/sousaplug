# Task T-001: Independent Mathematical & DSP Validation for IGNITION (Family 143)

- **Task ID:** `T-001`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `READY`
- **Git Branch / Worktree:** `dsp/T-001-ignition-validation` (`wt-dsp`)
- **Allowed Paths:** `libs/sousa_dsp/`, `plugins/ignition/dsp/`, `tests/dsp/`, `coordination/handoffs/T-001-ignition-dsp-report.md`
- **Dependencies:** Phase 2 scaffold complete

## Context (Why This Matters)
**IGNITION** is our first vertical-slice plugin (ADR-004). The research brief (`REALTIME_DSP_FINDINGS.md`, Family 143 — Quintic Liénard Two-Cycle Theorem) proposes a subcritical bistable ZDF resonator:
$$\frac{dx}{dt} = \omega_0 \Big( y - \varepsilon \big[ \alpha_1 x - \alpha_3 x^3 + \alpha_5 x^5 \big] \Big) + g_{\text{in}} u(t), \qquad \frac{dy}{dt} = -\omega_0 x$$
with $\alpha_1 = r_1^2 r_2^2$, $\alpha_3 = \frac{4}{3}(r_1^2 + r_2^2)$, $\alpha_5 = \frac{8}{5}$, claiming exact inner unstable threshold $r_1$, outer stable limit cycle $r_2$, `0.0 ms` latency, `< 0.3%` CPU (up to 24 modes), and saddle-node `Quench` release.

We treat all claims in `REALTIME_DSP_FINDINGS.md` as hypotheses—your independent mathematical judgment and candid critique are exactly what we need before writing the plugin wrapper or locking the GUI telemetry contract.

## Goals & Acceptance Criteria
1. **Verify the Continuous-Time Math:** Independently check the averaging integral $Q(s, 0)$ for the generalized $(\alpha_1, \alpha_3, \alpha_5)$ parameterization. Confirm whether $\alpha_1, \alpha_3, \alpha_5$ actually place the limit cycles at $r_1, r_2$ for small $\varepsilon$, and characterize how large $\varepsilon$ can get before relaxation distortion or numerical stiffness breaks the averaging approximation.
2. **Design & Stress-Test the Discretization:** Evaluate ZDF trapezoidal integration (scalar quintic Newton-Raphson) vs. alternatives at `44.1 / 48 / 96 kHz` across `20 Hz – 16 kHz`:
   - Check Newton convergence, monotonicity/uniqueness of the root for large $\omega_0 T$ and large input spikes, and fallback safety (zero NaN/Inf).
   - Assess aliasing of the $x^3, x^5$ nonlinearities and recommend whether `2×`/`4×` oversampling is needed (and its CPU/latency cost).
3. **Propose IGNITION's Parameter & Telemetry Contract:**
   - Exact parameter list (IDs, ranges, units, skews, smoothing times) for Single-Filter and Sympathetic Chord modes.
   - Compact trivially copyable phase-space telemetry struct `(x, y, radius, latchedState, ...)` for `sousa::LockFreeTelemetryRing`.
4. **Deliverable:** Write a clear, concise engineering report in `coordination/handoffs/T-001-ignition-dsp-report.md` (and optional header-only prototype + standalone test if helpful). Push back on any claim in the research brief that doesn't hold up in practice!
