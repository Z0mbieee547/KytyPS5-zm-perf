# Tried & Tested Engineering Ledger (KytyPS5-zm-perf)

> **MANDATORY RULE FOR ALL SESSIONS:** Read this file before proposing or implementing any optimization or fix. Cross-reference the subsystem tag and target function(s) to see if a similar method was already tried, what references it affected, why it succeeded or failed, and what would have to be different for a new approach to succeed. Append or update an entry after every tested or reverted change.

## Golden Baseline Reference
- **Current Stable Commit:** `stable-2026-12-07-v8` (code `3aacd7dd`; prior baseline `stable-2026-12-07-v7` / `c5f3086d`)
- **Reference Hardware:** Intel Core Ultra 7 270K Plus (8P + 16E, 24 threads) | 32 GB RAM | NVIDIA GeForce RTX 5070 12 GB | Windows 11 | NVMe SSD
- **Reference Benchmark (`kyty-20261207-010303.log`):** `3,360` app frames / `5,157` presented (2x DLSS FG), `77` frames >100 ms (`2.29%`, vs `2.5%` on `154817.log`), `0` `ErrorDeviceLost`, `0` `FATAL_FRAMES`, `0` `FAULT_PAGE`, `0` `STALL_WATCHDOG` false positives.
- **Subsystem Tags:** `[VMA]` `[VRAM]` `[BARRIER]` `[PIPELINE]` `[SPIRV]` `[WAVE32]` `[DLSS-FG]` `[SCHEDULER]` `[HOST-MEM]` `[SSD-CACHE]` `[THREADS]` `[KERNEL]` `[PGO]`

## Entry Template (Copy for Every New Experiment)
```markdown
### [TAG] Short Name - `KEPT` | `OPT-IN` | `REVERTED` | `DO NOT RE-TRY`
- **Source / Commits:** Applied `<sha>` (from `<repo/PR>`) | Reverted `<sha>` (if reverted)
- **Functions & Files:** `File.cpp::FuncName()`
- **All References Checked:** `CallerA.cpp:line`, `HookB.cpp:line`, key structs/invariants
- **Build / Cache Impact:** None | Invalidates SPIR-V cache | Requires clean ThinLTO relink (`CMakeFiles\kyty_emulator.dir`)
- **Result (`kyty-YYYYMMDD-HHMMSS.log`):** Concrete FPS, >100 ms stalls, VRAM/RAM peak, visuals/crashes
- **Root Cause:** 1-2 sentences on why it worked or failed
- **Retry Condition:** What would have to change for a future attempt to behave differently
```

---

## Verified Kept Optimizations (`KEPT` / `OPT-IN`)

### [VMA] 64 MiB VMA Large-Heap Blocks - `KEPT`
- **Source / Commits:** `b9048d4f` (adapted from `Senaxx/KytyPS5` `ec6c3f18`)
- **Functions & Files:** `GraphicContext::CreateAllocator()` (`src/graphics/host_gpu/vma.cpp`)
- **All References Checked:** Single `vmaCreateAllocator` call site; `device_buffer_pool` and `requiredFlags` left untouched.
- **Build / Cache Impact:** None.
- **Result:** Reduced 12 GB VRAM fragmentation during heavy -> light -> heavy area transitions; zero regressions.
- **Root Cause:** VMA's default 256 MiB blocks trapped 0.6-3.15 GB of unused holes when textures evicted; 64 MiB blocks free back to Windows much faster.
- **Retry Condition:** N/A (active in baseline).

### [PIPELINE] NVIDIA Fast-First Compute Compilation (`KYTY_PIPELINE_FAST_FIRST_COMPUTE=1`) - `KEPT`
- **Source / Commits:** `a700b273` (adapted from `Jetsku/KytyPS5` `55f68357`)
- **Functions & Files:** `CreatePipelineInternal` (`shaders.cpp`), `CreateComputeOptimizedPipelineBackground` (`shaders.cpp`), `PipelineHousekeeping` (`pipelineCache.cpp`), `pipelineFastFirst.h`
- **All References Checked:** `m_compute_fast[256]` (`pipelineCache.h`) kept safe by swapping ONLY `found.pipeline` (`vk::Pipeline`) in place; 3 `GetComputePipeline` callers (`renderCompute.cpp`, `twinDispatch.cpp`); 60 s retire list; `Stop()` joined before `~PipelineCache()` destroys modules.
- **Build / Cache Impact:** None.
- **Result:** Eliminated 5-51 second cold compute freezes in unexplored areas with identical steady-state FPS.
- **Root Cause:** Building with `eDisableOptimization` unblocks the GPU thread immediately while 2 E-core workers compile and hot-swap the optimized pipeline.
- **Retry Condition:** N/A (active in baseline).
### [SSD-CACHE] Capped Session-Only Temp SSD Cache + Mmap Pipeline Saves + Wear Fuse - `KEPT`
- **Source / Commits:** `ae5b80c8`, `669cb7ee`, `acced81f`, `339c4e19` (mmap save inspired by `Senaxx/KytyPS5` `39073460`)
- **Functions & Files:** `src/common/tempSsdCache.h/.cpp`, `SaveIfDue` / `Save` (`pipelineCache.cpp`), `ShaderPrecompiler::StoreReuse` (`shaderPrecompile.cpp`)
- **All References Checked:** `getPipelineCacheData` (1 site), `m_save_thread.join()` before `TempSsdCache::Shutdown()`, `g_session_created` guard (`339c4e19`), 3-attempt `eIncomplete` cap, cumulative write fuse + error circuit-breaker.
- **Build / Cache Impact:** None (same `KytyPC2` format).
- **Result:** Eliminated ~2 GB heap RAM spikes during `PPSA26344.bin` saves and cleanly deletes `_TempCache\session-<pid>` on exit.
- **Root Cause:** Mapping a `.tmp` file directly avoids allocating a ~2 GB `std::vector` on 32 GB RAM PCs.
- **Retry Condition:** N/A (active in baseline).

