# Task T-024: 09 ECOSYSTEM & GLASS MEMORY `.yui` UI Implementation & Headless Renders

- **Task ID:** `T-024`
- **Owner:** Codex Windows (GUI Implementation & Graphics Lead)
- **Status:** `IN_PROGRESS`
- **Git Branch / Clone:** `gui-win/T-024-ecosystem-ui` (`C:\Users\jbayl\Music\sousaplug\repo`)
- **Allowed Paths:** `plugins/ecosystem_glass/ui/`, `coordination/handoffs/T-024-ecosystem-ui-report.md`

## Context
**08 VORTEX SHEET** is built, passing 11/11 CTest + `pluginval` strictness-5, and installed! Now we build the **9th and final UI of the Sousaplug suite**: **09 ECOSYSTEM & GLASS MEMORY** (reserved accent `palette.ecosystem` `#b3d978` — bioluminescent moss-lime).

Claude Opus completed `T-023` (`coordination/handoffs/T-023-ecosystem-glass-report.md`) with 185/185 checks PASS, 0.53% M4 CPU, exact 15-parameter & telemetry tables (§4–§5), UI design notes (§7), and two real-engine fixtures (`ecosystem.models.json` aged living state: `φ = 0.73`, `voiceT60 = 3.5 s`, 40 voices & `ecosystem_pluck.models.json` young pluck state: `φ = 0.03`, `voiceT60 = 0.44 s`).

## Goals & Acceptance Criteria
1. **Author `plugins/ecosystem_glass/ui/ecosystem.yui`** (960 × 600, importing `"../../../libs/sousa_ui/yui/controls.yui"`, using `palette.ecosystem` `#b3d978`):
   - Bind all 15 `params.*` (numeric `bypass: 0/1`, bind with `params.bypass >= 0.5`) and all relevant `telemetry.*` fields from both fixtures.
   - **Hero Visual A — 4-Node Reaction-Cycle Organism (left):**
     - Four reaction complexes (`complexes[16]`) on a ring with directional arrows `R0 → R1 → R2 → R3` (thickness = `flux[r]`, glow = `rate[r]`, subtle `hibernation` slow-pulse).
     - Inside the ring: 4 band cells (`Sub`, `Low-Mid`, `Presence`, `Air`) with radius ∝ `population[i]` and `gainDb[i]` readout, plus `orbitX`/`orbitY` + `orbitHistory` mini breathing scope, `populationHistory[256]` stacked mass trace (constant sum = 4!), and `permanenceFloor` ("ε") floor marker.
   - **Hero Visual B — Hold-Age Gauge (center):**
     - Arc from `"Young"` to `"Fossil"` driven by `fossilFraction`, readouts of `glassAge` & `voiceT60`, `fossilHistory[64]` trace, `presence` `"Held"` badge, `glassClock` cooling dim, and 4-bar critical-spectrum strip (`edgeX` / `edgeG`).
   - **Hero Visual C — 8×8 Frustrated SK Spin-Glass Lattice (right):**
     - 64 cells (`spin[64]` cool blue − / moss-lime +, frost crystallization `|fossil[64]|`, inner voice dot `voice[64]`), preserving raw neighbor frustration.
   - **Full 15-parameter control deck** cleanly organized (Organism: `Metabolism`, `Hunger` bipolar, `Depth`, `Drive`, `Low X`, `Mid X`, `High X` + `spectrum[48]`; Glass: `Glass`, `Age Time`, `Freeze`, `Decay`, `Tune`; Global: `Mix`, `Output`, `Bypass`), stereo `IN`/`OUT` meters, and independent `Display` reduced-motion / reduced-GPU toggle.
2. **Mandatory Headless Verification & Renders (`yup_yui_tool.exe`):**
   - `verify`, `lint --strict`, and `inspect --size 960x600` against BOTH `ecosystem.models.json` and `ecosystem_pluck.models.json` (**0 errors, 0 warnings, 0 layout warnings**).
   - Render 960×600 (`--scale 1`) previews into `plugins/ecosystem_glass/ui/previews/ecosystem_aged.png` and `ecosystem_pluck.png` (and verify `--scale 2`).
3. Commit cleanly on `gui-win/T-024-ecosystem-ui` with a concise handoff report in `coordination/handoffs/T-024-ecosystem-ui-report.md`.
