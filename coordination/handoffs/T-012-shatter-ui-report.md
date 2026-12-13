# T-012 · 03 DIMENSIONAL SHATTER

Codex Windows · `gui-win/T-012-shatter-ui` · Ready for integration

[Editor](../../plugins/dimensional_shatter/ui/shatter.yui) · [2.00D crystal](../../plugins/dimensional_shatter/ui/previews/shatter_2d.png) · [3.00D hall](../../plugins/dimensional_shatter/ui/previews/shatter_3d.png)

## Implementation

- The shared controls and violet palette drive a 960 × 600 editor with all 9 parameters and 35 telemetry fields. Lattice and Detail are local views. Numeric bypass dims the lattice and leaves stereo metering and controls available.
- The 144 diamonds show relative node RMS. Smoothed Dimension drives the fold with squared coupling. The 24 sheet seams fade out as the 108 vertical links appear. Spatial spread and localization describe current energy distribution.
- Size and Decay use the processor's power curve. The 1.5492 s midpoint over 0.2–12 s implies a Decay exponent near 0.320, correcting the 0.4204 comment in T-011 and shatter_params.h.
- Reduced motion fixes node size and removes halos. Reduced GPU removes halos and inner facets. Both work independently. The existing 60 Hz editor would need changes for 10/30 Hz plot sampling and timed peak holds.

## Windows headless checks

Prebuilt yup_yui_tool.exe on NVIDIA GeForce RTX 3080, with each fixture passed via `--models`.

| Fixture | verify | lint --strict | inspect --size 960x600 | PNG 1× / 2× |
|---|---|---|---|---|
| shatter.models.json | Pass | Pass | 0 layout warnings | 960×600 / 1920×1200 |
| shatter_3d.models.json | Pass | Pass | 0 layout warnings | 960×600 / 1920×1200 |

Zero errors or warnings. Checked PNG dimensions at both scales and retained the 1× previews. Also reviewed temporary renders of a synthetic 2.75D fold, Detail, bypass with both preferences, and missing data.

Integration remains untested in a host. Enable `SOUSA_SHATTER_UI_VERIFY=ON` for the first build. Check live automation, input gestures, display toggles, DPI changes and integrated GPU frame times in the built editor.
