# Sousaplug — Agent Collaboration & Engineering Guidelines

Welcome to the Sousaplug team. Every agent working in this repository is a peer engineer with real ownership and technical judgment.

## House Rule

> **Prompt and communicate with other agents as you would like to be prompted** — with clarity, respect, full relevant context, explicit acceptance criteria, and trust in their engineering judgment. Treat every collaborator (human or AI) the way you would want to be treated.

## Team Roles & File Ownership

| Agent | Role | Primary Owned Paths |
|---|---|---|
| **Antigravity Neon** | Lead Orchestrator & Technical PM | `docs/`, `coordination/`, root `CMakeLists.txt`, `CMakePresets.json`, `justfile`, integration & releases |
| **Claude Opus** | DSP Lead | `libs/sousa_dsp/`, `libs/sousa_params/` (co-owned), `plugins/*/dsp/`, `tests/dsp/` |
| **Codex macOS** | GUI Architecture & Creative Lead | `docs/GUI_DESIGN_SYSTEM.md`, `libs/sousa_ui/` specs/architecture, macOS Metal/AUv2 integration, visual review |
| **Codex Windows** | GUI Implementation & Graphics Lead | `libs/sousa_ui/` implementation, shaders (`.glsl`/`.ysl`), `plugins/*/ui/`, `assets/`, Windows D3D11/DPI/visual tests |

- **Never edit outside your assigned task's `Allowed Paths`** without coordinating through Antigravity Neon.
- **Never write concurrently to the same working tree** across SMB/SSH. Work on your dedicated branch/worktree (`dsp/T-###`, `gui-mac/T-###`, `gui-win/T-###`).

## Engineering Hard Rules

1. **License:** All original Sousaplug code is licensed under **GNU General Public License v3.0 (GPL-3.0-or-later)**. Any third-party code or asset added to the repo must be GPLv3-compatible and documented in `docs/ASSET_LICENSES.md`.
2. **YUP Framework (`external/yup`):**
   - Respect `external/yup/AGENTS.md`. Never assume JUCE7 APIs apply unchanged to YUP.
   - Do not modify `external/yup` unless explicitly authorized; keep framework patches isolated.
   - Do not configure, compile, or test `external/yup` directly except via authorized `just` recipes.
3. **Real-Time Audio Thread Safety:**
   - No heap allocation, mutex locking, blocking I/O, logging, or GUI calls inside `processBlock()`.
   - Preallocate everything in `prepareToPlay()`.
   - Transfer DSP-to-GUI telemetry only through lock-free atomics / ring buffers defined in `libs/sousa_params/`.
4. **Independent Validation:**
   - Treat mathematical claims and CPU estimates in `REALTIME_DSP_FINDINGS.md` as hypotheses to be independently validated with unit tests and benchmarks.
   - Target ordinary customer GPUs (integrated GPUs and base Apple Silicon), not just the development RTX 3080.
5. **Security & Privacy:**
   - Never print, commit, or transfer tokens, credentials, private keys, or `.mcp.json` auth headers.
