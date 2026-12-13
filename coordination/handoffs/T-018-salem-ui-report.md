# T-018 | 06 SALEM FRACTALIZER UI

Branch `gui-win/T-018-salem-ui` · Windows · 960 × 600

[Editor](../../plugins/salem_fractalizer/ui/salem.yui) binds all 11 parameters and the fixture telemetry. Beta shows the knob target. The ruler shows the effective value after capture and glide. Gold roots indicate an integral reciprocal quartic at residual below 10⁻⁶. The independent ruler glow follows landmark proximity and is stronger for classes 0–2.

Spectrum overlays the choir on the measured wet bands. Detail shows engine values and wet history. Reduced motion hides both history traces. Reduced GPU removes glows and the ruler trail. Bypass dims the plots and retains live stereo metering.

## Headless validation

YUP YUI Tool 2.0.1 on D3D, NVIDIA GeForce RTX 3080. Counts below are diagnostics for verify and strict lint, then layout warnings for inspect at 960 × 600.

| Fixture and committed preview | Verify | Strict lint | Inspect | 1× and 2× |
|---|---:|---:|---:|---|
| [Salem I](../../plugins/salem_fractalizer/ui/previews/salem_detent.png) | 0 | 0 | 0 | Pass |
| [Dust](../../plugins/salem_fractalizer/ui/previews/salem_dust.png) | 0 | 0 | 0 | Pass |
| [Golden](../../plugins/salem_fractalizer/ui/previews/salem_lock.png) | 0 | 0 | 0 | Pass |

Checked PNG dimensions at 960 × 600 and 1920 × 1200 and reviewed both scales. Temporary variants also exercised Salem II, Detail, bypass with both display preferences, and absent telemetry. Golden triggers OUT OVR from the supplied peak.

## Integration

Reconfigure to pick up the new entry. Host input, automation, plugin builds, pluginval and GPU timing remain untested. The existing C++ editor timer stays at 60 Hz. Display preferences reduce visual work only. The design system’s 10/30 Hz limits require editor integration outside T-018.
