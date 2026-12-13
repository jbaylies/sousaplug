# Task T-002: IGNITION DSP Polish, ADAA Color Stage, 24-Voice SIMD Bank & Models Fixture

- **Task ID:** `T-002`
- **Owner:** Claude Opus (DSP Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Worktree:** `dsp/T-001-ignition-validation` (`wt-dsp`)
- **Allowed Paths:** `libs/sousa_dsp/`, `plugins/ignition/dsp/`, `plugins/ignition/ui/ignition.models.json`, `tests/dsp/`, `coordination/handoffs/T-001-ignition-dsp-report.md`, `coordination/handoffs/T-002-ignition-simd-report.md`

## Locked Decisions (ADR-006)
1. **16-parameter contract & 520-byte `IgnitionTelemetryFrame`** from your `T-001` report are **LOCKED**.
2. **Post-core `Color` stage (0–100%):** Approved (1st-order ADAA asymmetric waveshaper, 0-latency).
3. **Chord mode stereo:** Mono-sum 24-voice bank with stereo panning across voices.
4. **Input protection:** `tanh` soft-clip pre-stage.
5. **Bloom cap:** $\mu \le 0.2$, `1×` core (0 latency).

## Goals & Acceptance Criteria
1. **Resolve the `T3`/`T4` empirical findings** from our M4 run:
   - Diagnose why low-$f_0$ (`20/100/440 Hz`) occasionally needed 13–16 Newton iters + bisection, and why `T4` had ~26k–30k unconverged trials out of 480k (all 0 NaN/Inf). Tighten the solver/stopping criterion so normal audio-rate solves converge in ≤ 4 iterations and stress trials converge cleanly.
   - Document the rational submultiple locking (`f0 = fs/6, fs/4, fs/3`) above `fs/7` honestly in the report (and adjust `T3`'s assertion or clamping if appropriate).
2. **Implement the 24-voice SoA SIMD bank** (portable C++20 / NEON-friendly 4-wide lane structure, stereo voice panning, `1/sqrt(latched + 1)` gain compensation, 16-sample coefficient sub-blocking) + **ADAA `Color` stage** + **input soft-clip**.
3. **Compile & run** your full validation + CPU benchmark suite in `/tmp` on Apple M4 (`clang++ -std=c++20 -O2 -Wall -Wextra`) and confirm all checks pass + measure actual 24-voice SIMD CPU %.
4. **Write `plugins/ignition/ui/ignition.models.json`** matching the locked 16 parameters and `IgnitionTelemetryFrame` fields so Codex Windows can render & verify IGNITION's `.yui` UI headlessly.
5. **Update `T-001-ignition-dsp-report.md` (filling in measured numbers) and write `coordination/handoffs/T-002-ignition-simd-report.md`**.
