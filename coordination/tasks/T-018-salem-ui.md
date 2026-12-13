# Task T-018: 06 SALEM FRACTALIZER `.yui` UI Implementation & Headless Renders

- **Task ID:** `T-018`
- **Owner:** Codex Windows (GUI Implementation & Graphics Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Clone:** `gui-win/T-018-salem-ui` (`C:\Users\jbayl\Music\sousaplug\repo`)
- **Allowed Paths:** `plugins/salem_fractalizer/ui/`, `coordination/handoffs/T-018-salem-ui-report.md`

## Context
**05 BLOOM MATRIX** is built, passing 8/8 CTest + `pluginval` strictness-5, and installed! Now we build the UI for **06 SALEM FRACTALIZER** (reserved accent `palette.salemFractalizer` `#efcc69` — crystalline amber-gold).

Claude Opus completed `T-017` (`coordination/handoffs/T-017-salem-fractalizer-report.md`) with 104/104 ASan+UBSan `-Werror` checks PASS, 0.71% M4 CPU, exact 11-parameter & telemetry tables (§5–§6), UI design notes (§8), and **three** real-engine fixtures (`salem.models.json` on Salem I, `salem_dust.models.json` at generic transcendental β = 1.79, and `salem_lock.models.json` at Golden Ratio showing a real harmonic lock).

## Goals & Acceptance Criteria
1. **Author `plugins/salem_fractalizer/ui/salem.yui`** (960 × 600, importing `"../../../libs/sousa_ui/yui/controls.yui"`, using `palette.salemFractalizer` `#efcc69`):
   - Bind all 11 `params.*` (numeric `bypass: 0/1`, bind with `params.bypass >= 0.5`) and all relevant `telemetry.*` fields from all three fixtures.
   - **Hero Visual A — Complex-Plane Galois Constellation:** Unit circle + real/imaginary axes plotting `rootRe[4]` / `rootIm[4]` (`β` outside, `1/β` inside, `e^{±iθ}` on the unit circle). When `salemResidual < 1e-6`, snap gold and display the exact integer polynomial `x⁴ − a x³ + b x² − a x + 1`; otherwise display live decimal `quarticA` / `quarticB` honestly.
   - **Hero Visual B — Spectrum + Choir Lattice & Fold/Bernoulli Diagnostics:** Log-x `spectrum[48]` at `spectrumHz` with the 5 `voiceHz` choir lines overlaid (`voiceLevel` alpha), `foldCurve[33]` over `[-1.5, 1.5]` with ghosted identity diagonal, `bits[64]` 1-bit punch-tape strip + `bitDensity`, and `histogram[32]` (`ν₁/β finite-time`).
   - **Algebraic Detent Ruler:** Horizontal `1.05–2.00` ruler with ticks at `landmarkBetas[15]` colored by `landmarkClasses[15]` (Salem-4 in `#efcc69`, Pisot pale gold, rational white, quadratic grey, Lehmer dim), capture brackets (`captureRadii`), `betaHistory` comet trail, active landmark name (`landmarkNames[landmarkIndex]`), and `captured` / `lock` indicator.
   - **Full 11-parameter deck** (`Beta`, `Detent`, `Crush`, `Fold`, `Crystal`, `Root`, `Ring`, `Spread`, `Mix`, `Output`, `Bypass`), stereo `IN`/`OUT` meters, and independent `Display` reduced-motion / reduced-GPU toggle.
2. **Mandatory Headless Verification & Renders (`yup_yui_tool.exe`):**
   - `verify`, `lint --strict`, and `inspect --size 960x600` against ALL THREE fixtures (`salem.models.json`, `salem_dust.models.json`, `salem_lock.models.json`) (**0 errors, 0 warnings, 0 layout warnings**).
   - Render 960×600 (`--scale 1`) previews into `plugins/salem_fractalizer/ui/previews/salem_detent.png`, `salem_dust.png`, and `salem_lock.png` (and verify `--scale 2`).
3. Commit cleanly on `gui-win/T-018-salem-ui` with a concise handoff report in `coordination/handoffs/T-018-salem-ui-report.md`.
