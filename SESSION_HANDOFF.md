# Development Status & Handoff - KytyPS5-zm-perf

> Last updated: 2026-12-02 (branch main).
> Clean-room engineering notes only: no game files, firmware, keys, shader dumps, or game executable addresses are stored in this repository.

## 1. Current Baseline & Build Workflow

- **Repository**: https://github.com/akshay-kamloo/KytyPS5-zm-perf (branch main)
- **Verified Stable Gameplay Tag**: stable-2026-12-02-v2 (8e13493f), followed by the zm-perf branding and launcher version cleanup (44e219b9).
- **Reference Test Hardware**: NVIDIA GeForce RTX 5070 (12 GB) + Intel Core Ultra 7 270K Plus on Windows 11, Vulkan 1.3.
- **Build Toolchain**: Ninja + clang-cl + lld-link + sccache + ThinLTO (KYTY_ENABLE_THINLTO=ON) + optional LLVM IR PGO (KYTY_PGO_MODE=USE).
- **Build Hygiene**:
  - Always git commit before building release/benchmark binaries so kytyGitVersion.h is not -dirty (dirty builds disable _PipelineCache).
  - Keep _Build/windows/kyty_emulator.exe and _Build/windows/install/kyty_emulator.exe (and launcher.exe) synced after builds.
  - When modifying struct-layout headers (hardwareContext.h, pm4.h, bindlessTable.h, pipelineCache.h), clean affected graphics .obj files before rebuilding.

## 2. Implemented Optimizations & Features (Through 2026-12-02)

- **NVIDIA Fast-First Compute Pipeline Compilation** (a700b273, 922cc5dd, 8e13493f): pipelineFastFirst.h (KYTY_PIPELINE_FAST_FIRST_COMPUTE=1, Launcher Graphics toggle, default ON) with full driver_cache persistence for all background-compiled compute pipelines (slow compute compiles reduced from 127 to 4 in 5-minute runs).
- **Narrowed & Coalesced Vulkan Pipeline Barriers** (22280b44): KYTY_PERF_NARROW_BARRIERS=1 (default ON) in bufferCache.cpp and textureCache.cpp, replacing broad eAllCommands stalls with targeted producer/consumer stages and coalesced CommitUploadBatch barriers.
- **Opt-In IR Dominated Read-Only Buffer Load Reuse** (d4405b3d, 646606f1): DominatedLoadReuse.h/.cpp (KYTY_PERF_IR_DOM_LOADS=1, default OFF, Launcher Graphics toggle) + dominated_load_reuse_tests.
- **Static Sampler Descriptor Caching** (f5bad747): caches static sampler descriptors once in the SPIR-V shader entry block.
- **Opt-In 4-Part VK_EXT_graphics_pipeline_library (GPL)** (8c5c35dd..7204b919): KYTY_GPL=1 (default OFF, Launcher Graphics toggle) with persistent layouts owned inside GplCache.
- **Wave32 Compute & Resource Materialization** (d0ddea90, 731e230f, 01902cf7): opt-in KYTY_WAVE32_COMPUTE=1 (Launcher Graphics toggle) and PGO-safe leaf lock-skip in ApplyNullFormattedShare.
- **Bindless & GC Pacing** (b46068e4, b5af42d0, d2f08455): O(1) BindlessTable reverse index, 2 Mi heap region limit, and paced TextureCache garbage collection.
- **Async Pipeline Binary Cache Writes** (0ab35025): writes .vkbin files asynchronously with atomic rename.
- **Launcher Memory & Frame-Gen Controls** (eae8798f, b44c12af..bc8e6bc9): VRAM Threshold Limit (KYTY_VRAM_BUDGET_MB), VRAM Headroom (KYTY_VRAM_HEADROOM_PCT), RAM Shader Cache Limit (KYTY_PERF_SHADER_REUSE_MB), and optional runtime-loaded NVIDIA Streamline DLSS FG (user-downloaded via Get-NVIDIA-DLSS.cmd; never bundled).
- **Stability Fixes**: host-space unresolved import thunks outside guest memory (731d4a70, 8aea819e), clean process exit (f985aa63), async host copy default OFF (6630d5b3), early compute compile default OFF (0afa507a, ab9302eb).

## 3. Known Regressions / Do Not Re-Try

1. Forced EarlyFragmentTests on DEPTH_BEFORE_SHADER (reverted): invalidated warm pixel shaders and caused interior occlusion regressions.
2. Removing LOGF in KernelWaitEqueue (reverted): caused reproducible boot hangs.
3. Global ReBAR / BAR1 CPU reads (reverted): regressed CPU read latency.
4. Hybrid P-core/E-core re-pinning of resolve helpers (reverted): regressed 1% lows.
5. Skipping hot-page VirtualProtect (reverted): regressed FPS on top of existing UploadBatchScope batching.
6. Windowed PresentMon benchmarking with DLSS FG: DWM composition inflates MsBetweenPresents; always benchmark in fullscreen.
7. PGO CFG-hash mismatches: refresh .profdata on a representative gameplay run after modifying hot-path control flow.