### [SPIRV] Entry-Block Static Sampler Caching (`KYTY_SPIRV_CACHE_STATIC_SAMPLERS=1`) - `KEPT`
- **Source / Commits:** `f5bad747` (adapted from `ProjectLeonida/mandy` PR #2862 `bc332322`)
- **Functions & Files:** `LoadSamplerDescriptor` (`src/graphics/shader/recompiler/backend/spirv/spirvEmitterAnalysis.cpp`)
- **All References Checked:** 3 call sites (`spirvEmitterImage.cpp`); dynamic `LoadSamplerDescriptorAt` left untouched with `DecorationNonUniform`.
- **Build / Cache Impact:** Alters SPIR-V hashes once (requires warm rebuild when toggled).
- **Result:** Smaller SPIR-V and smoother camera-pan frametimes once warm; 0 visual glitches.
- **Root Cause:** Avoids re-emitting `OpAccessChain` + `OpLoad` on immutable static samplers at every sample instruction.
- **Retry Condition:** N/A (active in baseline).

### [SPIRV] Dominated Read-Only Buffer Load Reuse (`KYTY_PERF_IR_DOM_LOADS`) - `OPT-IN`
- **Source / Commits:** `d4405b3d` (adapted from `lobomfz/VIctory-xmem` `fd19a206`)
- **Functions & Files:** `src/graphics/shader/recompiler/ir/passes/DominatedLoadReuse.cpp`
- **All References Checked:** Registered in `ShaderRecompiler.cpp`, included in `shaderEnv.h`; excludes writable/UAV/BDA-aliased buffers and invalidates on store/atomic/barrier/loop back-edges.
- **Build / Cache Impact:** Separate cache key via `shaderEnv.h`.
- **Result:** Clean visuals when enabled; reduces redundant read-only SRV loads across branches.
- **Root Cause:** Safe CSE for read-only memory loads (hundreds of cycles), unlike cheap integer ALU.
- **Retry Condition:** Do NOT extend to `IAdd32`/`IMul32`/`BitfieldExtract` (increases VGPR live ranges on RTX 5070).

### [BARRIER] Narrowed & Batched Buffer Upload/Download Barriers (`KYTY_PERF_NARROW_BARRIERS=1`) - `KEPT`
- **Source / Commits:** `22280b44` (inspired by `ReVIctory` `3e5cb1d4` / `docs/card-time.md`)
- **Functions & Files:** `src/graphics/host_gpu/renderer/cache/bufferCache.cpp`
- **All References Checked:** Preserved `native.pipelineBarrier(...)` so `Wrap_vkCmdPipelineBarrier` (`textureMove.cpp`) and `Hook_vkCmdPipelineBarrier` (`commandRecorder.cpp`) stay intact.
- **Build / Cache Impact:** None.
- **Result:** Reduced GPU pipeline bubbles on buffer uploads/downloads with 0 visual regressions.
- **Root Cause:** Avoids draining all graphics+compute stages (`eAllCommands`) when only transfer/shader stages are involved.
- **Retry Condition:** N/A (active in baseline).

### [KERNEL] Thread-Local Last-Mapping Cache in `ProtectMappedUnlocked` - `KEPT`
- **Source / Commits:** `a1df7cbd` (adapted from `yumlevi/KytyPS5` `dc06d9f0`)
- **Functions & Files:** `ProtectMappedUnlocked` (`src/kernel/memoryAddressSpace.inc`)
- **All References Checked:** `m_mapped_generation` incremented at both `m_mapped` mutation sites (`emplace`, `erase`) under exclusive `m_mutex`.
- **Build / Cache Impact:** None.
- **Result:** Skips `std::map::upper_bound` tree walks on ~45% of `VirtualProtect` calls with zero behavioral change.
- **Root Cause:** Repeated protections inside the same guest mapping hit the thread-local cache directly.
- **Retry Condition:** N/A (active in baseline).

### [THREADS] Pin Background Shader Workers to E-Cores (`KYTY_SHADER_BG_ECORES=1`) - `KEPT`
- **Source / Commits:** `91a58ed0`, `ad0e7901` (adapted from `yumlevi/KytyPS5` `fc5a38ae`)
- **Functions & Files:** `PinCurrentThreadToEfficiencyCpus` (`src/common/threads.cpp`), `FastFirstComputeWorkers::WorkerLoop` (`pipelineCache.cpp`), `ShaderPrecompiler`
- **All References Checked:** Gated on hybrid CPUs with `>= 8` E-cores (`HasHybridEfficiencyCpus`), leaving non-hybrid CPUs and `--precompile-only` untouched.
- **Build / Cache Impact:** None.
- **Result:** Keeps background shader compiles off P-cores during gameplay.
- **Root Cause:** Prevents background driver compiles from preempting game/GPU/resolve threads on hybrid Intel CPUs.
- **Retry Condition:** N/A (active in baseline).
### [PIPELINE] Full Fast-First `driver_cache` Persistence & Async `.vkbin` Writes - `KEPT`
- **Source / Commits:** `8e13493f`, `0ab35025`
- **Functions & Files:** `CreateComputeOptimizedPipelineBackground` (`shaders.cpp`), `PipelineBinaryCache::SaveCompute` (`pipelineBinaryCache.h`)
- **All References Checked:** `FastFirstComputeWorkers::WorkerLoop` (`pipelineCache.cpp`), `PipelineBinaryCache::TryLoadCompute` (`shaders.cpp`), `Flush()` (`~PipelineCache`).
- **Build / Cache Impact:** None.
- **Result:** Cut slow compute compiles from `127` down to `4` in 5-minute runs and eliminated disk-flush stalls via `.tmp.<seq>` atomic rename.
- **Root Cause:** Persisting `< 200 ms` background builds avoids recompiling them every launch; async rename keeps `TryLoadCompute` race-free.
- **Retry Condition:** N/A (active in baseline).

### [PIPELINE] Opt-In 4-Part Fast GPL (`KYTY_GPL=1`) - `OPT-IN`
- **Source / Commits:** `93f289ee`, `7204b919`, `7a02d660`
- **Functions & Files:** `GplCache` (`pipelineCache.cpp` / `shaders.cpp`), Launcher Graphics toggle
- **All References Checked:** Persistent layouts owned inside `GplCache`; PR/FS libraries keyed by `program.id` (fixes UAF heap corruption); depth-only (`!ps_active`) Z-prepass forced monolithic (`93f289ee`).
- **Build / Cache Impact:** None.
- **Result:** Links new graphics pipelines in `~0.007 ms` avg; verified clean when opt-in enabled.
- **Root Cause:** Owning layouts inside `GplCache` prevents premature destruction while libraries remain linked.
- **Retry Condition:** Keep depth-only Z-prepass monolithic; keep opt-in until verified across all titles.

### [PIPELINE] 3-Tier GPL Monolithic Upgrade (Cache-First Probe + E-Core Background Promotion) - `KEPT`
- **Functions & Files:** `CreatePipelineInternal` & `CreateGraphicsMonolithicBackground` (`shaders.cpp`), `GplUpgradeWorkers`, `DrainGplUpgrades`, `EnqueueGplUpgrade`, `EvictIdlePipelines`, `~PipelineCache` (`pipelineCache.cpp` / `pipelineCache.h`)
- **All References Checked:** `GetGraphicsPipeline`, `RecreateGraphicsPipeline`, `PipelineHousekeeping`, `FindGraphicsPipeline` (`m_pipelines_mutex` unique_lock on swap), `EvictIdlePipelines` (pins `m_gpl_upgrade->IsPending(key)` so `VkPipelineLayout` stays alive), `StopBackgroundCompiles`, and `~PipelineCache` strict shutdown order.
- **Build / Cache Impact:** Monolithic compiles write into `m_driver_cache` (`PPSA26344.bin`), so subsequent launches hit Tier 0 (`eFailOnPipelineCompileRequired`) in <0.05 ms. Zero overhead when `KYTY_GPL` is Off (`m_gpl_upgrade` not created).
- **Result:** Eliminates the permanent fast-linked GPL GPU penalty on NVIDIA while preserving stutter-free first draws; `GpuPipelineTests` pass.

### [DLSS-FG] Private 3-Slot Depth/Mvec Snapshots + DRS Resize Sync + Clean Exit - `KEPT`
- **Source / Commits:** `23f0340d`, `bc8e6bc9`, `f985aa63`, `b0e504c1`
- **Functions & Files:** `StreamlineDlss` (`src/graphics/presentation/streamlineDlss.cpp`), `renderCompute.cpp`, `vulkanWindow.cpp`
- **All References Checked:** DRS resize synchronized with `waitIdle`; upstream 2 resolve helpers preserved; `TerminateProcess(0)` on exit prevents Streamline `LdrShutdownProcess NULL+0x68` crash; swapchain recovery handles fullscreen-lost/timeout.
- **Build / Cache Impact:** None.
- **Result:** Stable 2x DLSS FG (`~97-102 FPS` in village) with 0 black flashes and 0 exit crashes.
- **Root Cause:** Private 3-slot snapshots prevent Present UAF and depth/mvec overwrite races.
- **Retry Condition:** Do NOT add 4K `snap_hudless[3]` copies when swapchain != 4K (`25adf3f4` reverted).

### [VULKAN] Validation Fixes, `WorkerHeapCommit` Serialization, Bindless O(1) Index, `0 Debug Mode` & Launcher PE Version - `KEPT`
- **Source / Commits:** `bdbfccf7`, `f2f0f178`, `68c53af8`, `b94c98c1`, `ed5c3b23`, `b46068e4`, `b5af42d0`, `d2f08455`
- **Functions & Files:** `shaders.cpp` (`pipelineCreationCacheControl`, `VK_KHR_maintenance5`), `RecordPackets::WorkerHeapCommit`, `BindlessTable`, `TextureCache` GC, `launcher.exe` `VERSIONINFO`
- **All References Checked:** `VK_KHR_pipeline_binary` requires `VK_KHR_maintenance5`; `BindlessTable` 2 Mi region cap; `KYTY_ZERO_DEBUG=1` opt-in.
- **Build / Cache Impact:** None.
- **Result:** Clean Vulkan validation, eliminated `WorkerHeapCommit` races, faster bindless lookups, and reduced Windows Defender false positives on `launcher.exe`.
- **Root Cause:** Fixed missing spec dependencies and multi-thread races cleanly.
- **Retry Condition:** N/A (active in baseline).
---

### [SPIRV] Opt-In `RayFlagSkipAABBsKHR` (`0x200`) + Null-TLAS Guard (`KYTY_RT_SKIP_AABBS=1`) - `OPT-IN`
- **Source / Commits:** `13e6453d` (adapted from `gamingwithhomie/larp` `rayquery.rs` & `iceboerg00/larp-amd` `67fafdba`)
- **Functions & Files:** `RayQuerySkipAABBsFlag` (`spirvEmitterRayQueryShared.h`), `InitializeOracleVariables` / `EmitBvhOracle` (`spirvEmitterOracle.cpp`), `EmitRayQueryInit` / `EmitRayQueryValid` / `EmitRayQueryInitialize` (`spirvEmitterRayQuery.cpp`), `src/common/shaderEnv.h`, `tests/RayQueryFlagsTests.cpp`
- **All References Checked:** Verified ALL `vk::AccelerationStructureGeometryKHR` sites in `src/graphics/host_gpu/renderer/rayTracingSlots.cpp` (`TriangleGeometry` line 286, `run_blas` line 1456, `CommitCall` line 1487; zero AABB/procedural BLASes in `src/`); audited all 3 `spv::OpRayQueryInitializeKHR` call sites + `RayQueryTraversal.cpp` (`1243`, `1348`) + `Refill` (`DoneBit` guard). 12/12 CTest passed (including `ray_query_flags`).
- **Build / Cache Impact:** Registered in `src/common/shaderEnv.h` without an `EnvDefaults` entry: when unset (default OFF), `ENV_FINGERPRINT` stays `046ecd41962c292e` (`set=6`, warm cache intact). Setting `KYTY_RT_SKIP_AABBS=1` hashes `cc4c7650e86ba187` (`set=7`) and resets the single `PPSA26344.reuse` file on each fingerprint switch (~70 s background re-translation).
- **Result (`kyty-20261207-000255.log`, `001058.log`, `001540.log`, `001941.log`):**
  - RTGI ON, unset (`000255.log`): `2,160` app frames, `0` >100 ms stalls (`0.0%`), `0` `ErrorDeviceLost` / `FATAL_FRAMES` / `FAULT_PAGE` (DLSS FG stays in 1x waiting mode under game's internal RT graphics mode).
  - RTGI ON, `KYTY_RT_SKIP_AABBS=1` (`001058.log`): `2,040` app frames, `0` >100 ms stalls (`0.0%`), `0` `ErrorDeviceLost` / `FATAL_FRAMES` / `FAULT_PAGE`.
  - RTGI OFF, unset (`001540.log`): `2,520` app frames, `0` >100 ms stalls (`0.0%`), `0` errors (0 regression vs `3f1dddfb` baseline).
  - RTGI OFF, `KYTY_RT_SKIP_AABBS=1` (`001941.log`): `3,480` app frames / `5,369` presented (2x DLSS FG), `111` >100 ms stalls (`3.19%`, during 73 s `.reuse` rebuild from alternating env fingerprint), `0` errors.
  - Note: Toggling the game's internal Ray Tracing mode mid-session (`235349.log`) hit a pre-existing host `0xC0000005` at `0xffffffffffffffff` (`runtimeLinker.cpp:789`); launching directly with RT mode saved was 100% stable across all runs.
- **Root Cause:** KytyPS5 builds exclusively `VK_GEOMETRY_TYPE_TRIANGLES_KHR` BLASes, so `RayFlagSkipAABBsKHR` (`0x200`) safely enables the hardware triangle-only RT traversal fast path; guarding `ContextTlas != 0` before `OpConvertUToAccelerationStructureKHR` + `OpRayQueryInitializeKHR` prevents null-TLAS GPU faults while keeping `DoneBit`/`Dead` consistent so `OpRayQueryProceedKHR` never runs on uninitialized queries.
- **Retry Condition:** Keep `KYTY_RT_SKIP_AABBS` opt-in (default OFF) until benchmarked with `presentmon-cli` under steady-state warm `.reuse` cache (without alternating `ENV_FINGERPRINT` between runs).


### [DIAG] Zero-Cost Contended-Lock Stall Watchdog (`KYTY_STALL_WATCHDOG_S=15`) & `ErrorDeviceLost` Shader-Hash Recorder - `KEPT`
- **Source / Commits:** `c5f3086d` (adapted from `gamingwithhomie/larp` `stall.rs` & `iceboerg00/larp-amd` `4157f797`)
- **Functions & Files:** `Common::StallWatchdog` (`src/common/stallWatchdog.h/.cpp`), `TrackingSpinLock::lock` (`regionManager.h`), `MasterSemaphore::Wait` (`masterSemaphore.cpp`), `commandScheduler.cpp`, `bufferCache.cpp`, `textureCache.cpp`, `pipelineCache.cpp`, `renderCompute.cpp`, `renderDraw.cpp`, `swapchain.cpp`, `graphicsRun.cpp`, `tests/StallWatchdogTests.cpp`
- **All References Checked:** Audited all lock & blocking-wait sites in `regionManager.h`, `commandScheduler.cpp`, `bufferCache.cpp`, `textureCache.cpp`, `pipelineCache.cpp`, `masterSemaphore.cpp`, plus `DebugPresentCount()` in `swapchain.cpp` and `GuestGpu::Shutdown()` in `graphicsRun.cpp`; confirmed zero core header struct layout edits. 13/13 CTest passed (including `stall_watchdog`).
- **Build / Cache Impact:** Clean ThinLTO+PGO relink (`CMakeFiles\kyty_emulator.dir`, `lto_cache`, `common\CMakeFiles\common.dir` wiped). `KYTY_SHADER_REVISION` and shader cache untouched.
- **Result (`kyty-20261207-005635.log`, `kyty-20261207-010303.log`):**
  - Run 1 (`005635.log`, 2m11s, cold precompile): `1,800` app frames / `2,161` presented, `3` >100 ms frames (`0.17%`), `0` `ErrorDeviceLost` / `FATAL_FRAMES` / `FAULT_PAGE`. Watchdog fired once during >15 s cold shader precompile on splash `frame=1` (`STALL_WATCHDOG frame=1 stalled_ms=15011 last_cs=0x0 last_ps=0x0`), verifying live trigger behavior; `0` in-game stalls.
  - Run 2 (`010303.log`, 2m44s, warm cache): `3,360` app frames / `5,157` presented (2x DLSS FG), `77` >100 ms frames (`2.29%` vs `2.5%` golden baseline -> 0 FPS overhead), `0` `STALL_WATCHDOG` false positives, `0` `ErrorDeviceLost` / `FATAL_FRAMES` / `FAULT_PAGE`, clean exit.
- **Root Cause / Design:** `ContendedUniqueLock` and `TrackingSpinLock` only write thread-local `alignas(64)` atomic wait slots after `try_lock()` / CAS fails (zero atomic writes on uncontended hot paths); `NoteComputeShader`/`NotePixelShader` use relaxed atomic stores with no locks or allocations.
- **Retry Condition:** Optional polish if desired: gate arming on `last_cs != 0 || last_ps != 0` (first actual 3D dispatch/draw) so >15 s cold shader precompile on splash `frame=1` never logs a benign precompile stall.

### [SPIRV] Cold CPU Shader Translation Speedup: Flat Bitset Dominators, Dense IR Passes, Batched DCE & `LoopBoundProof` Memoization - `KEPT`
- **Source / Commits:** `3aacd7dd` (adapted from `gamingwithhomie/larp` `2d63cd79` PR #1769)
- **Functions & Files:** `ComputeDominators` / `NaturalLoopBody` / `TarjanVisit` (`ShaderCFG.cpp`), `Validate` (`Program.cpp`), `DropDeadArgsForDce` / `EliminateDeadCode` (`Value.h/.cpp`, `DeadCodeElimination.cpp`), `RewriteToSsa` (`SsaRewrite.cpp`), `FoldWorklist` / `ConstantPropagationPass` (`ConstantPropagation.cpp`), `ExecSelectElider` (`ReadLaneElimination.cpp`), `EliminateDominatedLoads` (`DominatedLoadReuse.cpp`), `BlockDominates` / `BoundedLoop` / `TrueOnEveryLane` / `VectorOffsetBits` (`ResourceTracking.cpp`), `RuntimeValidator::Validate` (`SrtWalker.cpp`)
- **All References Checked:** Audited all `BasicBlock::dominators`, `Graph::Dominates`, `Inst::Uses()`, `Block::Definition()`, and `Inst::Definition(0)` callers across `src/` and `tests/`; zero struct layout changes; 14/14 CTest passed (`shader_cfg` 174/174 in `1.87 s`).
- **Build / Cache Impact:** Clean ThinLTO+PGO relink (`CMakeFiles\kyty_emulator.dir` + `lto_cache` wiped). `KYTY_SHADER_REVISION` unchanged (`bc38662a0c402095b36dc8ff405e733d15579ae2`); 100% bit-identical SPIR-V SHA-256 verified across 8/8 heaviest real Ghost of Yotei compute shaders.
- **Result (8 heavy CS benchmark + `kyty-20261207-015750.log`):**
  - 8 heaviest real CS shaders (`PPSA26344.classes1.cs.journal`): **`6,459.2 ms -> 1,758.6 ms` (-72.8%, 3.67x faster)**, 8/8 bit-identical SHA-256. Worst shader `0xb90c32d67045cb73` (`533` blocks, `932,685` SPIR-V words): **`5,114.0 ms -> 597.7 ms` (-88.3%, 8.6x faster)**; other 7 heavy shaders: **-10.6% to -16.9%** each (`220.6 -> 183.3 ms`, `189.8 -> 168.7 ms`, etc.). `shader_cfg_tests`: `2,192 ms -> 1,803 ms` (-17.7%).
  - Warm gameplay (`kyty-20261207-015750.log`): `SHADER_REUSE_DISK` loaded `13,433` entries / `10,913` plans (`0` cache invalidation), `4,790/4,790` precompiled in driver cache, `3,960` app frames / `6,160` presented (2x DLSS FG), `0` `ErrorDeviceLost` / `FATAL_FRAMES` / `FAULT_PAGE`, clean exit.
- **Root Cause / Design:** Eliminated per-iteration vector allocations in dominators, `O(N^2)` `RemoveUse` linear erases during DCE, hash-map pointer lookups in hot IR passes, and repeated ~100 ms `LoopBoundProof` BDD rebuilds per `(phi, compare, increment_block)` in `BoundedLoop`.
- **Retry Condition:** Kept unconditionally; SPIR-V output is bit-identical.

### [DLSS-SR] Opt-In NVIDIA Streamline DLSS Super Resolution & DLAA (`KYTY_DLSS_SR=1`) - `OPT-IN`
- **Source / Commits:** `71f80b8c`, `99200ed2`, `59b01619`, `cd789784` (adapted from `gamingwithhomie/larp` `dlss.rs`, `iceboerg00/larp-amd` `798bcfd4` & `f381beea`, NVIDIA Streamline `v2.14.16` `sl_dlss.h`)
- **Functions & Files:** `StreamlineDlss::TryEvaluateDlssSr` / `NoteFsr3PrepareInputs` / `TagFrameForPresent` / `InitBeforeVulkan` / `OnDeviceCreated` (`streamlineDlss.h/.cpp`), `TryCaptureFsr3ForStreamline` (`renderCompute.cpp`), `swapchain.cpp`, `performanceOverlay.cpp`
- **All References Checked:** Audited all `StreamlineDlss::`, `TryCaptureFsr3ForStreamline`, `CommandRecorder::ReserveCall`/`CommitCall`, and `Swapchain::Record`/`Present` call sites; zero core GPU header struct layout edits; 14/14 built CTest suites passed; `--dlss-check` passed (`fg=1(2x,max_gen=5) | sr=1(Quality/DLAA)` on RTX 5070).
- **Build / Cache Impact:** None (`KYTY_SHADER_REVISION` unchanged). When `KYTY_DLSS_SR=0` (default), takes the exact existing path with 0 extra allocations, barriers, or Streamline calls.
- **Result (3-way A/B on Ghost of Yotei `1920x1080 -> 3840x2160` upscale -> `2560x1440` swapchain):**
  - Run A (`kyty-20261207-023422.log`, `KYTY_DLSS_SR=0`, `DLSS_FG=1`): `2,880+` app frames / `4,210+` presented (`2x`), `0` errors — zero regression vs `stable-2026-12-07-v8`.
  - Run B (`kyty-20261207-024408.log`, `KYTY_DLSS_SR=1` Quality, `DLSS_FG=0`): 4m00s clean run (`3,792+` frames), `0` `ErrorDeviceLost` / `FATAL` / `STREAMLINE[ERR]`.
  - Run C (`kyty-20261207-030505.log`, `KYTY_DLSS_SR=1` Quality, `DLSS_FG=1`): 3m44s clean run (`3,600` app frames / `5,532` presented, locked `presented_last=2` 2x DLSS FG from frame `2160` through `3600`), `0` `ErrorDeviceLost` / `0xc0000374` / `FATAL` / `STREAMLINE[ERR]`, `171` >100 ms frame warnings (`4.75%`, higher than `~2.5%` FSR 3 baseline because 4K DLSS Transformer Preset K adds GPU/VRAM load on 12 GB RTX 5070).
- **Root Cause / Key Engineering Lessons:**
  - Enqueuing `slEvaluateFeature(kFeatureDLSS, ...)` as an async `CommandRecorder::ReserveCall`/`CommitCall` packet avoids both concurrent `VkCommandBuffer` recording (`ErrorDeviceLost` in `023750.log`) and per-frame synchronous drain stalls (`025705.log`).
  - Serializing Streamline API calls across Render (SR) and Present (FG) threads with `sl_api_mutex` + FIFO `sr_tokens` queue eliminates `0xc0000374` heap corruption (`024830.log`), duplicate `slSetConstants` errors, and 1x FG fallback.
  - Launcher Display Settings (`76b33f60`): Moved `Render resolution` (`Dynamic`, `1080p`, `900p`, `720p`) out of Mods into Display Settings and added `DLSS Super Resolution` toggle (default OFF) + mode dropdown. Confirmed Ghost of Yotei unconditionally registers `3840x2160` flip buffers (`VIDEOOUT_REGISTER 3840x2160`) without querying `sceVideoOutGetOutputStatus`/`WQHD`.
  - Mode comparison (`Quality` `032958.log` vs `Performance` `033341.log`, both 3m20s with 2x DLSS FG): `Performance` (Preset M) cut >100 ms warnings by 33% (`165` -> `110`, `5.09%` -> `3.27%`) and increased presented frames by +13% (`4,635` -> `5,256`), with `0` crashes/errors.
- **Retry Condition:** Keep strictly opt-in (`KYTY_DLSS_SR=0` default). Best for image quality at 1080p or paired with `900p`/`720p` Render resolution for a net FPS gain; keep OFF for maximum FPS at 1080p.

### [DIAG] Zero-Overhead Hierarchical Frame-Time Breakdown (`Common::FrameProfile`, F2 Overlay & Headless `profile_measure`) - `KEPT`
- **Source / Commits:** `eabc7b23` (initial QPC implementation), `abc03dac` (startup-calibrated invariant `__rdtsc()` + raw tick accumulation in hot scopes)
- **Functions & Files:** `Common::FrameProfile` (`src/common/frameProfile.h/.cpp`), `Common::DiagFastPath::kFrameProfile` (`src/common/diagFastPath.h/.cpp`), `DrawFrameBreakdown` (`src/graphics/presentation/performanceOverlay.cpp`), `profile_measure` (`src/common/liveControl.h/.cpp`), scoped hooks in `graphicsRun.cpp`, `renderDraw.cpp`, `renderCompute.cpp`, `descriptors.cpp`, `pipelineCache.cpp`, `gpuTimer.cpp`, `tests/FrameProfileTests.cpp`.
- **All References Checked:** Audited `DiagFastPath::g_state`, `PerformanceOverlay*`, `LiveControl::NotePresent`, `PrepareBindingsToday`, `CommitBindings`, `AcquireRenderTargets`, `CommitPreparedDraw`, `GpuTimer`, and `KYTY_ZERO_DEBUG=1`. `FrameProfileTests` (including `TestNowNsAccuracy`), `StallWatchdogTests`, and `GpuPipelineTests` all passed.
- **Build / Cache Impact:** None (`KYTY_SHADER_REVISION` and warm shader/pipeline caches untouched; zero hot-path overhead when off: 1 relaxed byte load of `DiagFastPath::g_state`).
- **Result (Live Ghost of Yotei, `_Build\bench_live.log`):**
  - Initial QPC (`eabc7b2`): `measure 5` `18.00 FPS` (`p50=54.54 ms`, `render_cpu=48.96 ms`) vs `profile_measure 5` `16.40 FPS` (`p50=61.02 ms`, `render_cpu=49.73 ms`, `overhead_ms=12.13 (19.9%)`, `panel_ms=0.13`). F2 overlay visually verified in-game via lossless zoom (`0` crashes/errors).
  - Calibrated `__rdtsc()` (`abc03da`, A-B-A `4 s` windows):
    - `clean_a`: `18.75 FPS` (`p50=52.73 ms`, `p95=59.65 ms`, `render_cpu=44.38 ms`)
    - `prof_b`: `19.25 FPS` (`p50=51.99 ms`, `p95=56.64 ms`, `render_cpu=43.63 ms`) — **`overhead_ms=0.78 (1.5%)`, `panel_ms=0.12`** (down **15.6×** from `12.13 ms / 19.9%` on QPC), zero measurable FPS impact.
    - `clean_c`: `19.25 FPS` (`p50=51.06 ms`, `p95=55.85 ms`, `render_cpu=42.41 ms`)
    - Full breakdown (`prof_b`): `resolve_helpers=37.37 ms`, `resolve_work=25.21 ms`, `cp_work=20.73 ms`, `exec_bind=19.19 ms` (`dispatch=6.51`, `draw=6.39`, `stage_res=4.47`, `write_desc=1.83`), `exec_record=13.72 ms` (`rt=1.24`, `vk_cmd=1.19`), `exec_check_ahead=0.81 ms`.
- **Root Cause / Design:** Lock-free single-writer `alignas(64)` thread slots with nested-child subtraction avoid double counting and cross-thread atomic RMWs. Accumulating raw invariant `__rdtsc()` ticks in `EnterScope`/`ExitScope` eliminates QPC calls and FP math from hot scopes, converting ticks to nanoseconds once per snapshot. Use `profile_measure` as Workflow 03 Boot-1 soft attribution gate; keep Boot-2 final promotion gate uninstrumented via clean `PresentMon`.
- **Retry Condition / Optional Polish:** Done (`abc03dac`). Active profiling overhead is now `0.78 ms/frame (1.5%)` across all threads.

---

## Reverted & Do-Not-Re-Try Experiments (`REVERTED` / `DO NOT RE-TRY`)

### [VMA] Dedicated 16 MiB Small-Texture VMA Pool (`KYTY_VMA_SMALL_IMAGE_POOL`) - `REVERTED`
- **Source / Commits:** Applied `eb054664` (from `gamingwithhomie/larp` `texheap.rs`) | Reverted `3f1dddfb`
- **Functions & Files:** `GraphicContext::CreateAllocator()` (`vma.cpp`), `vmaCreateImage` (`vma.cpp`), `graphicContext.h`
- **All References Checked:** `device_buffer_pool`, `vmaCreateImage`, `vmaDestroyImage`, `GraphicContext` struct layout.
- **Build / Cache Impact:** Changed `graphicContext.h` struct layout - **required clean ThinLTO relink** (deleting `CMakeFiles\kyty_emulator.dir`) on revert.
- **Result:** Doubled gameplay `>100 ms` stalls (`73` -> `152-165`, `2.5%` -> `4.3%-6.0%`).
- **Root Cause:** Carving a separate 16 MiB pool out of 12 GB VRAM reduced shared contiguous VRAM headroom, forcing more frequent eviction storms during area transitions.
- **Retry Condition:** Only reconsider on 16+ GB VRAM GPUs or if `TextureCache` eviction tracks per-pool pressure separately.

### [VRAM] 30 ms Cached `GetVramBudgetState` (`KYTY_VRAM_BUDGET_CACHE_MS`) - `REVERTED`
- **Source / Commits:** Applied `04befb90` (from `gamingwithhomie/larp` `cardmem.rs`) | Reverted `3f1dddfb`
- **Functions & Files:** `GraphicContext::GetVramBudgetState` (`src/graphics/host_gpu/vma.cpp`)
- **All References Checked:** `bufferCache.cpp`, `textureCache.cpp`.
- **Build / Cache Impact:** None.
- **Result:** Contributed to `>100 ms` stall doubling (`73` -> `152-165`, `2.5%` -> `4.3%-6.0%`).
- **Root Cause:** Stale 30 ms budget readings allowed `MakeRoomForImage` to overshoot the 12 GB VRAM budget during rapid streaming bursts before eviction reacted.
- **Retry Condition:** Only safe if every allocation increments an exact local byte delta against the cached budget.

### [PIPELINE] Aggressive `KYTY_PIPELINE_IDLE_FRAMES=3600` Eviction - `REVERTED`
- **Source / Commits:** Applied `75a9502d` (from `gamingwithhomie/larp` `pipeline/make.rs`) | Reverted `3f1dddfb`
- **Functions & Files:** `PipelineCache::EvictIdlePipelines` (`src/graphics/host_gpu/renderer/pipeline/pipelineCache.cpp`)
- **All References Checked:** `m_compute_fast[256]`, `m_fast_first_compute->IsPending()`, `scheduler.DeferOperation`.
- **Build / Cache Impact:** None.
- **Result:** Reverted together with `eb054664` / `04befb90` to restore clean `82b44907` baseline (`73` stalls / `2.5%`).
- **Root Cause:** Re-creating evicted pipelines every ~1-2 minutes during back-and-forth area movement added avoidable recreate overhead when VRAM was already fine at `9000` frames.
- **Retry Condition:** Re-test in isolation ONLY if a 30+ minute session shows pipeline memory growth exceeding 1 GB.

### [DLSS-FG] FSR3 `snap_hudless[3]` + `mvecScale` Normalization - `DO NOT RE-TRY`
- **Source / Commits:** Applied `25adf3f4` | Reverted `82b44907`
- **Functions & Files:** `StreamlineDlss` / `TryCaptureFsr3ForStreamline` (`renderCompute.cpp`)
- **All References Checked:** DLSS-G resource tagging, `snap_hudless`, swapchain dimensions.
- **Build / Cache Impact:** None.
- **Result:** `waitCPUFence` timeout -> `ErrorDeviceLost`.
- **Root Cause:** `fsr3=3840x2160 != swapchain=2560x1440` (`distinct=0`), wasting ~192 MiB VRAM and 4K GPU copies every frame until the GPU hung.
- **Retry Condition:** Only revisit if FSR3 output and swapchain dimensions match 1:1 with zero extra 4K staging copies.

### [HOST-MEM] `HOST_CACHED` (`memoryTypes[3]`) on All `eHostAllocationEXT` Imports - `DO NOT RE-TRY`
- **Source / Commits:** Reverted `37f05d9c` (inspired by `xcl-dev/xcl` PR #2844)
- **Functions & Files:** `Buffer::ImportGuestMemory` (`streamBuffer.cpp`), `Buffer(..., GuestDirectTag)` (`streamBuffer.cpp`)
- **All References Checked:** `bufferCache.cpp`, `m_coherent = true`, `commandScheduler.cpp` (no `eHostWrite` barrier).
- **Build / Cache Impact:** None.
- **Result (`kyty-20261202-130610.log`):** `HOST_IMPORT_MEMTYPE types=0xc chosen=3 flags=0xe` - graphical flashes, red character models, and missing surfaces when moving heavy -> light area.
- **Root Cause:** NVIDIA GPU L2 cached BDA fallback model/material chunks across CPU overwrites with no `eHostWrite` invalidation, serving stale geometry bytes.
- **Retry Condition:** Never enable `HOST_CACHED` on BDA fallback chunks (`ImportGuestMemory`).

### [SCHEDULER] Non-Sleeping `TryPopPendingOperations` Default ON (`KYTY_SCHEDULER_POP_NO_WAIT=1`) - `DEFAULT OFF`
- **Source / Commits:** Added `3613f692` (from `yumlevi/KytyPS5` `965d724c`) | Defaulted OFF in `b9048d4f`
- **Functions & Files:** `CommandScheduler::TryPopPendingOperations` (`commandScheduler.cpp`), 5 draw/dispatch callers (`renderCompute.cpp`, `renderDraw.cpp`).
- **All References Checked:** 4 blocking sync callers (`commandScheduler.cpp`, `faultManager.cpp`, `rayTracingSlots.cpp`) kept blocking.
- **Build / Cache Impact:** None.
- **Result (`kyty-20261202-214447.log` -> `220352.log`):** Delaying deferred frees while VRAM was near budget worsened heavy-area memory pressure; defaulting `KYTY_SCHEDULER_POP_NO_WAIT=0` restored smooth play.
- **Retry Condition:** Only re-test ON on 16+ GB VRAM cards with > 3 GB VRAM headroom.

### [HOST-MEM] `KYTY_ASYNC_HOST_COPY=1` Default ON - `DO NOT RE-TRY`
- **Source / Commits:** Defaulted OFF in `6630d5b3`
- **Functions & Files:** `BufferCache` async host copy path
- **All References Checked:** Vertex/instance buffer reads during command recording.
- **Build / Cache Impact:** None.
- **Result:** Stretched-polygon vertex races and `0xc0000374` heap corruption crashes.
- **Root Cause:** Guest CPU overwrote staging/vertex memory concurrently with async host copy threads.
- **Retry Condition:** Never enable without immutable guest-page snapshotting.

### [VMA] 64 KiB VMA Buffer Pool (`KYTY_BUFFER_POOL_AHEAD`) & Deferred Texture Upload Pacing (`KYTY_TEXTURE_UPLOAD_BUDGET_MB`) - `DO NOT RE-TRY`
- **Source / Commits:** Reverted `f3c9869c`, `a7604fb3`, `41990cb9` back to `bc8e6bc9`
- **Functions & Files:** `BufferCache` VMA pool suballocation & `TextureCache` mip upload pacing
- **All References Checked:** Bindless texture views, guest streaming ring reuse, vertex/instance/BDA subranges.
- **Build / Cache Impact:** None.
- **Result:** Broken model/world loading, NaN bloom spikes, and corrupted/clamped bindless views.
- **Root Cause:** Recycled unzeroed 64 KiB VMA blocks left stale bytes in unwritten BDA/vertex subranges; deferring mip uploads read guest staging memory after the game's streaming ring reused/unmapped it.
- **Retry Condition:** Only possible if recycled buffer suballocations are zeroed and texture staging bytes are copied into private host memory before deferring.

### [SPIRV] Hardware `DenormFlushToZero`, Forced Early-Z (`8f2b10b`), Global ReBAR (`b68eed28`), Hot-Page `VirtualProtect` Skip (`c63adc3`), Hard P-Core Pinning, `KernelWaitEqueue` `LOGF` Removal (`61db2f8`) - `DO NOT RE-TRY`
- **Source / Commits:** `spirvEmitterAluHelpers.cpp`, `SESSION_HANDOFF.md` (`8f2b10b`, `b68eed28`, `c63adc3`, `61db2f8`)
- **Functions & Files:** `SpirvEmitter`, `vma.cpp` / `streamBuffer.cpp`, `memoryAddressSpace.inc`, `threads.cpp`, `KernelWaitEqueue`
- **All References Checked:** Fragment/compute SPIR-V emission, VMA memory types, guest page-fault guards.
- **Build / Cache Impact:** Varies.
- **Result:** Black kimono/hat/saddle (`DenormFlushToZero`), visual artifacts (Early-Z), worse perf (global ReBAR, hard P-core pinning), or stale-memory corruption (`VirtualProtect` skip).
- **Retry Condition:** Only reconsider Early-Z if strictly gated on PS5 `DEPTH_BEFORE_SHADER`; only reconsider game-thread P-core hints using soft `SetThreadSelectedCpuSets` excluding the 4 reserved GPU cores.
### [PIPELINE] Early Compute Compile on Shader Registration (`KYTY_EARLY_COMPUTE_COMPILE=1`) - `DEFAULT OFF`
- **Source / Commits:** Added `8c504352` | Defaulted OFF `0afa507a`, `ab9302eb`
- **Functions & Files:** `NotifyEarlyComputeShader`, `ShaderPrecompiler` (`shaderPrecompile.cpp`)
- **All References Checked:** Compute shader registration path before first dispatch.
- **Build / Cache Impact:** None.
- **Result:** Defaulted OFF; buffering skipped when disabled (`ab9302eb`).
- **Root Cause:** Runtime SRT/user-data descriptors are not bound when a PS5 compute shader is merely registered; NVIDIA fast-first compute (`a700b273`) solved cold stalls safely instead.
- **Retry Condition:** Only viable if shaders become SRT-independent (full BDA + `VK_EXT_shader_object` rewrite).

### [HOST-MEM] `KYTY_PERF_DIRECT_RANGES=0` Global Default & `KYTY_WAVE32_COMPUTE` Default ON - `OPT-IN / REVERTED`
- **Source / Commits:** `9fda432f` (defaulted `DIRECT_RANGES=0`) -> `b9048d4f` (restored `DIRECT_RANGES=1`); `731e230f` (restored `KYTY_WAVE32_COMPUTE` default OFF in C++, opt-in via Launcher)
- **Functions & Files:** `bufferCache.cpp` (`0x2010000000-0x2015E00000`), `SpirvEmitter.cpp`
- **All References Checked:** `InDirectRange`, `ActivateDirect`, `envDefaults.h`, `mainDialog.cpp`.
- **Build / Cache Impact:** Toggling `KYTY_WAVE32_COMPUTE` uses its own shader cache key.
- **Result (`kyty-20261202-214447.log` -> `220352.log`):** `DIRECT_RANGES=0` fixed white exposure flashes in some scenes but triggered ~100 MB/s readback stalls in the 4,200-draw inn; `DIRECT_RANGES=1` kept 1st-visit inn smooth.
- **Root Cause:** 72% of Ghost of Yotei write faults hit the 94 MiB SRT ring.
- **Retry Condition:** Keep `DIRECT_RANGES=1` with `SCHEDULER_POP_NO_WAIT=0`; keep `WAVE32_COMPUTE` opt-in via Launcher.

### [BUILD / BENCH] ThinLTO Stale Cache Crash (`lto_cache`) & Windowed PresentMon DLSS-FG Skew - `CRITICAL GOTCHA`
- **Source / Commits:** Diagnosed in `kyty-20261205-144123.log` (`c_a74b0fa28ff4b792`) & `SESSION_HANDOFF.md`
- **Functions & Files:** `graphicContext.h`, `hardwareContext.h`, `pm4.h`, `bindlessTable.h`, `pipelineCache.h`, `descriptors.cpp:6060` (`RunCommitPacket`)
- **All References Checked:** `_Build\windows\lto_cache` and `_Build\windows\CMakeFiles\kyty_emulator.dir`.
- **Build / Cache Impact:** Modifying struct layouts in core headers while `_Build\windows\lto_cache` holds stale ThinLTO objects causes `0xC0000005` crashes inside `RunCommitPacket`.
- **Result:** Deleting both `CMakeFiles\kyty_emulator.dir` AND `lto_cache` fixed the crash immediately. Windowed PresentMon with DLSS FG inflates `MsBetweenPresents` via DWM (always benchmark fullscreen).
- **Root Cause:** Incremental ThinLTO cache does not always invalidate ABI offset shifts across all translation units.
- **Retry Condition:** Always wipe both `CMakeFiles\kyty_emulator.dir` and `lto_cache` after any core header struct edit.
### [WAVE32] Opt-In Own-Bits Scalarized `SubgroupOrU32` IR Pass (`KYTY_WAVE32_OWN_BITS=1`) - `REVERTED`
- **Source / Commits:** Applied `2315df8c` (modeled on `gamingwithhomie/larp` `own_bits.rs` & `iceboerg00/larp-amd` `2c939d16`) | Reverted `bab2a29c`
- **Functions & Files:** `AnalyzeWave32OwnBits` (`src/graphics/shader/recompiler/ir/passes/Wave32OwnBits.h/.cpp`), `ShaderRecompiler.cpp`, `ShaderInfoCollection.cpp`, `SpirvEmitter.cpp`, `spirvEmitterFlow.cpp`, `ShaderIR.h`, `src/common/shaderEnv.h`, `tests/Wave32OwnBitsTests.cpp`
- **All References Checked:** `SubgroupOrU32`, `WAVE64_PAIR`, `WavePairPlanned`, `EliminateReadLane`, `EmitReadFirstLane`, `lane_count`, `Common::ShaderEnv::Names[]`. 12/12 CTest passed (including 5/5 `wave32_own_bits` unit tests).
- **Build / Cache Impact:** Registered in `src/common/shaderEnv.h` (separate cache key; triggered cold precompile of 21,912 jobs). Required clean ThinLTO relink (`CMakeFiles\kyty_emulator.dir` + `lto_cache`) on apply and revert.
- **Result (`kyty-ab-ownbits-0.log` vs `kyty-ab-ownbits-1.log`):**
  - `=0`: `5,880` app frames / `9,262` presented, `0` errors, `110` >100 ms stalls (`1.87%`).
  - `=1`: `6,840` app frames / `10,945` presented, `0` errors, `165` >100 ms stalls (`2.41%`, cold precompile), **`0` `WAVE32_OWN_BITS` matches** across all `4,832` compute + `8,611` graphics stages.
- **Root Cause:** In KytyPS5, 64-thread compute shaders >= 2048 words (including tiled light/cull shaders) are already matched by `WavePairPlanned` (`WAVE64_PAIR ... paired barrier (rule)`), which passes `rewrite_reductions = false` to `EliminateReadLane` (`ShaderRecompiler.cpp:891`) so `SubgroupOrU32` is never synthesized for them; on non-paired shaders, the game's RDNA2 scalarized light loops did not lower to a 32-bit `SubgroupOrU32` DPP reduction.
- **Retry Condition:** Only retry after dumping/inspecting the IR of actual `WAVE64_PAIR` lighting compute shaders and running own-bits recognition before `WavePairPlanned` disables `rewrite_reductions` (without polluting `shaderEnv.h` on `=0`).
### [MEMORY / READS] FastVerifyLoggedReads Fast/Slow Split + Intra-Call Page Cache + Lazy OrdinaryReadSession + PageManager Atomic Counter - REVERTED
- **Source / Commits:** Applied a6aa878 | Reverted to fb8576e (stable-2026-12-11-v12)
- **Functions & Files:** src/kernel/memory.cpp (FastVerifyLoggedReads, FastVerifyLoggedReadsSlow), src/graphics/shader/recompiler/ir/passes/ResourceMaterialization.cpp (ReadsUnchangedFast), src/graphics/host_gpu/pageManager.cpp (ImageReadArmed, ImageReadArmedInRange, ImageReadBypass, UpdateImageRead)
- **All References Checked:** Full unit test suite (page_manager_tests, memory_tracker_tests, it_array_tests, gpu_pipeline_tests) passed; fresh PGO-v8 (yotei-zm-perf-v8.profdata, 0 PGO hash mismatches) built and verified.
- **Result (kyty-20261211-210408.log [v12] vs kyty-20261211-213655.log [Step 1 + PGO-v8], matched 3,000-4,000 draw bin):**
  - Fresh PGO-v8 improved nearly every other hot bucket per call: commit -34.4% (281 -> 184 ns), draw_ind -13.8%, 
ebind_img -9.1%, 
efresh_img -7.2%, ind_view -7.0%, indless -5.6%, disp_op -5.0%, draw_op -4.0%, prep_today -2.7%, 
ebind_buf -1.6%.
  - However, 
eads (the edited target) **regressed +14.7% per call** (650 -> 746 ns/call, +0.84 ms/frame, 4.24 -> 5.08 ms), cancelling out the PGO-v8 gains (66.97 -> 67.32 ms matched).
- **Root Cause:** Out-of-line __declspec(noinline) FastVerifyLoggedReadsSlow call overhead + extra branch/state (last_fv_page/last_fv_ptr) and reordered checks inside the hot inner loop hurt branch prediction / icache / register allocation compared to 12's unified FastVerifyLoggedReads.
- **Retry Condition:** Do not split FastVerifyLoggedReads or add intra-call page-cache branches without VTune assembly-level branch-miss / retired-instruction verification showing net cycle reduction.

### [BUFFER CACHE] Skip SynchronizeBuffer When m_gpu_modified_ranges.Contains(vaddr, size) - REVERTED
- **Source / Commits:** Applied 67910553 | Reverted to 39a2f9fa (12 code)
- **Functions & Files:** src/graphics/host_gpu/renderer/cache/bufferCache.cpp (ObtainBufferPath)
- **Result (kyty-20261211-215912.log):** Matched 3,000-4,000 draw bin mean 66.11 ms vs 66.97 ms (mostly from PGO-v8: commit -26.7%, disp_op -9.8%, 
ebind_buf -5.5%, prep_today -5.4%), sync_buf did NOT drop (2.25 -> 2.41 ms), AND **caused vertex/geometry visual glitches/explosions** during gameplay.
- **Root Cause:** Skipping SynchronizeBuffer bypassed CommitUploadBatch(BatchCommit::Sync) and ForEachUploadRange ordering invariants for written ranges overlapping or racing with batched uploads/buffer state transitions.
- **Retry Condition:** Do not bypass SynchronizeBuffer on m_gpu_modified_ranges.Contains without preserving CommitUploadBatch and proving zero ValidateGpuDirtyPages/aliasing edge cases.
### Step 3 (`96b0b97a`): Sparse pre-packed `NullShareEntry` in `ApplyNullFormattedShare` — KEPT (2026-12-13)
- **Evidence:** Hardware-sampled VTune Hotspots (`vtune_v12_pgo8_hw`, `10.12s` on `v12 + PGO-v8`) showed `ApplyNullFormattedShare` inside `PipelineCache::AdoptResolvedPrograms` burning `~0.14s` self time (`CPI 37.0` at `0x14115697b`) scanning dense zero-filled `null_share_kinds` vectors and loading `r.specialization.buffers[i]` on cross-core L3 misses.
- **Change:** Replaced dense `std::vector<uint8_t> null_share_kinds` with sparse `std::vector<NullShareEntry>` (`{index, kind, packed}`) so non-formatted shaders stay empty (0 allocs/copies/L3 misses) and `kind == 2` live entries compare `fast[i] == e.packed` without touching `r.specialization.buffers`.
- **Result (`kyty-20261213-154104.log`, 3,600 app frames):** `GpuPipelineTests` passed; user confirmed smooth heavy-area gameplay, higher heavy-area FPS, and zero visual glitches.

### Step 4 (`6e50ed5a`) + PGO-v9 (`yotei-zm-perf-v9.profdata`): Pre-extract & sort non-zero `srt_gpu_word_addrs` on Resolve Helper -- KEPT (2026-12-13)
- **Evidence:** Hardware-sampled VTune Hotspots (`vtune_v12_pgo8_hw`) showed `0x14107777c` burning `0.110s` (`27%` of all `RebindBuffers`) on one instruction loading `snapshot.flattened_srt[word.hi]/[word.slot]` across cores, skipping `address == 0`, and re-sorting `m_gpu_word_addresses` on `Thread_GpuExecute` -- duplicating work already done in `PeekStageBuffers`.
- **Change:** Added `std::vector<std::pair<uint64_t, uint32_t>> srt_gpu_word_addrs` to `ResourceSnapshot.h`, populated and sorted once in `ResourceMaterialization.cpp` right after `RefreshFlatBuffer` (L1-hot on Resolve Helper). Both `PeekStageBuffers` and `RebindBuffers` in `descriptors.cpp` stream directly through `snapshot.srt_gpu_word_addrs` (zero `flattened_srt` L3 misses, zero per-word zero/bounds checks, zero `std::sort` on `Thread_GpuExecute`).
- **Build & Profile:** Fresh **PGO-v9** (`yotei-zm-perf-v9.profdata`, `17,402` functions, `136.2B` total counts) built cleanly with **0** PGO hash-mismatch warnings (`kyty_emulator.exe` `38,149,632 B`); `GpuPipelineTests: all tests passed`.
- **Clean Gameplay Result (`kyty-20261213-161515.log`, 2,880 app frames / 4,250 DLSS-FG presented):** Zero crashes/errors, `DCC_GPU_CHECK fallback=0/0/0/0/0/0`, `append_range copy_failed=0`, `>100 ms` frames dropped to **18** (vs 33 on `155016`).
- **Camera-Independent Per-Shader A/B (`shader_bench_v13_6e50ed5a_pgo9.csv` vs `shader_bench_phase6_s12_fixed.csv`, 1,915 matched shaders, 99.0% coverage):**
  - `RebindBuf`: `22,110.72 -> 19,175.10 ms` (**-13.3%**)
  - `Commit`: `3,478.46 -> 2,490.02 ms` (**-28.4%**)
  - `FindBuf`: `4,990.49 -> 4,632.23 ms` (**-7.2%**)
  - `GPU comm/wait`: `13,733.53 -> 11,129.06 ms` (**-19.0%**)
  - `CPU-only`: `95,340.56 -> 93,005.49 ms` (**-2.4%**), `Total (avg)`: **-2.2%**, `Total (p50)`: **-1.1%**.
- **Traced `SLOW_FRAME` Matched 3,000-4,000 Draws (`kyty-20261213-161841.log` [N=557, avgDraws=3,635, with SHADER_BENCH] vs `v12` `kyty-20261211-210408.log` [N=323, avgDraws=3,207]):**
  - Mean `66.58 ms` vs `66.97 ms` (**-0.39 ms** even with `SHADER_BENCH` + 428 more draws/frame); per-call wins across `commit` (`-34.2%`), `refresh_img` (`-36.5%`), `bindless` (`-19.3%`), `draw_ind` (`-13.0%`), `find_view` (`-12.9%`), `rebind_img` (`-10.1%`), `prep_today` (`-8.8%`), `draw_op` (`-7.3%`), `reads` (`-7.1%`), `find_buf` (`-5.2%`).

### Step 0 Verified Clean Baseline & Same-Process A/B Harness (`2f381e91`) -- KEPT (2026-12-15)
- **Commits:** `d88651ce` (`KYTY_LIVE_FILE` + always-on `VK_EXT_device_fault`), `c71b35c6` (launcher `Skip Sony intro`), `2f381e91` (`pad` override in `liveControl` + `scripts/bench_ab.py` + `scripts/launch_bench.ps1`).
- **Methodology Correction (DO NOT REPEAT):** An earlier 1-shot `nvidia-smi` poll run 10 seconds *after* PresentMon exited reported `6%` GPU utilization, falsely suggesting the RTX 5070 was 94% idle. `scripts/bench_ab.py` now polls `nvidia-smi` continuously at 2 Hz *during* every measurement window.
- **Verified Clean Baseline (`2f381e91`, 1080p, RTGI off, DLSS FG off, `--vblank-frequency 120`, zero trace flags):**
  - **Standing (`3 x 8.0s`, `step0_standing.txt`):** `16.62 FPS` (`60.15 ms`, `p50=59.18`, `p95=68.34`, `p99=77.50`, `cpu=46.37 ms`), **live GPU `65.0%` (`95.0 W`, `9.68 GiB` VRAM)**, range `[16.12, 17.25]`.
  - **Camera spin (`3 x 8.0s`, `step0_spin.txt`, scripted `pad` pan):** `16.04 FPS` (`62.34 ms`, `p50=61.63`, `p95=74.84`, `p99=85.00`, `cpu=47.26 ms`), **live GPU `62.5%` (`95.4 W`, `9.67 GiB` VRAM)**, range `[15.25, 16.62]`.
- **Conclusion:** Real GPU busy time is `~39.1 ms/frame` (`65%` of `60.15 ms`, matching PresentMon `GPUBusy=40.68 ms`) while drawing only `95 W` of `250 W` TDP. Reordered Step 1 to audit and eliminate CPU-GPU serialization / submit-fence-download-barrier GPU bubbles first before pure CPU micro-opts.

### Step 1A (`ba3889ee`): Batched `IssueEagerReadbacks` (`eager_batch`) -- REVERTED (2026-12-15)
- **Files & Functions:** `src/graphics/host_gpu/renderer/cache/bufferCache.cpp` (`IssueEagerReadbacks`).
- **Hypothesis:** `GPUTIME_TOP` showed `buf_dl` = `1.91 ms/frame` (`229` calls/frame) and `SLOW_FRAME` showed `download=3.90 ms`; collapsing per-hot-entry barriers/copies into 1 batched barrier + grouped `copyBuffer` + 1 publish op should cut barrier overhead.
- **Same-Process A/B (`ab_step1a_eager_batch.txt`, standing `3 x 8.0s`, `LIVE_SET ok=1`):** `A(0)=17.79 FPS` (`A1=16.62` startup hitch, steady `A2=18.75, A3=18.00`, `cpu=41.98 ms`) vs `B(1)=18.46 FPS` (`B1=18.87, B2=18.37, B3=18.12`, `cpu=42.01 ms`), GPU `63.5% -> 66.5%`, **STRICT GATE (`every B > every A`): FAIL**.
- **Root Cause:** `IssueEagerReadbacks` runs once per frame (`TickFrame`), and while `B` nudged GPU util +3% and `p99` -4.4 ms, steady-state CPU/FPS was flat within noise. Reverted to keep `bufferCache.cpp` lean.

### Step 1B (`ba3889ee` -> promoted default=1): Live-Switchable `perf_async_caller_dl` (`KYTY_PERF_ASYNC_CALLER_DL=1`) -- KEPT (2026-12-15)
- **Files & Functions:** `src/graphics/host_gpu/renderer/cache/bufferCache.cpp` (`ReadMemory` -> `DownloadBufferMemory<true>` + defer `copy_tick` off GPU thread).
- **Evidence:** `KYTY_TRACE_SYNC_TIMELINE=1` showed `gpu_wait[copy]=220-390 ms` per 5 s (`2.5-4.4 ms/frame`, `fault_game=165-292 ms`) blocking `Thread_GpuExecute` on `open_flush`.
- **Same-Process A/B (`ab_step1b_async_caller_dl.txt`, standing `3 x 8.0s`, `LIVE_SET ok=1`):** `A(0)=18.58 FPS (53.81 ms, p50=53.10 ms)` vs **`B(1)=19.25 FPS (51.95 ms, p50=51.13 ms)`** -> **`+0.67 FPS (+3.59%, -1.86 ms/frame, p50 -1.97 ms)`**, GPU `66.7% -> 67.4%` (`95.1 -> 97.1 W`), **STRICT GATE (`every B > every A`): PASS** (`B: 19.12, 19.50, 19.12` vs `A: 18.25, 18.87, 18.62`).
- **Camera-Spin Verification (`ab_step1b_spin.txt`, `2 x 6.0s`):** `16.50 -> 17.50 FPS` (`+1.00 FPS / +6.06%`, `-3.46 ms/frame`, GPU `63.1% -> 67.7%`). Zero errors in `bench_live.log`, user confirmed visually clean. Promoted default to `1`.

### Step 2A (`9ccb8b64`, reverted): `adopt_merge` (`ReadLog::Compact` + hot-page verify cache) -- REVERTED (2026-12-15)
- **Files & Functions:** `ResourceMaterialization.{h,cpp}` (`ReadLog::Compact`), `pipelineCache.cpp` (`ResolveComputeProgram`/`ResolveGraphicsPrograms`), `kernel/memory.cpp` (`FastVerifyLoggedReads`).
- **Hypothesis:** `KYTY_TRACE_SLOW_ADOPT=1` showed `adopt` = `5.46 ms/frame` (`19.8 entries/call`, `15.8 runs/call`, `sorted_runs/call=10.71`, `pages/call=2.92`). Compacting `ReadLog` on worker threads (sort + merge same-page adjacent/overlapping runs) + 1-register `hot_page` cache in `FastVerifyLoggedReads` should cut run count by ~32% and skip `t_fv_cache` lookups on ~73% of runs.
- **Same-Process A/B (`ab_step2a_adopt_merge.txt`, standing `3 x 5.0s`, `LIVE_SET ok=1`):** `A(0)=19.87 FPS (50.34 ms, p50=49.49 ms, cpu=40.13 ms, GPU=67.0% 99.6W)` vs `B(1)=19.73 FPS (50.68 ms, p50=50.47 ms, cpu=41.55 ms, GPU=68.4% 99.7W)` -> **`-0.13 FPS (-0.67%, +0.34 ms/frame, p50 +0.98 ms, cpu +1.42 ms)`**, **STRICT GATE (`every B > every A`): FAIL**.
- **Camera-Spin (`ab_step2a_adopt_merge_spin.txt`, `3 x 5.0s`, `--spin`):** `A(0)=16.93 FPS` (A1 had 252 ms streaming spike) vs `B(1)=17.60 FPS` (`A2=18.00 > B2=17.40`), **STRICT GATE: FAIL**.
- **Root Cause:** Worker-thread `ReadLog::Compact()` added ~7,500 sort+byte-copy passes/frame competing for L3/memory bandwidth, while `FastVerifyLoggedReads` already hits `t_fv_cache` in L1 (~1 cycle) on small 16–32B chunks; net result was `+0.98 ms p50` slower on standing. Reverted cleanly.


### Step 2B (`07f97583`): `perf_ow_fast_walk` + `WideWriteMemo` (Single-region `ForEachUploadRange`, `SetRangeChanged`, 3-64 region `WideWriteMemo`) — **PASS (KEPT, default=1)**
- **Touched:** `src/common/bitArray.h` (`SetRangeChanged`), `src/graphics/host_gpu/regionManager.h` (`MarkGpuDirtyAfterCpuClean`), `src/graphics/host_gpu/memoryTracker.h` (`ForEachUploadRange`), `src/graphics/host_gpu/renderer/cache/bufferCache.cpp` (`WideWriteMemo`).
- **Per-Shader A/B (Heavy+Light Walk, 1,058 matched shaders, 12s/12s, `ab_step2b_shader.txt`):**
  - `sync_buf_avg_us`: `441.70 -> 343.44 ms` (`-98.26 ms`, **`-22.25%`**)
  - `protect_avg_us`: `526.10 -> 398.99 ms` (`-127.11 ms`, **`-24.16%`**)
  - `rebind_buf_avg_us`: `1501.16 -> 1397.67 ms` (`-103.49 ms`, **`-6.89%`**)
  - Weighted `p50_us`: `5601.93 -> 5460.52 ms` (`-141.41 ms`, **`-2.52%`**); `cpu_only_avg_us`: `7337.74 -> 6610.64 ms` (**`-9.91%`**).
- **Per-Shader A/B (Standing Still, 751 matched shaders, 6s/6s, `ab_step2b_shader_still.txt`):**
  - Weighted `p50_us`: `3408.35 -> 3230.54 ms` (`-177.81 ms`, **`-5.22%`**); `avg_us`: `3919.57 -> 3820.14 ms` (`-99.43 ms`, **`-2.54%`**).
- **Spin A/B (`ab_step2b_ow_fast_walk_spin.txt`, 3x5s):** `A(0)=20.53 FPS (48.70ms, cpu=39.32ms)` vs `B(1)=20.93 FPS (47.77ms, cpu=38.64ms)` -> **`+0.40 FPS (+1.95%, -0.93 ms/frame)`**. Visually clean, `0` log errors.

### Step 3A — `perf_bda_dirty_filter` (BDA Region Pass Dirty-Page Subrange Filter) — **PASS (KEPT, default=1)**
- **Commit:** `b6594b50` (promoted default=1 in next commit)
- **Files:** `src/graphics/host_gpu/memoryTracker.h` (`ForEachCpuDirtySubrange`), `src/graphics/host_gpu/renderer/cache/bufferCache.cpp` (`SynchronizeBuffersInRange` dirty-run filter + `O(log N)` clean-gap jump), `src/common/shaderBench.cpp` & `scripts/bench_ab.py` (split `prep_avg_us` into `prep_today_avg_us`, `bindless_avg_us`, `bda_avg_us`)
- **What it does:** Instead of walking every cached buffer in a dirty 4 MiB region and locking `RegionManager` once per buffer, queries exact CPU-dirty page runs once per region and jumps over clean buffers in `O(log N)`, calling `SynchronizeBuffer` at most once per overlapping buffer.
- **Verified A/B Results (`perf_bda_dirty_filter=0` vs `1`):**
  - Heavy+Light Walk Per-Shader A/B (1,136 matched shaders, 10s/10s): `bda` `328.80 -> 263.49 ms` (`-19.86%`), `sync_buf` `-7.29%`, `rebind_buf` `-5.88%`, `avg_us` `-7.61%`, `p50_us` `-3.94%`.
  - Camera-Locked Standing Per-Shader A/B (825 matched shaders, 6s/6s): `bda` `-4.72%`, `sync_buf` `-7.38%`, `protect` `-5.36%`, `rebind_buf` `-4.93%`, `avg_us` `4154.74 -> 3936.09 ms` (`-5.26%`), `p50_us` `3598.14 -> 3464.80 ms` (`-3.71%`).
  - Controlled 3×5s Spin FPS A/B: `A(0)=15.67 FPS (63.83ms, cpu=51.18ms, GPU=62.5%)` -> `B(1)=16.07 FPS (62.24ms, cpu=49.76ms, GPU=64.1%)` -> **`+0.40 FPS (+2.55%, -1.59 ms/frame)`**.
  - Visually clean, `0` log errors (`ErrorDeviceLost|FATAL_FRAMES|FAULT_PAGE|BINDLESS_TABLE_REFUSED`), `gpu_pipeline_tests` passed.

### Step 3B — `perf_bindless_clean_epoch` (MemoryTracker Clean-Epoch Skip in `PrepareBindlessTable`) — **FAIL (REVERTED)**
- **Commit:** `136d5833` (reverted cleanly)
- **Result:** Controlled 3×5s spin FPS A/B: `A(0)=20.00 FPS (cpu=41.38ms)` vs `B(1)=19.60 FPS (cpu=43.05ms)` (`-0.40 FPS`); per-shader `bindless` `240.31 -> 250.87 ms` (`+4.40%`).
- **Root Cause / DO-NOT-RETRY:** Ghost of Yotei's bindless descriptor tables live in guest memory regions that are either untracked by `BufferCache::m_memory_tracker` or constantly CPU-dirty, so `TryCleanRegionEpochSums` rarely hits and adds check overhead without skipping `CompareBacking`.

### Step 3C — `perf_bda_write_memo` (Shared WriteMemo on `ObtainBdaRangePath`) — **FAIL / FLAT (REVERTED)**
- **Commit:** `136d5833` (reverted cleanly)
- **Result:** Controlled 3×5s spin FPS A/B: `A(0)=19.60 FPS (cpu=42.83ms)` vs `B(1)=19.53 FPS (cpu=42.84ms)` (`-0.07 FPS`, flat).
- **Root Cause / DO-NOT-RETRY:** Written BDA ranges are too infrequent relative to `ObtainBuffer(is_written=true)` to move frame time; reverted to keep hot path lean.

### Step 4A — `perf_memo_revalidate` (In-Place CPU-Epoch Revalidation + 4x Larger Obtain/Write Memo Tables) — **FAIL / FLAT (REVERTED)**
- **Commit:** `050c9998` (reverted cleanly)
- **What it tried:** Expanded `g_obtain_memo` and `g_write_memo` from 4,096 sets (16K entries, ~2.2 MiB) to 16,384 sets (64K entries, ~8.7 MiB) and added in-place `IsRegionCpuModified` revalidation on 4 MiB `cpu_epoch` mismatches in `ObtainMemoFind`, `WriteMemoFind`, `WideWriteMemoFind`, and `ObtainBdaRangePath`.
- **Same-Process A/B (`ab_step4a_spin.txt`, 3x5s `--spin`, `LIVE_SET ok=1`):** `A(0)=17.47 FPS (57.25ms, cpu=46.29ms, GPU=67.3% 98.7W)` vs `B(1)=17.33 FPS (57.69ms, cpu=46.26ms, GPU=67.3% 98.9W)` -> **`-0.13 FPS (-0.76%, +0.44 ms/frame)`**, STRICT GATE: **FAIL**.
- **Per-Shader A/B (`ab_step4a_shader.txt`, 1,063 matched shaders, 6s/6s):** `rebind_buf` `822.50 -> 852.21 ms` (`+3.61%`), `avg_us` `+17.31%`.
- **Root Cause / DO-NOT-RETRY:** 4x larger memo tables (~8.7 MiB) thrash L2/L3 cache while most `range` misses are genuinely transient ring-buffer addresses; `IsRegionCpuModified` takes `RegionManager::lock` (`shared_lock`) and double-checks ranges that are genuinely CPU-dirty.

### PGO-v10 Refresh (`ea4bcfb8` + `yotei-zm-perf-v10.profdata`, 0 hash mismatches) — **PASS (KEPT)**
- **Profile:** `yotei-zm-perf-v10.profdata` (`7,081,152` bytes, merged from clean 2-min in-game run `yotei_v10_7468.profraw`), `0` PGO hash-mismatch warnings (down from 53+ across `bufferCache.cpp` and `pipelineCache.cpp`), `gpu_pipeline_tests` passed, `0` log errors.
- **Verified Clean Benchmark vs Step 0 (`2f381e91`):**
  - **Standing (`3 x 8.0s`, `pgo_v10_standing.txt`):** `16.62 -> 21.42 FPS` (**`+4.80 FPS, +28.9%`**), `60.15 -> 46.69 ms` (`-13.46 ms`), `p50 59.18 -> 45.73 ms`, `cpu 46.37 -> 37.28 ms` (`-9.09 ms`), `GPU 65.0% -> 76.7%` (`95.0 -> 107.7 W`), range `[21.25, 21.50]`.
  - **Camera Spin (`3 x 8.0s`, `pgo_v10_spin.txt`):** `16.04 -> 18.33 FPS` (**`+2.29 FPS, +14.3%`**), `62.34 -> 54.55 ms` (`-7.79 ms`), `p50 61.63 -> 53.12 ms`, `cpu 47.26 -> 43.41 ms` (`-3.85 ms`), `GPU 62.5% -> 71.2%` (`95.4 -> 103.1 W`), range `[17.87, 18.75]`.

### Step 4B — `perf_slice_prefetch_coalesce` (Gate `PrefetchEagerReadbacks` Behind `ShouldFlushForSlice`) — **FAIL (REVERTED)**
- **Commit:** `d3c7c7e7` (reverted cleanly)
- **What it tried:** Stopped `CommandProcessor::BufferFlushForSlice` from running `PrefetchEagerReadbacks()` and forcing an uncoalesced `Flush(site)` on busy slices (`!ShouldFlushForSlice()`).
- **Same-Process A/B (`LIVE_SET ok=1`):**
  - Standing (`3x5s`, `ab_step4b_standing.txt`): `A(0)=16.73 FPS (59.76ms, p50=56.72ms, cpu=47.33ms)` vs `B(1)=16.40 FPS (60.98ms, p50=60.53ms, cpu=48.47ms)` -> **`-0.33 FPS (-1.99%, +1.21 ms/frame)`**, STRICT GATE: **FAIL**.
  - Spin (`3x5s`, `ab_step4b_spin.txt`): `A(0)=18.13 FPS (55.15ms, cpu=43.56ms)` vs `B(1)=18.13 FPS (55.15ms, cpu=44.86ms)` -> **`+0.00 FPS (cpu +1.30 ms)`**, STRICT GATE: **FAIL**.
- **Root Cause / DO-NOT-RETRY:** Eager readback prefetches at slice boundaries are what keep `fault_game` at `0.0 ms`; deferring them trades slice submits for later synchronous `buf_rb` waits (`cpu +1.14..1.30 ms`).

### Step 5A — `perf_region_buf_proof` (Local 4 MiB Region Buffer-Registry Epoch Proof) — **PASS (KEPT, default=1, 2026-12-16)**
- **Commits:** `c236a1c1` (initial default=0 implementation) -> promoted default=1.
- **Files:** `src/graphics/host_gpu/renderer/cache/bufferCache.h` (`BufferPeek`, `PlanBuffer`, region-epoch helpers), `src/graphics/host_gpu/renderer/cache/bufferCache.cpp` (`RegionBufProofOn`, `CaptureBufferRegionEpochs`, `BufferRegionEpochsMatch`, `PeekBuffer`, `PeekProofFail`), `src/graphics/host_gpu/renderer/pipeline/descriptors.cpp` (`ResolveRecord::BufferSource`, `BuildBufferSources`, `BufferSourceHolds`, `PeekStageBuffers`, `FindBuffers`).
- **What it does:** On global `g_buffer_registry_epoch` mismatch in `PeekProofFail` (for `BufferPeek::Ready` only; `Direct` stays on global epoch + `g_direct_generation`), `BufferSourceHolds`, and `FindBuffers`, falls back to checking Kyty's existing per-4 MiB-region `g_buffer_region_epochs` (already bumped by `ChangeRegister`) so unrelated buffer creates/deletes stop invalidating untouched buffer proofs.
- **Stage 1 Verification (`step5a_stage1.log`, `KYTY_CHECK_PLAN_BUFFERS=2`, `KYTY_CHECK_PEEK_FAULT=500`):** `1,048,576` compared, `bad=0`, `race=0`, `fault[injected|detected]=2097|2097`; `plan_source_check compared=730,274 bad=0`; `gpu_pipeline_tests.exe` passed.
- **Stage 2 Same-Process A/B (`perf_region_buf_proof=0` vs `1`, 3×8.0s, clean non-dirty build `c236a1c`):**
  - **Spin (`step5a_ab_spin_user.txt`, dense village):** `A(0)=18.38 FPS (54.42 ms, p50=53.76, p95=63.67, p99=75.01, cpu=42.70 ms, GPU=68.6% 99.9W)` vs **`B(1)=19.71 FPS (50.74 ms, p50=50.14, p95=59.28, p99=70.27, cpu=39.55 ms, GPU=71.4% 102.6W)`** -> **`+1.33 FPS (+7.26%, -3.68 ms/frame, cpu -3.15 ms/frame)`**, **STRICT GATE (`every B > every A`): PASS** (`B: 19.37, 19.87, 19.87` vs `A: 18.50, 18.25, 18.37`).
  - **Settled Standing (`step5a_ab_standing_settled.txt`):** `A(0)=19.62 FPS (50.96 ms, cpu=40.08 ms, GPU=68.9%)` vs **`B(1)=20.42 FPS (48.98 ms, cpu=38.99 ms, GPU=71.8%)`** -> **`+0.79 FPS (+4.03%, -1.98 ms/frame)`**.
  - Visually clean, `0` errors.
- **Critical Build Gotcha Discovered:** `pipelineCache.cpp:2195` disables the 3.28 GB Vulkan pipeline cache and 1.22 GB `.reuse` cache if `KYTY_GIT_HASH` ends with `-dirty` (causing `< 1 FPS` and black silhouettes from live shader recompilation). Always commit locally before Stage 2 benchmarking.

### Step 5B — `perf_write_subrange_memo` (16-Entry L1 Written Sub-Slice Parent-Range Cache) — **FAIL / FLAT (REVERTED, 2026-12-16)**
- **Commit:** `c1bf4b32` (reverted cleanly to `93fe1e5e`).
- **What it tried:** Added a 16-entry (~1 KiB, L1-resident) strict-containment parent-range cache (`[vaddr, vaddr+size) ⊆ [start, end)`) on `WriteMemoFind` `range` misses (`reason == 0`) with unchanged `buf`/`cpu`/`gpu` region epochs, avoiding `SynchronizeBuffer` + `GpuDirtyAdd` while preserving `NoteObtainedWriteRepeat` tick safety.
- **Same-Process A/B (`perf_write_subrange_memo=0` vs `1`, 3×8.0s, settled village):**
  - **Spin (`step5b_ab_spin_live.txt`):** `A(0)=17.79 FPS (56.21 ms, p50=55.60, cpu=44.55 ms)` vs `B(1)=17.83 FPS (56.07 ms, p50=54.92, cpu=43.65 ms)` -> **`+0.04 FPS (+0.23%, -0.13 ms/frame)`**, **STRICT GATE: FAIL**.
  - **Standing (`step5b_ab_standing_live.txt`):** Steady windows `A2=19.50, A3=20.00` vs `B1=19.87, B2=19.75, B3=19.87` (`A1` had a `451.7 ms` streaming spike) -> flat within noise (`p50 50.41 -> 49.86 ms`), **STRICT GATE: FAIL**.
- **Root Cause / DO-NOT-RETRY:** The `68.4%` `WriteMemo` `range` misses in *Ghost of Yōtei* are sliding/disjoint ring-buffer offsets rather than strict sub-ranges of earlier larger writes, so a strict-containment sub-range cache rarely hits enough to move frame time. Reverted cleanly to keep `ObtainBufferPath` lean.

### Step 5C — `perf_prep_today_fast` (SoA `TableSet` Hash/Version Scan, Batched `all_memo` `BindImage`, O(1) Append-Counter Cache) — **FAIL / FLAT (REVERTED, 2026-12-16)**
- **Commit:** `2d7e1218` (reverted cleanly to `07f659a5`).
- **What it tried:** Replaced `TableSetList` pointer chasing with contiguous SoA `hashes[]`/`versions[]` vectors, hoisted `BindImage` / deferred `table_exact.assign` for `all_memo` `TableSet` hits, and cached `ProgramHasAppendCounters` in a 256-entry direct-mapped cache in `RebindBuffers`.
- **Same-Process A/B (`perf_prep_today_fast=0` vs `1`, 3×8.0s, settled village spin, `step5c_ab_spin.txt`):**
  - `A(0)=18.58 FPS (53.81 ms, p50=52.98, cpu=42.47 ms, GPU=68.8% 99.2W)` vs `B(1)=18.58 FPS (53.81 ms, p50=53.02, cpu=42.54 ms, GPU=69.5% 99.3W)` -> **`+0.00 FPS (+0.00%, +0.00 ms/frame)`**, **STRICT GATE: FAIL**.
- **Root Cause / DO-NOT-RETRY:** `TableSetFindHashed` already hits `list[0]` (MRU) on most lookups, and on misses the cost is `TableSetSnapshotHash` + word comparison rather than pointer chasing; `BindImage` and small `program.info.buffers` scans already sit hot in L1. Reverted cleanly to keep `descriptors.cpp` lean.

### Step 5D — `perf_target_repeat_fast` (Shared-Lock Repeat Render-Target Acquisition Fast Path) — **PASS (KEPT, default=1, 2026-12-16)**
- **Commits:** `1fde535e` (initial default=0 implementation with `alias_free_epoch` fix) -> promoted default=1.
- **Files:** `src/graphics/host_gpu/renderer/image/imageInfo.h` (`ImageMetadataInfo::operator==`), `src/graphics/host_gpu/renderer/cache/textureCache.h/.cpp` (`m_meta_epoch`, `BumpMetaEpoch`, `FindRenderTarget` `alias_free_epoch` population, `VerifyRepeatRenderTargets`), `src/graphics/host_gpu/renderer/renderDraw.cpp` (`TargetAcquireMemo`, `AcquireRenderTargets`).
- **All References Checked:** All 6 `m_surface_metas` mutation sites (`FreeImage`, `RegisterColorMeta`, `FindDepthTarget`, `ClearMetaSlices`, `ClearMeta`/`ClearMetaWrite`/`TouchMeta`, `UnmapMemory`) bump `m_meta_epoch`; `VerifyRepeatRenderTargets` holds a read-only `std::shared_lock` with zero `Image` mutations (verifying `registered`, `!depth_id`, `!needs_rebind`, `samples`, `usage`, `IsGpuModified`, `buffer_sync_serial != content_serial`, `!read_armed`, `!IsBufferModified`/`!IsCpuDirty`/`!IsMaybeCpuDirty`, tracking bounds, `lru_touch_tick == m_gc_tick`, alias/shared/owner isolation, `!binding.is_bound` for depth feedback skip, uniform `backing.state` layout/access match, and stencil association); `gpu_pipeline_tests.exe` passed.
- **Same-Process A/B (`perf_target_repeat_fast=0` vs `1`, 3×8.0s + `--shader-bench`, `step5d_ab_standing_village.txt`, clean non-dirty `1fde535e`):**
  - **CPU frame time (GPU-bound night scene, 45 FPS):** `A(0)=14.83 ms` (`14.98, 14.67, 14.85`) -> **`B(1)=14.19 ms` (`14.03, 14.11, 14.44`, `-0.64 ms/f`, `-4.3%`, every B < every A)**.
  - **Camera-independent `--shader-bench` (293 matched shaders):** `Weighted avg_us` **`2246.73 -> 2189.70 ms (-57.02 ms / -2.54%)`**, `p50_us` **`-1.49%`**, `cpu_only` **`-2.46%`**, `bindless` **`-4.08%`**, `prep_today` **`-3.16%`**, `sync_buf` **`-2.08%`**.
  - Visually clean, `0` errors, user-verified in gameplay; clean 3.28 GB Vulkan pipeline cache save on exit.
- **Root Cause:** Eliminating per-target exclusive `m_lock` acquisitions, `m_surface_metas` `std::map` lookups, `AssociateStencil` spatial queries, `FindView` scans, and depth feedback stage scans on unchanged repeat draws both cut `AcquireRenderTargets` time and reduced `m_lock` contention on Resolve Helpers (`bindless`, `prep_today`).

### Step 6A-1 — `perf_image_barrier_opt` (Batched `CommitBindings`/`AcquireRenderTargets` Image Transitions + Stage Narrowing) — **FAIL / FLAT (REVERTED, 2026-12-16)**
- **Commits:** `030fbc98` (batching + stage narrowing), `e77ff175` (pure batching only); reverted cleanly to `fbdd8fe5`.
- **Files:** `image.h/.cpp`, `render.h`, `descriptors.cpp` (`CommitBindings`), `renderDraw.cpp` (`AcquireRenderTargets`).
- **Evidence Tested:** `m01_vulkan.sqlite` showed `1,322` of `1,890` `vkCmdPipelineBarrier2`/frame (`70.0%`) were consecutive back-to-back calls.
- **Same-Process A/B (`perf_image_barrier_opt=0` vs `1`, 3×8.0s + `--shader-bench`, open-world village ~18–20 FPS CPU-bound at `40–44 ms`, `GPU 65–70% / 97–101W`):**
  - **Batching + Stage Narrowing (`030fbc98`, `step6a1_ab.txt` run 1):** `A(0)=20.21 FPS (49.48 ms, cpu 39.98 ms)` vs `B(1)=19.00 FPS (52.63 ms, cpu 43.30 ms)` — **FAIL (`-1.21 FPS`, `-5.98%`)**. Root cause: splitting `eComputeShader` vs `eAllGraphics` / `eEarlyFragmentTests|eLateFragmentTests` caused `stage_covered` misses on cross-domain texture reads and read-only depth sampling, emitting extra `vkCmdPipelineBarrier2` + `EndRendering()` splits.
  - **Pure Batching Only (`e77ff175`, `step6a1_ab.txt` run 2):** `A(0)=17.75 FPS (p50=53.76, cpu 44.25 ms, A2 had 334ms hitch; steady A1/A3=18.25/18.50)` vs `B(1)=18.21 FPS (p50=53.73, cpu 44.12 ms; B1/B2/B3=18.12/18.12/18.37)`, `--shader-bench` (907 shaders) `avg_us +0.50%`, `p50_us -0.20%` — **FLAT (`~0.0%`), STRICT GATE: FAIL**.
- **Root Cause / DO-NOT-RETRY:** NVIDIA's Vulkan command-buffer recorder already merges consecutive `vkCmdPipelineBarrier2` calls internally with negligible CPU overhead, and open-world village FPS is strictly CPU-bound (`44 ms` CPU vs `65%` GPU). Splitting `Image::Transit` destination stages across compute/graphics/depth domains increases barrier + `EndRendering()` count instead of reducing it.

### Step 6C — `perf_weave_batch` (Helper `TableSet` Pre-Lookup via Shared `std::shared_mutex` + Lowered `PlanMargin=16`) — **FAIL / FLAT (REVERTED, 2026-12-16)**
- **Commit:** `36e19b88`; reverted cleanly to `2853d012`.
- **Files:** `render.h`, `descriptors.cpp`, `renderDraw.cpp`, `renderCompute.cpp`, `graphicsRun.cpp`.
- **Evidence Tested:** `M0.2` showed `BindSplit Part 2` (`TableSet` lookup + proof) = `34%` of `PrepareBindingsToday`, `m_plan_set_version` was always `0` on helpers because `TableSets()` was `thread_local`, and `PlanMargin=64` skipped `5.2%` of draws/dispatches.
- **Same-Process A/B (`perf_weave_batch=0` vs `1`, 3×8.0s Standing + `--shader-bench` + 3×8.0s `--spin`, open-world village, clean `36e19b88`):**
  - **Standing (`step6c_ab_standing.txt`):** `A(0)=22.04 FPS (45.37 ms, p50=44.79, cpu=37.24 ms)` vs `B(1)=21.71 FPS (46.07 ms, p50=45.38, cpu=37.09 ms)` — **FAIL (`-0.33 FPS`, `-1.51%`)**.
  - **Camera-independent `--shader-bench` (765 matched shaders):** `Weighted prep_today` dropped **`886.75 -> 751.45 ms (-135.31 ms / -15.26%)`** and `Weighted avg_us` `-3.53%`, `bindless -20.87%`, `rebind_buf -3.38%`, `sync_buf -6.20%`, while `Weighted p50_us` rose `+0.67%` and `bda` rose `+60.85%`.
  - **Spin (`step6c_ab_spin.txt`):** `A(0)=18.46 FPS (54.18 ms, p50=52.16, cpu=42.02 ms)` vs `B(1)=18.54 FPS (53.93 ms, p50=53.21, cpu=43.15 ms)` — **FAIL (`+0.08 FPS / +0.45%`, `p50 +1.05 ms`, `cpu +1.13 ms`)**.
- **Root Cause / DO-NOT-RETRY:** `TableSetFindHashed` on `Thread_GpuExecute` already hits `list[0]` without hashing (`batch3=1`) >90% of the time in ~10 ns. Moving `TableSet` lookup to helpers introduced `std::shared_mutex` (`SRWLock`) cache-line bouncing across 2 helper threads + per-stage `PeekStageImagesResult` vector moves, and lowering `PlanMargin` from `64` to `16` increased helper contention on `BufferCache::TryLockLookupSpin()` right ahead of `Thread_GpuExecute`, offsetting the `-15.26%` `prep_today` reduction.

### Step 6B — `[SPIRV]` `WavePairRule` Exchange Cap (`90:3600`) + Branchless `EmitPairExchange` Dead-Store Drop — **PASS (KEPT, default-ON, `778519fc`, 2026-12-17)**
- **Commit:** `778519fc` (default-ON with `=0` kill-switches `KYTY_PERF_STEP6B_PAIR_MAX_EXCHANGES` and `KYTY_PERF_STEP6B_PAIR_BARRIER_FAST` registered in `src/common/shaderEnv.h`).
- **Files & Functions:** `src/common/shaderEnv.h`, `src/graphics/shader/recompiler/ShaderRecompiler.cpp` (`TranslateProgram` cross-half exchange counter + `decoded.code.size() <= 3600 && exchanges > 90` cap), `src/graphics/shader/recompiler/backend/spirv/spirvEmitterHelpers.cpp` (`EmitPairExchange` branchless dead-store drop when `pair_barrier && guard_depth == 0u`).
- **All References Checked:** `WavePairRule`, `IR::EliminateReadLane` (`!(pair_listed || pair_by_rule)`), `EmitPairExchange` parity-slot protocol (slot `[..., 1]` sequence word is never read by `pair_barrier`; `guard_depth > 0` spin-loop fallback uses the next sequence on the opposite parity slot), and `Common::ShaderEnv::Names[]` cache key gating.
- **Offline RTX 5070 `PIPELINE_STATS` (Branchless `PAIR_BARRIER_FAST`):** Shrunk SASS binary size across every heavy paired compute shader with zero compile blowup: `70e4b6d3c4da3b63` (`-10.7 KB`, `857600 -> 846848`), `e9e71fa1331091b0` (`-4.2 KB`), `d0bbff78032edd55` (`-3.8 KB`), `e10e9cb1b1d29914` (`-2.3 KB`), `2b6417d1a9a30084` (`-2.2 KB`).
- **Live Matched A/B (`778519fc` ON vs `=0` OFF, RTX 5070, `KYTY_TRACE_GPU_TIME=1` + 15s PresentMon):**
  - `373f8dca356439bb` (`words=3260, exch=97, bar=206 -> 0`): **`1.13–1.20 -> 0.58–0.60 ms/f`** standing (`35.3–37.5 -> 18.9 µs/call`, **`-47% to -49%`**), saving **`~0.97 ms/f`** during heavy camera spin (`58 calls/f`).
  - `d0bbff78032edd55` (`bar=169`): **`0.867–0.874 -> 0.822–0.831 ms/f`** standing (`-0.04 ms/f`, `-4.6%`).
  - `0867a684b8afe55f` (`bar=55`): `2.32–2.41 -> 2.27–2.34 ms/f` standing (`-0.05 to -0.11 ms/f`).
  - Total timed GPU `cmds/f` (standing): **`24.13–24.35 -> 23.57 ms/f`** (**`-0.56 to -0.78 ms/f`**).
  - PresentMon 15s capture: ON `18.30 FPS` (`avg 54.65 ms`, `P99 83.47 ms`, `max 99.96 ms`, **`0` spikes >100 ms** even with camera spin) vs OFF `16.95 FPS` (`avg 59.00 ms`, `P99 266.87 ms`, `max 799.48 ms`, `5` spikes >100 ms); standing steady-state Run 3 ON reached `101–103 frames/5s` (`~20.4 FPS`). User confirmed `"visual is clean"`.
- **Dead Ends / DO-NOT-RETRY Audited During Step 6B:**
  - `FormattedInline` on `0867a684b8afe55f`: `>64s` NVIDIA driver compile stall (already in `IndirectLoadFast::Listed()`; format census showed `100%` of `1.02B` waves hit `f71.c4` `87.4%` + `f1.c1` `12.6%`, `table_loads=0`).
  - `PAIR_D243` on `d243813a8f6fd98a`: bit-exact (`twins=164`, `5,781,196,800` words, `differ=0`) and `128 -> 72` regs, but **`+0.08 to +0.11 ms/f` slower live** (`2.36–2.49` vs `2.28–2.38 ms/f`) due to texture-fetch/L2 locality loss.
  - Uncapped `PAIR_MAX_EXCHANGES=64`: unpairing giant shaders (`> 3600` words, `671–1,663 KB` paired SPIR-V like `70e4b6d3`) caused `8–18.5s` driver compiles -> fixed by `words <= 3600` cap.
  - `EmitIfElected` + `OpStore`/`OpLoad` CFG diamonds in `EmitPairExchange`: slowed driver CFG optimization (`14s` on `c1989e05`) and bloated SASS (`+17.7 KB` on `d0bbff78`) -> replaced with branchless dead-store drop.

### [SCHEDULER] [BUFFER CACHE] Execution rewrite evidence audit — HOLD (documentation only)
- **Source / revision** — Reviewed `main` at `89ff7b37` and sibling `02570c4b`. Updated `docs/EXEC_REWRITE_PLAN.md`. No implementation commit, new build, cache change or gameplay A/B.
- **References** — `GuestGpu::ExecutionThread` / `WaitForOperations`, `SpinWait`, `FrameProfile::ComputeDelta`, `DispatchDirect`, `RebindBuffers`, `ObtainBufferPath`, `SynchronizeBuffer`, `CommitBindings`, shader ABI and recorder lifetimes. See the plan for the cross-reference map.
- **Existing evidence** — Matching EXE checksum, LLD map and VTune hardware samples put 0.819911 of 0.941900 s in a PAUSE loop (TID 23904, 4.788480 s CPU). `bench_live.log` / `hotspot_audit.csv`, `sb_audit`, 71 frames, 520,177 calls, 14.20 FPS profiled, 58.98 ms/f render CPU. Direct CS + CS_ASYNC rebind 5.279 ms/f vs commit 0.804 ms/f. Old heap runs were dirty or incomplete. No new visual, fault, tail or memory result.
- **Interpretation and retry** — Waiting and nested timing scopes cannot be budgeted as removable work. Reopen after matched producer/consumer and dispatch censuses isolate a safe, material opportunity beyond current memo hits and required write effects. Apply Workflow 03 by subsystem and keep the legacy fallback.

### [BUFFER CACHE] Phase 0B Step 2 — `perf_bda_lockfree_fallback` Strict Counterbalanced Re-Verification — **FAIL / FROZEN AT `=0` (2026-12-30)**
- **Branch / commits** — `E:\Emulator\KytyPS5-exec-exp` (`exp/exec-rewrite-phase0`, clean `dcc843b3`) vs clean `main` (`89ff7b37`), cache ON, `Render 1080p`, RTX 5070 `2940 MHz` locked, `0` hitches. Archived under `E:\Emulator\KytyPS5-exec-exp\_Build\runs\20261230_223531_*`, `224144_*`, `224218_*`.
- **Strict Gate Results (`presentmon_report.py --strict`):**
  - Isolated `0` vs `1` Warm Pan (`AB`/`BA`, 246f vs 238f): `15.59 -> 15.17 FPS (-2.64%)`, `ExecCPU 53.46 -> 54.74 ms (+1.28 ms)`, `PM p99 88.12 -> 97.16 ms (+9.04 ms)`, `jit95 25.71 -> 33.68 ms (+7.97 ms)` -> **FAIL (p99)**.
  - Isolated All 3 Rounds: `17.08 -> 16.75 FPS (-1.92%)`, `ExecCPU 49.57 -> 50.18 ms (+0.61 ms)`, `PM p99 83.64 -> 92.17 ms (+8.53 ms)` -> **FAIL (p99)**.
  - Clean `main` vs `exp bda=1` Warm Pan: `14.94 -> 15.17 FPS (+1.60%)`, `PM p99 91.84 -> 97.16 ms (+5.32 ms)` -> **FAIL (p99)**.
  - Clean `main` vs `exp bda=1` Cold Pan: `15.29 -> 15.31 FPS (+0.13%)`, `PM p99 91.79 -> 98.80 ms (+7.01 ms)` -> **FAIL (p99)**.
- **Root Cause & Retry Condition:** Source audit confirmed no lost-wakeup bug (`bufferCache.cpp:222,382,405,434,442-449,530-534`) and only minor false sharing (`<= 0.34 ms/f` cap). The `+9 ms` `p99` spike came from 120 Hz (`8.33 ms`) quantization amplifying `SHADER_REUSE_MISS` (`B2`) and `BINDLESS_TABLE layout` (`B3`) events. Even in clean zero-pan Standing (`A1` vs `B1`), `ExecCPU` moved only `41.80 -> 41.08 ms (-0.72 ms)` with flat median (`49.96 -> 50.02 ms`). True ceiling (`~0.2–0.7 ms/f`) is below the `>= 1.0 ms` / `>= 3%` promotion floor. Frozen at `=0` for Phase 0B Step 3 attribution; do not promote.

### [DESCRIPTORS] Target B2 — `perf_rebind_find_fast` (Hoisted Epochs in `FindBuffers`, Inlined Read-Only Storage Binding & Direct-Mapped Patched SRT Upload in `RebindBuffers`) — **FAIL / REVERTED (2027-01-01)**
- **Branch / commit:** `E:\Emulator\KytyPS5-exec-exp` (`exp/exec-rewrite-phase0`, tested on clean non-dirty `ef738606`, reverted cleanly to `b657e310`). Archived under `E:\Emulator\KytyPS5-exec-exp\_Build\runs\20270101_145608_ef738606_targetB2_rebind_find_fast_standing`.
- **Files & Functions:** `src/graphics/host_gpu/renderer/pipeline/descriptors.cpp` (`FindBuffers`, `BufferSourceHoldsFast`, `RangeSourceHoldsFast`, `RebindBuffers`).
- **What it tried:** (1) Hoisted `g_buffer_registry_epoch` and `RangesGeneration()` once per `FindBuffers` call with `memcmp(..., 16)` fast-path; (2) inlined read-only non-census `ObtainBuffer` + `StorageBufferRange` in `RebindBuffers`; (3) for patched SRTs `> 256 B`, mapped `MemoryUsage::Stream` directly (`stream_buf.Map`), copied `snapshot.flattened_srt` once, and patched `bindless_patches`/`m_gpu_word_patches` in-place (skipping `m_bindless_srt.assign()`), using an L1-hot `std::array<uint32_t, 64>` for `<= 256 B`.
- **Strict Counterbalanced A/B (`live_ab_hud.py`, 3×8s Standing, AB/BA/AB, RTX 5070 `2940 MHz` locked, `0` hitches, `gpu_pipeline_tests` passed):**
  - `A (0)`: `18.36 FPS` (`54.46 ms`, `p50=50.62 ms`, `p99=67.11 ms`, `worst=83.67 ms`, `jitter_p95=9.91 ms`, `render_cpu=45.56 ms`).
  - `B (1)`: `18.14 FPS` (`55.12 ms`, `p50=57.88 ms`, `p99=83.06 ms`, `worst=92.14 ms`, `jitter_p95=16.77 ms`, `render_cpu=45.26 ms`).
  - **Delta / Verdict:** **`-0.22 FPS (-1.21%)`, `+0.67 ms/f`, `p50 +7.26 ms`, `p99 +15.95 ms` -> `FAIL (p99 REGRESSION)`**.
- **Root Cause & DO-NOT-RETRY:** Two compounding factors: (1) patching `bindless_patches` and `m_gpu_word_patches` in-place inside `stream_buf.Map()` issued random/non-sequential 32-bit writes directly to Write-Combined (WC) PCIe BAR memory instead of `NativeUpload`'s single sequential `buffer.Copy` memcpy, causing `+7.26 ms p50` / `+15.95 ms p99` stalls; (2) even ignoring the WC regression, `render_cpu` moved only `-0.30 ms/f` (`45.56 -> 45.26 ms`), proving that hoisting epoch loads and avoiding the `m_bindless_srt` copy in `RebindBuffers`/`FindBuffers` has a sub-`0.5 ms/f` ceiling — well below the `>= 1.0 ms` / `>= 3%` promotion floor. Reverted cleanly.

### [SYNC / LABELS] Target B1 — `perf_label_direct_publish` (Direct `DeferLabel` Publish on `PriorityOperationsThread`) — **PASS (KEPT, default=1, 2027-01-01)**
- **Branch / commit:** `E:\Emulator\KytyPS5-exec-exp` (`exp/exec-rewrite-phase0`, tested on clean `c260b9d3`, cleaned up to 1-file `graphicsRun.cpp` with `default=1`). Archived under `_Build\runs\20270101_150435_*`, `150611_*`, `150752_*`, `151309_*`.
- **Files & Functions:** `src/graphics/guest_gpu/graphicsRun.cpp` (`DeferLabel`).
- **What it does:** When `PriorityOperationsThread` finishes waiting on a `DeferLabel`'s GPU tick, if `!GuestGpu::CommandsWaiting()` and `!IsRegionGpuModified(dst, size)`, publishes the 4/8-byte label directly (`memcpy` + `MarkPublished` + `PublishCpuDirtyRange` + optional `TriggerInterrupt` + `gpu->Wake()`) instead of bouncing through `gpu->SendCommand(publish)` -> `ExecutionThread::RunCommands()`. Falls back to `SendCommand` if `dst` is GPU-modified or prior commands are pending.
- **Strict Counterbalanced A/B (`live_ab_hud.py`, 3×8s, RTX 5070 `2940 MHz` locked, `0` hitches, `0` log errors, user confirmed zero visual bugs):**
  - **Standing (`0` vs `1`, `150435`):** `ExecCPU 44.38 -> 42.30 ms` (**`-2.09 ms / -4.7%`**, 3/3 B < 3/3 A), `PM p99 75.01 -> 66.77 ms` (**`-8.24 ms`**), `1% Low 12.74 -> 13.15 (+3.2%)`, `Avg FPS 18.58 -> 18.66 (+0.45%)`, `PeakVRAM 9509 -> 9457 MiB`.
  - **Warm Pan (`0` vs `1`, `151309`):** `ExecCPU 57.94 -> 54.72 ms` (**`-3.22 ms / -5.6%`**, 3/3 B < 3/3 A), `PM p99 100.25 -> 91.49 ms` (**`-8.77 ms`**), `p99.9 119.72 -> 100.25 ms` (**`-19.47 ms`**), `Worst 125.46 -> 100.35 ms` (**`-25.10 ms`**), `1% / 0.1% Low 9.20/7.97 -> 10.21/9.96` (**`+11.0%` / `+25.0%`**), `Avg FPS 14.59 -> 14.79 (+1.34%, Live +2.01%)` -> **STRICT EFFECT GATE: PASS**.
- **Failed Sibling Sub-Modes (DROPPED / DO-NOT-RETRY):**
  - `perf_label_direct_publish=2` (forced `scheduler.Flush` on every `DeferLabel`, `150611`): `GPU Busy +1.13 ms`, **`PM p99 +7.88 ms` (`71.51 -> 79.39 ms`) -> FAIL**.
  - `perf_slice_coalesce=0` (`KYTY_SLICE_COALESCE=0` live switch, `150752`): `ExecCPU -0.54 ms`, **`PM p99 +0.38 ms` -> FAIL**.

### [KERNEL / ADOPT] Target C1 — `perf_adopt_prefetch_simd` (2-Phase `_mm_prefetch` + SSE2 Batch Compare in `FastVerifyLoggedReads`) — **FAIL / REVERTED (2027-01-01)**
- **Branch / commit:** `E:\Emulator\KytyPS5-exec-exp` (`exp/exec-rewrite-phase0`, tested on clean `9c794f45`, reverted cleanly to `18b81f00`). Archived under `E:\Emulator\KytyPS5-exec-exp\_Build\runs\20270101_152751_9c794f45_targetC1_adopt_prefetch_simd_standing`.
- **Files & Functions:** `src/kernel/memory.cpp` (`FastVerifyLoggedReads`).
- **What it tried:** ETW (`check_c1_adopt.py` + `objdump`) showed `FastVerifyLoggedReads` self-time = `2.144 / 2.244 ms/f` (`87%` of `ReadsUnchangedFast`) with `82.5%` (`246/298` samples) on 4 instructions inside `FastMemEqual` stalling on L3 misses. Batched up to 32 single-page direct-backing runs with `_mm_prefetch(_MM_HINT_T0)` on `mem_p` and `log_p`, followed by SSE2 16-byte `_mm_cmpeq_epi8` comparison.
- **Strict Counterbalanced A/B (`live_ab_hud.py`, 3×8s Standing, AB/BA/AB, RTX 5070 `2940 MHz` locked, `gpu_pipeline_tests` passed, rock-solid `GPUBusy=36.40–36.77 ms`):**
  - `A (0)`: `20.17 FPS` (`49.59 ms`), `ExecCPU=40.97 ms`, `PM p99=60.80 ms`, `1%/0.1%=13.97/13.35`, `hitches=0 (worst=74.92 ms)`, `jit95=9.46 ms`, `PeakVRAM=9424 MiB`.
  - `B (1)`: `20.17 FPS` (`49.59 ms`), `ExecCPU=41.19 ms`, `PM p99=74.82 ms`, `1%/0.1%=12.24/9.26`, `hitches=1 (worst=108.00 ms)`, `jit95=16.37 ms`, `PeakVRAM=9409 MiB`.
  - **Delta / Verdict:** **`ExecCPU +0.22 ms`, `Avg FPS -0.03%`, `PM p99 +14.02 ms`, `worst +33.08 ms`, `hitches 0 -> 1` -> `FAIL (p99 REGRESSION)`**.
- **Root Cause & DO-NOT-RETRY:** (1) Issuing 64–128 `_mm_prefetch(_MM_HINT_T0)` calls across a 32-run batch saturates Core Ultra 7 270K Plus LFBs and pollutes L1D, evicting hot `t_fv_cache` and `log.entries` lines; (2) batching defeats early-out when an early run is `Result::Changed`, wasting page/GPU checks and prefetches on subsequent runs; (3) the underlying bottleneck is cross-core MESI/L3 coherence traffic from guest memory writes, which software prefetching cannot eliminate. Do not re-try `FastMemEqual` micro-tuning or prefetch batching; real `exec_adopt` savings require skipping verification of provably unchanged pages or moving to Target C2 (`PageManager::protect`).

### [RENDER / DESCRIPTORS] Target C3 — `perf_c3_hot_copies` (In-Place `C1::TargetKey` Match + Hoisted `ActiveDirectRangeBounds` + Narrow `TableSet` `desc` Copy) — **FAIL / REVERTED (2027-01-01)**
- **Branch / commit:** `E:\Emulator\KytyPS5-exec-exp` (`exp/exec-rewrite-phase0`, tested on clean `6312c438`, reverted cleanly to `8ff7a05b`). Archived under `E:\Emulator\KytyPS5-exec-exp\_Build\runs\20270101_161756_6312c438_standing_c3`.
- **Files & Functions:** `src/graphics/host_gpu/renderer/renderDraw.cpp` (`C1::MatchesKey`, `PrepareDrawRenderState`), `src/graphics/host_gpu/renderer/cache/bufferCache.h/.cpp` (`ActiveDirectRangeBounds`), `src/graphics/host_gpu/renderer/pipeline/descriptors.cpp` (`PrepareBindingsToday`, `RebindBuffers`, `RebindImages`).
- **What it tried:** Targeted `vcruntime140.dll` (`3.45–5.13 ms/f`) + `RebindBuffers+0xdd5` (`0.66 ms/f`) via three combined cuts: (3A) in-place `C1::MatchesKey` against `memo.key` (skipping `memset(1216)` + stack copy + `memcmp(1216)`); (3B) hoisting `ActiveDirectRangeBounds` once outside `RebindBuffers`'s `srt_gpu_word_addrs` loop; (3C) copying only the 5 fields (`desc.type`, `desc.view_info.{base_level,level_count,base_layer,layer_count}`) on `TableSet` hits instead of `1,144 B` `slot.desc = stored.desc` (with full restore on `!table_ok`).
- **Strict Counterbalanced A/B (`live_ab_hud.py`, 3×8s Standing, AB/BA/AB, RTX 5070 `2940 MHz` locked, `0` hitches, `0` log errors, `gpu_pipeline_tests` passed, `GPUBusy=35.84–36.05 ms`):**
  - `A (0)`: `20.42 FPS` (`48.98 ms`), `ExecCPU=39.83 ms`, `PM p99=59.97 ms`, `1%/0.1%=14.20/13.33`, `worst=75.03 ms`, `DispLatency=4.84 ms`, `PeakVRAM=9289 MiB`.
  - `B (1)`: `20.38 FPS` (`49.08 ms`), `ExecCPU=38.95 ms` (`B1=38.16`, `B3=39.11`), `PM p99=75.19 ms`, `1%/0.1%=13.05/12.18`, `worst=82.12 ms`, `DispLatency=4.38 ms`, `PeakVRAM=9277 MiB`.
  - **Delta / Verdict:** **`ExecCPU -0.88 ms (-2.21%)`, `Avg FPS -0.04 (-0.20%)`, `PM p99 +15.22 ms` -> `FAIL (p99 REGRESSION)`**.
- **Root Cause & Takeaway:** Although `perf_c3_hot_copies` trimmed `ExecCPU` by `-0.88 ms/f` (`-1.53 to -1.63 ms` in B1/B3) and `DispLatency` by `-0.46 ms`, it fell below the `>= 1.0 ms` / `>= 3%` promotion floor, failed to lift wall-clock FPS (`49.0 ms` / `20.4 FPS`), and shifted frame-pacing phase so 3/3 B windows caught `~75 ms` quantum p99 spikes (`+15.22 ms`). Proves that at `ExecCPU ~39 ms` vs `49 ms` total frame time (`~10 ms` gap), isolated sub-1 ms `ExecutionThread` micro-cuts no longer convert cleanly to FPS — future gains must attack the remaining `~10–15 ms/f` `WaitForOperations` / producer-consumer serialization gap or larger `>= 3–5 ms/f` structural wins. Reverted cleanly.
