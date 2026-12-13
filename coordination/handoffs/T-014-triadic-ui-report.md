# T-014 — 04 TRIADIC PHANTASM UI

Implemented on `gui-win/T-014-triadic-ui` in [triadic.yui](../../plugins/triadic_phantasm/ui/triadic.yui). The entry imports the shared controls, uses `palette.triadicPhantasm` and references all 9 parameters and 45 telemetry fields. Both engine fixtures are unchanged.

## Signal display

- The header selects Self, Ghost or Imprint. Source shows the effective routing, including SC Fallback before latch and SC Silent when a cross route loses aux audio. Numeric bypass dims the plot and leaves the stereo meters active.
- Mirrored read lines follow the smoothed slope triple. The D/S bar shows the Resonance setting. Triad Lock measures `triadResonance` independently.
- Click or drag across the 32 log bands, or use left/right with the plot focused. The selected band reports centre frequency, dry and wet dBFS and wet energy share. Blue caps mark dry levels. Pink diamonds mark wet levels, with brighter halos for higher phantom share. The floor is −96 dBFS.
- Display opens Signal details and two independent local preferences. Reduced motion quantizes bar heights, fixes diamond size and removes spectral halos. Reduced GPU removes glows and slope ticks. Numeric readings retain full source precision before formatting.

## Windows headless checks

Used the supplied prebuilt `yup_yui_tool.exe` on the RTX 3080. Compared referenced field names with both JSON models. Ran `verify`, `lint --strict`, `inspect --size 960x600` and `render --size 960x600` with each model and checked decoded PNG dimensions at both scales.

| Model and 1× preview | Verify diagnostics | Strict lint diagnostics | Layout warnings | 1× / 2× |
|---|---:|---:|---:|---|
| [Self](../../plugins/triadic_phantasm/ui/previews/triadic_self.png) · triadic.models.json | 0 | 0 | 0 | 960×600 / 1920×1200 |
| [Ghost](../../plugins/triadic_phantasm/ui/previews/triadic_sidechain.png) · triadic_sidechain.models.json | 0 | 0 | 0 | 960×600 / 1920×1200 |

Self shows 1/2/3 and 75% lock. Ghost shows 1/1.618/2.618 and 23% lock. Temporary renders also covered Signal details and a simulated Imprint fallback with numeric bypass and both preferences enabled. Only the two 1× previews are retained.

## Integration follow-up

The editor publishes telemetry at 60 Hz. The YUI preferences simplify drawing. The design system’s 10/30 Hz plot scheduling and OS motion preference require editor integration outside this task. Host gestures, automation, sidechain routing, mixed-DPI behavior and GPU timing remain unverified. No plugin build or pluginval run in T-014.
