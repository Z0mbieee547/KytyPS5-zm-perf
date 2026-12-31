# Workflow 03: User-Driven Manual A/B Testing (Live On-Screen HUD) & Fix-Specific Gate

Before keeping any optimization on an experimental branch or merging into `main`:

## 1. Manual Playtesting First (No Automated Boot/Gamepad Replay)
- **The user drives the game manually** (boot, click Continue, position Atsu, and perform camera pans / traversal). Do NOT rely on automated boot/Continue or scripted spin loops to judge real-world feel.
- **Mandatory Pre-Test Brief:** Before starting every test, tell the user in 2–3 lines:
  1. **What fix / switch** is being tested.
  2. **What movement to perform** during each A/B window (e.g., hands-off heavy standing view, rapid left/right camera pan across the bridge, or sprint/D-pad traversal).
  3. **Which primary metric** decides pass/fail (from the Fix-Specific Matrix below).

## 2. 2-Boot Live-Sweep Workflow with On-Screen A/B HUD (`scripts/live_ab_hud.py`)
1. **Profile `main` first** (`presentmon_capture` + `tracy_capture_summary` + `vtune.exe`) and only write code for a proven `>= 2–3 ms` hotspot.
2. **Expose toggles & thresholds as `Common::LiveSwitch` ints** so tuning (`0, 8, 16, 24`) happens live in 1 boot without recompiling.
3. **Boot 1 — Single-Boot Live A/B with On-Screen HUD:**
   - Launch cleanly via `scripts/launch_bench.ps1` (**zero** `KYTY_TRACE_*` flags).
   - Once the user is in-game and ready, start the click-through, always-on-top HUD overlay in the background:
     `python scripts/live_ab_hud.py --switch <name> --rounds 3 --seconds 10 --settle 3 --prompt "Pan camera fast left/right across bridge"`
     *(Add `--blind` for unbiased feel testing, or `--sweep 0,8,16,24` to sweep thresholds in 1 boot.)*
   - The HUD displays color-coded phases (**Yellow `SETTLE`** to reset position -> **Blue `A: BASELINE (0)`** -> **Green `B: CANDIDATE (1)`**) with a live countdown and optional beep while `live.txt`, `nvidia-smi`, and `presentmon-cli.exe` collect metrics in the background.
   - Run `tracy_capture_summary` and `bench_ab.py --shader-bench` in the same boot if deeper CPU/GPU breakdown is needed.
   - If the live run fails or feels worse during manual camera panning, stop immediately—zero extra boots needed.
4. **Boot 2 — Final Promotion Gate (Direct vs Clean `main`):**
   - Run clean `main` vs candidate manually in the same area with `presentmon_capture`, then compare CSVs:
     `python scripts/presentmon_report.py --baseline _Build/presentmon/main.csv --candidate _Build/presentmon/exp.csv --split-cold-sec 10`

## 3. Global Guardrails (Required for Every Fix)
- **User Feel Gate:** If manual camera panning feels laggy, hitchy, or visually off, it fails regardless of average FPS.
- **Cold Pass vs. Warm Pass Split:** Report **Pass 1 (first pan after load)** separately from **Passes 2–3 (warmed)**; never average them together.
- **Tail & Stutter Metrics (via `presentmon_report.py`):** Check `1% Low`, `0.1% Low`, `p95`/`p99`/`p99.9`, **Hitch Count (`> 2x` median and `> 50 ms`)**, **Worst Hitch (ms)**, **% Stutter Time**, **Frame-to-Frame Jitter (`p95 |dFT|`)**, and **Display Latency (`msUntilDisplayed`)** (catches extra swapchain queuing/input lag).
- **Clock & Noise Guard:** Flag any run where GPU clock drifts `> 75 MHz` or background CPU spikes.
- **Minimum Effect-Size Floor:** Require `>= 3%` (or `>= 1.0 ms`) gain on the fix's primary metric, OR `>= 25%` fewer hitches / lower worst hitch, with **zero `p99` regression** and **zero visual/stability regressions** (`0` `ErrorDeviceLost`/`FATAL_FRAMES`/`FAULT_PAGE`, VRAM `< 10.0 GiB`, RAM `< 26 GB`).
- **PresentMon Caveat:** Use PresentMon `GPU Busy` (ms/frame) for GPU bottlenecking, but use Kyty `render_cpu` (`ExecCPU`) + Tracy/VTune for true CPU cost (PresentMon `CPUBusy` is mostly `FrameTime - PresentWait`).

## 4. Fix-Specific Primary Proof Matrix
Every fix must prove a real win on its matching primary metric—never judge every change by average FPS alone:

| Fix Category | Primary Proof Metric (Must Improve) | Tool / Command |
| :--- | :--- | :--- |
| **CPU Execution / Bindings / SRT / Parallel Recording** | `render_cpu` (`ExecCPU` ms/f), per-shader `cpu_only`/`prep`/`rebind` us, Tracy CPU zone self-time, VTune hotspot % | `live_ab_hud.py`, `bench_ab.py --shader-bench`, `tracy_capture_summary (cpu)`, `vtune.exe` |
| **Shader / PSO Cache / Compile Stutter** | Cold-cache `0.1% Low`, Hitch Count (`> 2x` median / `> 50 ms`), Worst Hitch (ms), % Stutter Time during first-pan traversal | `presentmon_capture` + `presentmon_report.py` on isolated cache |
| **Memory / `VirtualProtect` / Page Faults / VMA** | `protect_us` & `sync_buf_us`, ETW kernel TLB shootdown / IPI & page-fault time, camera-pan `p99`/`p99.9`, peak VRAM | `bench_ab.py --shader-bench`, `wpr.exe` + `wpaexporter.exe`, `presentmon_report.py` |
| **GPU / SPIR-V / Barriers / Render Passes** | PresentMon `GPU Busy` (ms/frame), Tracy GPU zone time, RenderDoc top slow GPU events, Nsight GPU bubble time | `presentmon_report.py`, `tracy_capture_summary (gpu)`, `renderdoc_inspect (convert)`, `nsys.exe` |
| **Streaming / PlayGo / Camera-Pan Stutter** | Camera-pan & traversal Hitches/min (`> 2x` median), Worst Hitch (ms), `1%`/`0.1%` Low, worker lock-wait time | `live_ab_hud.py`, `presentmon_report.py`, `tracy_capture_summary`, `nsys.exe` |
| **Visual / Correctness / Crash / Hang** | Visual check (`zoom`/`screenshot`), RenderDoc pass state, `gpu_pipeline_tests.exe`, soak stability (`0` crashes/hangs), `<= 2%` perf delta | `zoom`/`screenshot`, `renderdoc_inspect`, `procdump_capture` + `cdb_analyze` |

## 5. Mandatory Logging
Record every experiment (both passed and failed/reverted) in `Tried_Tested.md` with commit hash, touched functions/references, Cold vs Warm metrics + PresentMon stutter/GPU-Busy delta, manual feel verdict, root cause, and retry condition.
