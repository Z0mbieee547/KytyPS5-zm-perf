# Subsystem Context: Common Live Control, Diagnostics & Harness

> Check root `Tried_Tested.md` and `docs/workflows/03_ab_test_and_log_check.md` before adding live switches or benchmark hooks.

## Key Files
- `liveControl.h` / `liveControl.cpp` (`d88651ce`, `2f381e91`) — Runtime command-file polling (`KYTY_LIVE_FILE`) and lock-free `Common::LiveSwitch` registry for zero-restart A/B testing inside a single live game process.
- `src/libs/controller.cpp` (`ApplyLivePadOverride`) — Consumes active `pad` overrides from `liveControl` in `ReadState` / `ReadStates` (cost when inactive: 1 relaxed atomic load).
- `scripts/bench_ab.py` — Same-process alternating `A -> B -> A -> B` benchmark runner with `LIVE_SET ok=1` verification, strict `every B > every A` gate, deterministic camera-spin (`--spin`), save SHA-256 backup/restore, and continuous 2 Hz `nvidia-smi` GPU telemetry.
- `scripts/launch_bench.ps1` — Clean benchmark launcher (`--vblank-frequency 120`, `--no-splash`, `--skip-notice-screen`, `KYTY_DLSS_FG=0`, `KYTY_LIVE_FILE` active, zero trace flags unless `-Trace` is passed).

## Supported `KYTY_LIVE_FILE` Commands
- `set <name> <value>` — Flip a registered `Common::LiveSwitch` at runtime; logs `LIVE_SET <name>=<value> ok=1`.
- `reset` / `status` — Restore all live switches to defaults or dump current values.
- `measure <label> <seconds>` — Measure clean frame times and CPU exec time over `<seconds>` and emit a `LIVE_MEASURE` summary line.
- `profile_measure <seconds> [label]` — Same as `measure`, plus headless `Common::FrameProfile` per-stage breakdown (`LIVE_PROFILE` / `LIVE_PROFILE_PART` / `LIVE_PROFILE_SUB`) for Workflow 03 Boot-1 soft A/B testing (zero ImGui panel overhead).
- `pad <lx> <ly> <rx> <ry> <buttons_hex> <seconds>` / `pad clear` — Inject or release deterministic virtual controller input.
- `pad_record_start <path>` / `pad_record_stop` — Record real-time live controller state transitions (`ms buttons_hex lx ly rx ry l2 r2`) to `<path>` for deterministic replay.
- `pad_replay <path>` / `pad_replay_stop` — Replay a recorded controller route in real time (zero hot-path overhead when inactive).

## Hard Invariants
1. **Zero hot-path overhead when inactive:** Every `LiveSwitch::Get()` and `pad` check must be a single relaxed atomic load — never take a mutex or read files on the draw/dispatch hot path.
2. **Always-on GPU fault diagnostics (`d88651ce`):** `VK_EXT_device_fault` BDA address tracking stays enabled automatically on supported drivers so any `VK_ERROR_DEVICE_LOST` dumps faulting virtual addresses without extra flags.
