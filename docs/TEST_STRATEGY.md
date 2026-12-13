# Test & Validation Strategy

1. **DSP Unit Tests (Google Test):** Mathematical invariants, numerical stability (silence, impulses, NaN/Inf recovery, extreme automation, 48–96 kHz), CPU benchmarks, and zero-allocation checks.
2. **YUI / Visual Verification (`yup_yui_tool`):** `verify`, `lint --strict`, `inspect` (layout bounds warnings), and headless `render` + reference diffing.
3. **Plugin Format Validation:**
   - macOS: `pluginval --strictness-level 5` (VST3) + `auval` (AUv2)
   - Windows: `pluginval --strictness-level 5` (VST3)
   - Linux: Compile + symbol/ABI smoke check in `yup-plugins-linux:amd64`
4. **DAW Listening & Integration:** Ableton Live 12 Suite, REAPER (macOS & Windows), Cubase 11 (Windows).
