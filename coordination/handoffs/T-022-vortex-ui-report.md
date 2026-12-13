# T-022 — 08 VORTEX SHEET UI

Branch `gui-win/T-022-vortex-ui` · Windows D3D11 · 960 × 600

`plugins/vortex_sheet/ui/vortex.yui` imports the shared controls and binds all 11 parameters. Heat edits percent travel with the BKT tick at 50% and measured temperature alongside. The vector sheet uses 29 pixels per lattice unit. Solid rings show live horizons, dashed amber rings show clamped maxima, and the white halo identifies free winding. Larger horizons clip at the plot boundary to preserve scale.

## Headless results

The requested Windows `yup_yui_tool.exe` passed verify, strict lint and inspect at 960 × 600 for both fixtures with zero errors, warnings or layout warnings. Rendered both at 1× and 2× (1920 × 1200). Only the 1× previews are committed.

| Preview | Tc multiple | Vortices / anti / free | Clamped | Rips/s |
| --- | --- | --- | --- | --- |
| [Hot](../../plugins/vortex_sheet/ui/previews/vortex_hot.png) | 1.42 | 2 / 2 / 1 | 6/6 | 3.9 |
| [Cold](../../plugins/vortex_sheet/ui/previews/vortex_cold.png) | 0.51 | 0 / 0 / 0 | 0/6 | 0.0 |

Temporary renders also checked numeric bypass, rip flash, combined reductions and Display → Signal details (pickup measurements, wet history and signal levels). Original fixtures unchanged.

Reduced motion suppresses jitter, flashes and wet history. Reduced GPU removes glows and jitter. These are independent editor-local switches. Refresh throttling and OS preference handling remain editor integration work. Host interaction, automation, mixed-DPI moves, GPU profiling, plugin build and pluginval were outside this headless pass.
