# Development Status & Handoff - KytyPS5-zm-perf

> Last updated: 2026-12-19 (branch `perf/phase2-memmap`, code baseline `bbe8b8af`, latest pushed tag `stable-2026-12-19-v15` at `2119957a`).
> Clean-room engineering notes only: no game files, firmware, keys, shader dumps, or game executable addresses are stored in this repository.

## 1. Current Baseline & Build Workflow

- **Repository**: https://github.com/Z0mbieee547/KytyPS5-zm-perf (branch `perf/phase2-memmap`)
- **Latest Tagged Stable Build**: `stable-2026-12-19-v15` (`2119957a`), followed by `bbe8b8af` (3-tier GPL monolithic upgrade).
- **Reference Test Hardware**: NVIDIA GeForce RTX 5070 (12 GB, Vulkan `1.4.357`, driver `621.24.0.0`) + Intel Core Ultra 7 270K Plus (8P+16E, 24 threads) + 32 GB RAM on Windows 11.
- **Build Toolchain**: Ninja + `clang-cl` (LLVM 23.1.7) + `lld-link` + `sccache` + ThinLTO (`KYTY_ENABLE_THINLTO=ON`) + LLVM IR PGO (`yotei-zm-perf-v10.profdata`) + Qt `6.10.3` (`msvc2022_64`).
- **Build Hygiene**:
  - Always `git commit` before building release/benchmark binaries so `kytyGitVersion.h` is not `-dirty` (dirty builds disable `_PipelineCache`).
  - Run `gpu_pipeline_tests.exe` after every build and sync `_Build\windows\` and `_Build\windows\install\` (`kyty_emulator.exe`, `.pdb`, `launcher.exe`).

## 2. Completed Milestones (2026-12-13 -> 2026-12-19)

- **Phase 2 CPU/GPU Optimizations (`PGO-v10`):**
  - Step 1B (`ba3889ee`): Live-switchable `KYTY_PERF_ASYNC_CALLER_DL=1` (default ON).
  - Step 2B (`07f97583`): `perf_ow_fast_walk` + `WideWriteMemo` (default ON).
  - Step 3A: `perf_bda_dirty_filter` BDA dirty-page subrange filter (default ON).
  - Step 5A: `perf_region_buf_proof` local 4 MiB region buffer-registry epoch proof (`+4.03%` standing, `+7.26%` spin, default ON).
  - Step 5D: `perf_target_repeat_fast` shared-lock repeat render-target acquisition (`-4.3%` CPU frame time, default ON).
  - Step 6B (`778519fc`): `WavePairRule` exchange cap (`90:3600`) + branchless `EmitPairExchange` dead-store drop (`-47%` to `-49%` on top compute shader `373f8dca`, default ON).
- **Pipeline & Cache Improvements:**
  - Automatic transparent zstd compression for `_PipelineCache/<title>.bin` (`8c8f6199`, `KYTY_PIPELINE_CACHE_ZSTD=1` default).
  - 3-tier Vulkan GPL monolithic upgrade (`bbe8b8af`, `KYTY_GPL=1` opt-in): cache-first monolithic probe + fast-link on miss + E-core background monolithic promotion (`GplUpgradeWorkers`), zero overhead when Off.
- **Frame Generation, Low Latency & Launcher UI:**
  - Native Vulkan AMD FSR Frame Generation (`c8fd5d0f`, `c1f81908`, `e135f006`, `2119957a`): dedicated Vulkan queues, `CommandRecorder` serialization fix, async compute workloads, real frame-delta timing, `F2` overlay stats, zero overhead when Off (`Get-AMD-FSR.cmd`).
  - NVIDIA Reflex Low Latency (`4879d759`, `VK_NV_low_latency2` + Streamline Reflex mode).
  - Redesigned PC-style Graphics Quality presets, live VRAM usage bar pinned in header banner, and clean Screen + Render resolution controls (`1007d5db`, `41abbeea`, `fb08b81a`; DLSS SR removed).

## 3. Next Optimization Phase (`GuestGpu::ExecutionThread` Shadow-ROB)

Clean `1206d63f`/`5f13975b` + `m01_vulkan.sqlite` telemetry shows `ExecutionThread` is `37.28-43.41 ms/f` (`~80%` of frame time; `96.6%` of GPU gaps are CPU starvation while `Thread_VkRecord` is `12.6%-14.1%` busy):
1. **Pillar 1 (`KYTY_PERF_PLAN_WRITTEN=1`):** Written-buffer Shadow `PlanBuffer` + 4 MiB region epoch / write-bloom `O(1)` commit (targets `rebind_buf`, `9.20 ms`).
2. **Pillar 2 (`KYTY_PERF_RCU_TABLESET=1`):** Lock-free RCU `TableSet` & image directory snapshots for `ResolveHelperThread`s (targets `prep_today`, `~4.20 ms`, eliminating Step 6C's `SRWLock` bouncing).
3. **Pillar 3 (`KYTY_PERF_READS_EPOCH=1`):** Page-epoch guard for `FastVerifyLoggedReads` (targets `reads_chk`, `3.30 ms`).
4. **Pillar 4 (`KYTY_PERF_BINDLESS_SHADOW=1`):** Lock-free shadow bindless delta-builder (targets `bindless`, `2.60 ms`).

## 4. Known Regressions / Do Not Re-Try
See `Tried_Tested.md` for full details: Forced EarlyFragmentTests, removing `LOGF` in `KernelWaitEqueue`, `HOST_CACHED` / global ReBAR CPU reads, hard P-core/E-core re-pinning, naive hot-page `VirtualProtect` skip (`c63adc3`), `KYTY_ASYNC_HOST_COPY=1`, `KYTY_SCHEDULER_POP_NO_WAIT=1`, `SynchronizeBuffer` bypass (`67910553`), splitting `FastVerifyLoggedReads` (`fa6aa878`), Step 6C `SRWLock` `TableSet` pre-lookup (`36e19b88`), and 1-shot post-run `nvidia-smi` polls.
