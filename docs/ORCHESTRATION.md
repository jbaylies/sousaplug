# Multi-Agent Orchestration Protocol

## Guiding Principle (House Rule)
Prompt every agent as you would like to be prompted: provide clear context, explain *why* a task matters, state exact acceptance criteria and boundaries, avoid micromanaging implementation details where the agent owns the domain, and invite independent technical pushback.

## Subscription & Quota-Aware Routing
- **Claude Max 5x (\$100/mo):** Highest compute headroom. Primary owner for math validation, DSP implementation, SIMD, DSP unit tests, and non-visual C++/CMake code reviews.
- **ChatGPT Plus (\$20/mo, shared across Codex macOS & Codex Windows):** Serialize heavy Codex tasks—do not run both Codex instances concurrently on large workloads. Use Codex macOS for concise design specs, YUI architecture, and Metal/AUv2 reviews; use Codex Windows for batched `.yui`/shader/asset implementation verified locally via `yup_yui_tool`.
- **Antigravity (\$20/mo):** Keep orchestration turns concise, delegate deep code/file work to CLI agents, and rely on structured handoff reports in `coordination/`.

## Supported CLI Invocation Patterns
- **Claude Opus (local Mac, `wt-dsp` worktree):**
  `claude -p --model opus --output-format json --add-dir <worktree> "<prompt>"`
  *(Resume with `claude --resume <session_id>`. Do not pass `--bare`, which disables Claude.ai OAuth.)*
- **Codex macOS (local Mac, `wt-gui-mac` worktree):**
  `codex exec -C <worktree> "<prompt>"` *(Resume with `codex exec resume`.)*
- **Codex Windows (remote over SSH, native Windows clone):**
  `ssh jbayl@Sousastep-Windows.local "cd /d C:\Users\jbayl\Music\sousaplug\repo && codex exec \"<prompt>\""`
  *(Wrap Windows build/test commands with `sousa-env.cmd`.)*

## Task Lifecycle
`BACKLOG` → `READY` → `ASSIGNED` → `IN_PROGRESS` → `REVIEW` → `VALIDATION` → `COMPLETE` (or `BLOCKED`).

Every task card in `coordination/tasks/T-###.md` records: Task ID, Owner, Allowed Paths, Dependencies, Acceptance Criteria, Deliverables, Required Validation, Git Branch/Worktree, Status, and Completion Report.
