# Sousaplug — Project Overview

## Mission
Build nine original, professional-quality, GPLv3-licensed real-time audio effects plugins based on modern mathematical research (`REALTIME_DSP_FINDINGS.md`) and implemented in C++20 on the YUP framework.

## Target Platforms & Formats
- **macOS (Apple Silicon arm64):** VST3, AUv2
- **Windows (x86_64):** VST3
- **Linux (x86_64):** VST3 (compile + ABI validation target)
- **Excluded:** CLAP, LV2, AUv3, AAX, VST2.

## Quality Bar
- Real-time safe (`48–96 kHz`, `64–256` sample buffers, `< 5 ms` latency where specified, zero audio-thread allocations/locks).
- Coherent scientific-instrument visual identity rendered via YUP GPU/YUI, targeting ordinary customer GPUs (integrated GPUs and base Apple Silicon) as well as HiDPI displays.
- Every mathematical and performance claim independently validated by unit tests and benchmarks before shipping.
