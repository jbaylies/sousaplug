# Build Matrix

| Target | Host / Env | Preset | Formats | Status |
|---|---|---|---|---|
| **macOS arm64** | M4 Mac Mini (Xcode 26.2, Ninja) | `mac-arm64` | VST3, AUv2 | Deferred heavy builds until 1 TB NVMe |
| **Windows x64** | `Sousastep-Windows.local` (`sousa-env.cmd`, MSVC 14.52, Ninja) | `win-x64` | VST3 | Active primary build host (116 GB free) |
| **Linux x64** | OrbStack `yup-plugins-linux:amd64` (Clang 15, Ninja) | `linux-x64` | VST3 | Compile + ABI validation target |
