# Workflow 03: Automated Route Benchmarking, 2-Boot Live Sweep & Fix-Specific Gate

Before keeping any optimization on an experimental branch or merging into `main`:

## 1. Standard Recorded Routes (One-Time Setup)
Record real gameplay inputs (D-pad, walking/sprinting, rapid camera pans) once so every future run replays identical inputs from the exact same restored save slot:

- Back up the starting save: `python scripts/bench_ab.py --save-backup <name>_save`
- Record 15–30s of live controller input: `python scripts/auto_bench.py --skip-boot --record-route <name> --seconds 20` (writes `_Build/routes/<name>.pad`)
- Maintain three standard routes:
  1. `standing_heavy.pad` — fixed heavy-draw view (village/inn) for steady-state baseline.
  2. `camera_pan_stress.pad` — rapid left/right/up/down camera sweeps (exposes streaming, TLB, and abort hitches).
  3. `traversal_dpad.pad` — sprint/walk + D-pad/menu actions across an area boundary (exposes PlayGo streaming and PSO hitches).

## 2. 2-Boot Live-Sweep Workflow (Minimize Game Restarts)
1. **Profile `main` first** (`presentmon_capture` + `tracy_capture_summary` + `vtune.exe`) and only write code for a proven `>= 2–3 ms` hotspot.
2. **Expose toggles & thresholds as `Common::LiveSwitch` ints** so tuning (`0, 8, 16, 24`) happens live in 1 boot without recompiling.
3. **Boot 1 — Single-Boot Live Sweep:**
   - Auto-restore save -> launch clean (`scripts/launch_bench.ps1`, **zero** `KYTY_TRACE_*` flags) -> auto-press DS4 Cross on **Continue** -> verify in-game VRAM + visual `screenshot` (never benchmark on the title screen):
     `python scripts/auto_bench.py --save-restore <name>_save --run-route camera_pan_stress --switch <name> --sweep 0,1 --rounds 3 --tag exp`
   - Run `presentmon_capture`, `tracy_capture_summary`, `bench_ab.py --shader-bench`, and `bench_ab.py --profile-breakdown` inside this same boot. `--profile-breakdown` runs `profile_measure <seconds> [label]` in `KYTY_LIVE_FILE` and prints per-bucket `LIVE_PROFILE` / `LIVE_PROFILE_PART` / `LIVE_PROFILE_SUB` A/B deltas alongside `LIVE_MEASURE` FPS and `p50`/`p95`/`p99` (~0.78 ms/frame RDTSC overhead, no ImGui panel cost).
   - If the live sweep fails or regresses camera-pan hitches, stop immediately—zero extra boots needed.
4. **Boot 2 — Final Promotion Gate (Direct vs Clean `main`):**
   - Run clean `main` vs candidate on the exact same restored save and `.pad` routes, then compare PresentMon CSVs:
     `python scripts/presentmon_report.py --baseline _Build/presentmon/main_camera_pan_stress.csv --candidate _Build/presentmon/exp_camera_pan_stress.csv --split-cold-sec 20`

## 3. Global Guardrails (Required for Every Fix)
- **Cold Pass vs. Warm Pass Split:** Report **Pass 1 (first pan after load)** separately from **Passes 2–3 (warmed)**; never average them together.
- **Tail & Stutter Metrics (via `presentmon_report.py`):** Check `1% Low`, `0.1% Low`, `p95`/`p99`/`p99.9`, **Hitch Count (`> 2x` median and `> 50 ms`)**, **Worst Hitch (ms)**, **% Stutter Time**, **Frame-to-Frame Jitter (`p95 |dFT|`)**, and **Display Latency (`msUntilDisplayed`)** (catches extra swapchain queuing/input lag).
- **Clock & Noise Guard:** Flag any run where GPU clock drifts `> 75 MHz` or background CPU spikes.
- **Minimum Effect-Size Floor:** Require `>= 3%` (or `>= 1.0 ms`) gain on the fix's primary metric, OR `>= 25%` fewer hitches / lower worst hitch, with **zero `p99` regression** and **zero visual/stability regressions** (`screenshot` clean, `0` `ErrorDeviceLost`/`FATAL_FRAMES`/`FAULT_PAGE`, VRAM `< 10.0 GiB`, RAM `< 26 GB`).
- **PresentMon Caveat:** Use PresentMon `GPU Busy` (ms/frame) for GPU bottlenecking, but use Kyty `render_cpu` (`ExecCPU`) + Tracy/VTune for true CPU cost (PresentMon `CPUBusy` is mostly `FrameTime - PresentWait`).

## 4. Fix-Specific Primary Proof Matrix
Every fix must prove a real win on its matching primary metric—never judge every change by average FPS alone:

| Fix Category | Primary Proof Metric (Must Improve) | Tool / Command |
| :--- | :--- | :--- |
| **CPU Execution / Bindings / SRT / Parallel Recording** | `render_cpu` (`ExecCPU` ms/f), per-shader `cpu_only`/`prep`/`rebind` us, Tracy CPU zone self-time, VTune hotspot % | `bench_ab.py --shader-bench`, `tracy_capture_summary (cpu)`, `vtune.exe` |
| **Shader / PSO Cache / Compile Stutter** | Cold-cache `0.1% Low`, Hitch Count (`> 2x` median / `> 50 ms`), Worst Hitch (ms), % Stutter Time on `traversal_dpad.pad` | `presentmon_capture` + `presentmon_report.py` on isolated cache |
| **Memory / `VirtualProtect` / Page Faults / VMA** | `protect_us` & `sync_buf_us`, ETW kernel TLB shootdown / IPI & page-fault time, camera-pan `p99`/`p99.9`, peak VRAM | `bench_ab.py --shader-bench`, `wpr.exe` + `wpaexporter.exe`, `presentmon_report.py` |
| **GPU / SPIR-V / Barriers / Render Passes** | PresentMon `GPU Busy` (ms/frame), Tracy GPU zone time, RenderDoc top slow GPU events, Nsight GPU bubble time | `presentmon_report.py`, `tracy_capture_summary (gpu)`, `renderdoc_inspect (convert)`, `nsys.exe` |
| **Streaming / PlayGo / Camera-Pan Stutter** | Camera-pan & traversal Hitches/min (`> 2x` median), Worst Hitch (ms), `1%`/`0.1%` Low, worker lock-wait time | `presentmon_report.py` on `camera_pan_stress.pad`, `tracy_capture_summary`, `nsys.exe` |
| **Visual / Correctness / Crash / Hang** | Lossless `zoom`/`screenshot` diff, RenderDoc pass state, `gpu_pipeline_tests.exe`, soak stability (`0` crashes/hangs), `<= 2%` perf delta | `zoom`/`screenshot`, `renderdoc_inspect`, `procdump_capture` + `cdb_analyze` |

## 5. Mandatory Logging
Record every experiment (both passed and failed/reverted) in `Tried_Tested.md` with commit hash, touched functions/references, Cold vs Warm route metrics + PresentMon stutter/GPU-Busy delta, root cause, and retry condition.
