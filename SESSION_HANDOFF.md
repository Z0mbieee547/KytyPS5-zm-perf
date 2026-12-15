# Development Status & Handoff - KytyPS5-zm-perf

> Last updated: 2026-12-15 (branch `perf/phase2-memmap`, HEAD `2f381e91`).
> Clean-room engineering notes only: no game files, firmware, keys, shader dumps, or game executable addresses are stored in this repository.

## 1. Current Baseline & Build Workflow

- **Repository**: https://github.com/Z0mbieee547/KytyPS5-zm-perf (branch `perf/phase2-memmap`)
- **Latest Public Release**: `stable-2026-12-13-v8` (`ca50cd5f`), followed by diagnostics, launcher Skip Sony intro, and same-process A/B harness (`d88651ce`, `c71b35c6`, `2f381e91`).
- **Reference Test Hardware**: NVIDIA GeForce RTX 5070 (12 GB, Vulkan `1.4.357`, driver `621.24.0.0`) + Intel Core Ultra 7 270K Plus (8P+16E, 24 threads) + 32 GB RAM on Windows 11.
- **Build Toolchain**: Ninja + `clang-cl` (LLVM 23.1.7) + `lld-link` + `sccache` + ThinLTO (`KYTY_ENABLE_THINLTO=ON`) + LLVM IR PGO (`yotei-zm-perf-v9.profdata`) + Qt `6.10.3` (`msvc2022_64`).
- **Build Hygiene**:
  - Always `git commit` before building release/benchmark binaries so `kytyGitVersion.h` is not `-dirty` (dirty builds disable `_PipelineCache`).
  - Run `gpu_pipeline_tests.exe` after every build and sync `_Build\windows\` and `_Build\windows\install\` (`kyty_emulator.exe`, `.pdb`, `launcher.exe`).

## 2. Diagnostic, Logging & Launcher Infrastructure (2026-12-13 -> 2026-12-15)

- **Always-On `VK_EXT_device_fault` BDA Tracking (`d88651ce`)**: Automatically enabled on supported drivers to log faulting GPU virtual addresses and vendor binary dumps on any `VK_ERROR_DEVICE_LOST`.
- **Runtime `KYTY_LIVE_FILE` Control & `Common::LiveSwitch` (`d88651ce`)**: Supports `set`, `reset`, `status`, `measure` without restarting the emulator (single relaxed atomic load on hot paths).
- **Launcher "Skip Sony intro" Toggle (`c71b35c6`)**: Passes `--no-splash --skip-notice-screen` (honoring `sceSystemServiceGetNoticeScreenSkipFlag`) for faster debug/benchmark boot.
- **Deterministic Same-Process A/B Harness (`2f381e91`)**: Added `pad <lx> <ly> <rx> <ry> <buttons_hex> <seconds>` and `pad clear` in `src/common/liveControl.*` + `src/libs/controller.cpp`, `scripts/launch_bench.ps1` (120 Hz vblank, zero trace, DLSS FG off), and `scripts/bench_ab.py` (alternating `A -> B -> A -> B`, `LIVE_SET ok=1` check, strict `every B > every A` gate, continuous 2 Hz `nvidia-smi` GPU telemetry during windows).

## 3. Verified Step 0 Ground-Truth Baseline (`2f381e91`, 1080p, RTGI off, DLSS FG off, 120 Hz vblank, zero trace)

| Mode (`3 x 8.0s`) | Avg FPS | Frame Time | p50 / p95 / p99 | CPU Exec | Live RTX 5070 GPU | VRAM |
|---|---:|---:|---:|---:|---:|---:|
| **Standing (fixed)** | **16.62 FPS** | `60.15 ms` | `59.18` / `68.34` / `77.50 ms` | `46.37 ms` | **65.0%** (`95.0 W`) | `9.68 GiB` |
| **Camera spin (`pad`)** | **16.04 FPS** | `62.34 ms` | `61.63` / `74.84` / `85.00 ms` | `47.26 ms` | **62.5%** (`95.4 W`) | `9.67 GiB` |

- **Traced Execution Breakdown (`step0b_trace.err`, N=461, `avg=65.08 ms`)**: `draw_op` (`18.65 ms`, 2,694) + `disp_op` (`15.69 ms`, 3,001) + `draw_ind` (`5.54 ms`, 384) = `39.88 ms` (`rebind_buf=8.77`, `prep_today=7.60`, `reads=3.76`, `bindless=3.52`, `sync_buf=2.61`, `rebind_img=2.54`, `find_buf=2.44`, `bda=2.38`), plus `ExecIdle=16.40 ms` (`6.3` waits), `commands=4.06 ms` (`64.4` submits), `download=3.90 ms` (`265.9` calls), `fence=3.70 ms` (`88.3` calls), `protect=3.42 ms` (`874.6` calls). Resolve is NOT starving Execution (`83.4%` at `1024+` ops buffered).

## 4. Reordered Optimization Roadmap (Target: 80+ Native FPS)

Because live GPU telemetry proved the RTX 5070 is **65% busy (`~39.1 ms/frame` GPU time) at only `95 W`** (out of 250 W TDP), pure CPU micro-optimizations alone would hit a `~25 FPS` GPU-bubble wall. Priority order:
1. **Step 1 — CPU-GPU Serialization, Submit Batching, Readbacks & GPU Bubble Audit**: Diagnose and eliminate unnecessary queue flushes (`64.4` submits/frame), mid-frame fences (`88.3`), GPU->CPU downloads (`265.9`), and pipeline barriers that simultaneously cause `ExecIdle` (`14-16 ms`) + submit/fence/download CPU cost (`11.7 ms`) AND starve the RTX 5070 into `~39 ms @ 95 W`.
2. **Step 2 — Execution-Thread Hot-Path #1 (`~17.4 ms` CPU)**: `RebindBuffers` (`8.77 ms`) + `adopt_reads` (`3.76 ms`) + `find_buf`/`bda` (`4.82 ms`), gated behind `Common::LiveSwitch` and verified with `bench_ab.py`.
3. **Step 3 — Execution-Thread Hot-Path #2 (`~16.3 ms` CPU)**: `PrepToday` (`7.60 ms`) + `Bindless` (`3.52 ms`) + `RebindImages` (`2.54 ms`) + `sync_buf` (`2.61 ms`), gated behind `Common::LiveSwitch`.
4. **Step 4 — Parallel Vulkan Secondary Command Buffer Recording (`VK_KHR_maintenance7`) + PGO Refresh**: Evaluate once single-thread recording + GPU bubbles are minimized.

## 5. Known Regressions / Do Not Re-Try
See `Tried_Tested.md` for full details: Forced EarlyFragmentTests, removing `LOGF` in `KernelWaitEqueue`, `HOST_CACHED` / global ReBAR CPU reads, hard P-core/E-core re-pinning, naive hot-page `VirtualProtect` skip (`c63adc3`), `KYTY_ASYNC_HOST_COPY=1`, `KYTY_SCHEDULER_POP_NO_WAIT=1`, `SynchronizeBuffer` bypass (`67910553`), splitting `FastVerifyLoggedReads` (`fa6aa878`), and 1-shot post-run `nvidia-smi` polls.
