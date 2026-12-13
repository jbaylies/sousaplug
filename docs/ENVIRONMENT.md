# Development Environment Reference

## Primary Orchestration Machine — macOS (Apple M4 Mac Mini)
- **OS / CPU / RAM:** macOS 15.8.3 (arm64), Apple M4 (10-core), 16 GB RAM
- **Toolchain:** Xcode 26.2, Apple Clang 17.0.0, CMake 4.4.4, Ninja 1.13.2, Just 1.59.0, Git 2.56.0, `gh` (`jbaylies`), Python 3.15.3, `uv` 0.13.1, Node v26.12.0
- **Audio Validation & DAWs:** `auval`, `pluginval` 1.0.4 (symlinked at `/opt/homebrew/bin/pluginval`), Ableton Live 12 Suite, REAPER
- **Agents:** `claude 2.1.332` (Max 5x), `codex-cli 0.177.3` (ChatGPT Plus)
- **Storage Note:** Internal SSD has ~26 GiB free. Defer heavy macOS Debug/Universal builds until the 1 TB external NVMe arrives.

## Secondary Workstation — Windows 11 Pro (`Sousastep-Windows.local`)
- **Hardware:** Intel Core i7-9700K, 32 GB RAM, NVIDIA GeForce RTX 3080 12 GB (driver 621.47), ~116 GB free
- **Access:** Passwordless SSH (`jbayl@Sousastep-Windows.local`) + SMB mount (`/Volumes/Users/jbayl/Music/sousaplug` ↔ `C:\Users\jbayl\Music\sousaplug`)
- **Toolchain:** VS 2026 Community & Build Tools (MSVC 14.52), Windows SDK `10.0.26100.0`, CMake 4.4.4, Ninja 1.13.2, Just 1.59.0, Python 3.13.18, `uv` 0.13.15, Node v26.15.0, `pluginval`, RenderDoc, Blender, Inkscape, Krita, ImageMagick 7.1.2, FFmpeg
- **SSH Wrapper:** Always invoke build/test/Python/Just commands over SSH via `sousa-env.cmd` (`C:\Users\jbayl\AppData\Local\Programs\CreativeTools\bin\sousa-env.cmd`), which loads `yup-dev.cmd` and bypasses Windows OpenSSH WinGet/uv symlink reparse-point errors.
- **Agents:** `codex-cli 0.177.4` (ChatGPT Plus, verified over SSH)

## Linux x86_64 Build Environment — OrbStack 2.2.5
- **Container Image:** `yup-plugins-linux:amd64` (Ubuntu 22.04.5 LTS, x86_64 via Rosetta emulation)
- **Toolchain:** Ubuntu Clang 15.0.7, CMake 3.31.6, Ninja 1.10.1, Git 2.34.1, pkg-config, and all 18 core YUP X11/OpenGL/ALSA/JACK/FreeType/cURL dev packages.
- **Scope:** Compile + ABI validation target; YUP marks Linux VST3 as `:construction:`.

## Network Storage
- `/Volumes/DESKTOP-JJ2LUGF/Users/jbayl/Documents` (~832 GiB free) — backups, release archives, and offline research/asset archives only (never active builds).
