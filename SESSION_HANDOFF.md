# Session Handoff — `KytyPS5-zm-perf` (Ghost of Yōtei `PPSA26344`)

> **Read this file on Turn 1 of every new session** alongside `TOOLS.local.md` and `AGENTS.md`.
> Last updated: 2026-11-30 (code HEAD `93f289ee` on `main`).

## 1. Current HEAD, Environment & Build Recipe

- **Repo & Branch**: `E:\Emulator\KytyPS5-zm-perf` (`zm-perf/KytyPS5-zm-perf`), branch `main`
- **Code HEAD**: `93f289ee` (*`01902cf7` + opt-in 4-part `VK_EXT_graphics_pipeline_library` fast-linking behind `KYTY_GPL=1` (default OFF), built with `yotei-zm-perf-v2.profdata`*)
- **Deployed Executable**: `E:\Emulator\KytyPS5-zm-perf\_Build\windows\install\kyty_emulator.exe`
- **Target Game**: *Ghost of Yōtei* (`PPSA26344`, `v02.002.000`, `C:/Ghost of Yotei/PPSA26344-app/eboot.bin`)
- **Host Hardware**: NVIDIA GeForce RTX 5070 (12 GB) + Intel Core Ultra 7 270K Plus (24 logical CPUs) on Windows 11
- **Active Game Patch (`_Build\windows\launcher\_Patches\PPSA26344.json`)**: `Render 1080p` ON, `Disable RTGI` ON, `Disable Cascaded Shadow Map Draws` OFF.

### Build & Deploy Commands (Ninja + `clang-cl` + `sccache` + LLVM IR PGO v2)
- **Compiler**: `E:/Emulator/KytyPS5-GTA/_Build/toolchain/LLVM/bin/clang-cl.exe` (`CMAKE_BUILD_TYPE=Release`, `KYTY_PGO_MODE=USE`, `KYTY_PGO_PROFILE=E:/Emulator/KytyPS5-zm-perf/_Build/windows/pgo/yotei-zm-perf-v2.profdata`).
- **ALWAYS `git commit` BEFORE building** so `kytyGitVersion.h` is not `-dirty` (which disables `_PipelineCache\PPSA26344.bin` at `pipelineCache.cpp:1996`):
  ```powershell
  cmake --build _Build/windows --target kyty_emulator -j 24
  Copy-Item '_Build/windows/kyty_emulator.exe' '_Build/windows/install/kyty_emulator.exe' -Force
  ```
- **When editing struct-layout headers** (`hardwareContext.h`, `pm4.h`, `bindlessTable.h`), wipe graphics `.obj` files first:
  ```powershell
  Get-ChildItem '_Build\windows\CMakeFiles\kyty_emulator.dir\src\graphics' -Recurse -Filter '*.obj' | Remove-Item -Force
  cmake --build _Build/windows --target kyty_emulator -j 24
  ```
- **LLVM IR PGO v2 refresh**:
  ```powershell
  cmake -B _Build/windows -DKYTY_PGO_MODE=GEN
  cmake --build _Build/windows --target kyty_emulator -j 24
  # Run 1080p village pan with LLVM_PROFILE_FILE=E:/Emulator/KytyPS5-zm-perf/_Build/windows/pgo/%p.profraw
  & 'E:\Emulator\KytyPS5-GTA\_Build\toolchain\LLVM\bin\llvm-profdata.exe' merge -output=_Build/windows/pgo/yotei-zm-perf-v2.profdata _Build/windows/pgo/*.profraw
  cmake -B _Build/windows -DKYTY_PGO_MODE=USE -DKYTY_PGO_PROFILE=E:/Emulator/KytyPS5-zm-perf/_Build/windows/pgo/yotei-zm-perf-v2.profdata
  cmake --build _Build/windows --target kyty_emulator -j 24
  ```

### Key Runtime Environment Variables
- `KYTY_DLSS_FG=1` / `KYTY_DLSS_FG_MULT=2|3|4` / `KYTY_STREAMLINE_DIR=E:\Emulator\KytyPS5-zm-perf\_Build\windows\install\streamline\bin\x64` (Streamline v2.14.16 downloaded via `Get-NVIDIA-DLSS.cmd`, never committed).
- `KYTY_WAVE32_COMPUTE=1` (**default on Wave32 GPUs as of `5e5aaf6f`**) | `0` (override to disable selective 1× Wave32 compute lowering).
- `KYTY_PIPELINE_BINARY_CACHE=1`, `KYTY_SHADER_REVISION` pinned to `"bc38662a0c402095b36dc8ff405e733d15579ae2"`, `KYTY_TRACE_PERF=0` (unset for PresentMon runs).
- Launch via detached hidden PowerShell calling `_Build\windows\run-presentmon-bench.ps1 -Label '<name>'`, and verify boot with `DCC_GPU_CHECK` in stderr + Computer Use MCP `screenshot(target_app="kyty_emulator.exe")`.

## 2. Implemented Features & Architecture Summary

- **Base & Tooling**: v40b merge, FastVerify, `ReuseDisk` on-demand shader store (`_PipelineCache\PPSA26344.reuse`, 628 MB), `1.64 GB` driver pipeline cache (`138,869` pipelines), `tools/ghidra-yotei.ps1`, verified `PPSA26344.json` mods.
- **Workstream 1 (`8f74acf9`)**: Deleted `$out`/`$profdata`, switched 7 hot `std::unordered_map` tables to `tracy::unordered_flat_map`/`unordered_node_map`, gated unguarded diagnostic timers behind `Common::EnvRead::PerfLines()`.
- **Workstream 2 + Exact AMD FSR 3 → Streamline DLSS FG Hook (`b44c12af`..`4f141b05`)**:
  - Runtime-loaded NVIDIA Streamline v2.14.16 Vulkan DLSS 2×/3×/4× FG (`streamlineDlss.h/.cpp`), `Get-NVIDIA-DLSS.cmd`, `--dlss-check`, Launcher UI settings + live DLL status, F2/Shift+F2 overlay rows (`DLSS Frame Gen`, `Original FPS`, `Frame Gen FPS`).
  - Replaced naive `descriptors.cpp:1936` `R16G16Sfloat` heuristic with `TryCaptureFsr3ForStreamline` (`renderCompute.cpp`, `VirtualQuery`-guarded `SafeReadCbFsr3`, `size<=512` pre-check, 256-slot non-FSR3 hash cache): hooks `ffx_fsr3upscaler_prepare_inputs_pass::CS` (`0x5e221bbbc179b208`, `cb=0`, `dep=0` `R32Sfloat`, `mv=1` `R16G16Sfloat`) for live `fJitter`, `fMotionVectorScale=(-1,-1)`, reversed-Z `fDeviceToViewDepth`, `fTanHalfFOV`, and `ffx_fsr3upscaler_accumulate_pass::CS` (`0x614c27b278ad5cc6`, `out=10`).
  - Deferred `slDLSSGGetState` to present thread (`0 dlss_gEntry.cpp:1144`), set `opts.colorBufferFormat` (`0 STREAMLINE[ERR]`), 30-frame `fg_ready` hysteresis, skip redundant `slDLSSGSetOptions` and duplicate backbuffer-as-hudless tags.
- **Bindless, Upstream Ports & GC Pacing (`97021183`..`d2f08455`)**:
  - Ported `AgcAcquireMemSetEngine` (`f8d6cac`), `SampledDepthCompareFormat` (`6c8f648` helper), `f77e3f2` + `34aaa95` (`1276afde`, atomic `PthreadState` + batched `PthreadPool::Retire()`).
  - ABI-safe O(1) `BindlessTable::OnImageUnregistered` + `HasDescriptorSlotForImage` reverse index (`g_desc_slots_by_img` in `bindlessTable.cpp`, `b46068e4`), doubled heap region limit `1 Mi` → `2 Mi` (`2,097,152` entries, `BINDLESS_HEAP_FAIL: 2048 → 0`, `b5af42d0`), gated `RESOLVE_HELPER wait` stderr spam behind `PerfLines()`.
  - Paced `TextureCache::CollectGarbageFixed`/`CollectImages` (`d2f08455`): `32/64/256` frees and `32/64/256 MiB` downloads per frame (`normal/over/critical`).
  - Opt-in `KYTY_WAVE32_COMPUTE=1` (`d0ddea90`) in `SpirvEmitter.cpp` (default `0`).

## 3. DO NOT RE-TRY (Tested & Reverted / Gotchas)

1. **`8f2b10b` (forced `EarlyFragmentTests` on `DB_SHADER_CONTROL.DEPTH_BEFORE_SHADER`) — REVERTED (`e47de8e0`)**: Invalidated `256+` `stage=2` pixel shaders in the warm cache (`1,187` shader / `460` pipeline compiles indoors) and forced depth writes before `discard`, causing pitch-black interior occlusion.
2. **`61db2f8` (removing `LOGF` in `KernelWaitEqueue`, `src/kernel/eventQueue.cpp`) — REVERTED (`b75b2dd2`)**: Triggered a 100% reproducible Ghost of Yōtei boot hang right after `FIX_HTILE_SLICE_CLEAR mode=1`.
3. **`b68eed28` (global ReBAR / BAR1 CPU reads)**: Regressed performance on CPU reads from BAR1 device-local memory; do not re-enable globally.
4. **Naive `R16G16Sfloat` MV heuristic (`descriptors.cpp:1936`) + hardcoded `mvecScale = {+1, +1}`**: Captured wrong textures and inverted Ghost of Yōtei's `(-1, -1)` motion vectors, causing severe "AI-generated video" warping on camera pans.
5. **Editing struct-layout headers (`hardwareContext.h`, `pm4.h`, `bindlessTable.h`) without wiping `src/graphics/**/*.obj`**: Incremental Ninja misses dependent `.obj` files (`pm4Dispatch.cpp.obj`, `pipelineCache.cpp.obj`), causing `FIX_HTILE_SLICE_CLEAR` hangs and `ShaderGetInputInfoCS(): shader=0x8181818181818181` crashes.
6. **Windowed PresentMon v2 benchmarking with Streamline DLSS FG**: Windowed mode goes through DWM `Hardware Composed: Independent Flip`, inflating `MsBetweenPresents` (`46.85 ms` / `p95 158.69 ms`) even when the emulator HUD reads `23.0 ms` avg and `33.1 ms` worst frame. **Always benchmark PresentMon v2 in fullscreen.**
7. **Never set `KYTY_TRACE_SLOW_FRAMES` on boot** (stalls `Starting game...` at `WS = 3.69 GB`) and **never benchmark a `-dirty` build** (`pipelineCache.cpp:1996` disables `_PipelineCache\PPSA26344.bin`).

## 4. Verified Baselines (`KYTY_TRACE_PERF=0`, 1080p Village Pan, 2× DLSS FG)

All logs & PresentMon v2 CSVs live in `E:\Emulator\KytyPS5-zm-perf\_Build\windows\_Logs\`:

| Build & Mode | CSV File | Window | Avg (FPS) | p95 | 1% Low | Max | `>100 ms` | CPUBusy | GPUBusy | Live HUD (Orig / 2× FG) |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **`b5af42d0` W64 (`0`, Fullscreen `2560×1440`)** | `presentmon-clean-b5af42d-2x-20261129-185312.csv` | `last_600` | `32.66 ms` (`30.6 FPS`) | `83.13 ms` | `5.2 FPS` (`7.8` settled) | `316.46 ms` | `11` | `32.53 ms` | `20.49 ms` | `43.6 / 87.1 FPS` |
| **`b5af42d0` W32 (`1`, A/B)** | `presentmon-ab-b5af42d-w32-2x-20261129-190335.csv` | `last_600` | `43.66 ms` (`22.9 FPS`) | `158.25 ms` | `3.6 FPS` | `325.18 ms` | `86` | `43.54 ms` | `20.32 ms` | `48.7 / 97.3 FPS` |
| **`d2f08455` W64 (`0`, Windowed `1515×837` — DWM inflated)** | `presentmon-final-d2f0845-2x-20261129-190837.csv` | `last_600` | `46.85 ms` (`21.3 FPS`) | `158.69 ms` | `3.6 FPS` | `371.03 ms` | `91` | `46.73 ms` | `21.16 ms` | `43.6 / 87.1 FPS` (`Worst: 33.1 ms`) |

All three runs: `BINDLESS_HEAP_FAIL = 0`, `STREAMLINE_ERR = 0`, `RESOLVE_HELPER_WAIT_LOGS = 0`, `0` shader/pipeline compiles in gameplay, clean outdoors + interior lighting.

## 5. Exact Next-Session Queue (Priority Order)

1. **Strict Fullscreen PresentMon v2 + `vtune.exe` Baseline on `d2f08455` + `KYTY_WAVE32_COMPUTE=1` A/B**:
   - Re-run `d2f08455` in **fullscreen** (`2560×1440`) with `presentmon-cli.exe` (`KYTY_TRACE_PERF=0`) for an apples-to-apples comparison against `presentmon-clean-b5af42d-2x-20261129-185312.csv`, plus a `vtune.exe` hotspot profile on `Thread_GpuExecute` to break down the remaining `~32 ms` `CPUBusy`.
2. **Port `D:\Games\AnyKyty\_recon\KytyPS5-GTA` commit `c63adc3`**:
   - Keep hot per-frame written guest pages CPU-dirty to cut Windows `VirtualProtect` TLB shootdowns during heavy village pans.
3. **`VIctory-NVIDIA`-style CPU/Submission Optimizations**:
   - P-core `EfficiencyClass` pinning (`cores.rs`) for `Thread_GpuExecute`, `Thread_GpuResolve`, `Thread_VkRecord`, and `CommandProcessor` on the 270K Plus hybrid CPU.
   - Pre-allocated 64 KiB VMA buffer pool (`ahead.rs`) to cut per-draw staging/allocation overhead.
   - Async `BindlessTable` / `ImageHeap` sync at submit (`heap_marks.rs`).
4. **Finish `KytyPS5-upstream` `6c8f648` (`ImageHeap` physical-view slot sharing) & `832d6da` (init order)** when/if `m_image_heap` is enabled in `RenderContext` (currently `m_pipeline_cache(graphics, nullptr)` because zm-perf uses `BindlessTable`).

## 6. Session Update (2026-11-30, HEAD `8aea819e`)

### Permanent Fix for "Stuck at Loading Shader Cache" Boot Freeze (`731d4a70` + `8aea819e`)
- **`731d4a70` (`src/graphics/presentation/videoOut.cpp`)**: Paced pre-game blank splash refreshes (`!has_game_frame`) to 60 Hz and clamped negative `total_wait` debt.
- **`8aea819e` (`src/loader/runtimeLinker.cpp`, `src/graphics/host_gpu/renderer/renderContext.cpp`)**: Caught live with `cdb.exe` (`~*kn`, `!runaway`, `!vprot`, `dps`) + `vtune.exe`. `AllocateUnresolvedImportThunk()` allocated its 4 KiB page of 34-byte (`0x22`) thunks via `AllocateRuntimeMemory(0, 4096, ExecuteReadWrite)` -> landed at `0x1000000000` (`USER_MIN`), which *Ghost of Yōtei* then overwrote with a 620 MB `MEM_MAPPED` `PAGE_READWRITE` direct-memory mapping (`0x1000000000..0x1026c00000`). Calling PLT stub `0x9017e6e30` (`jmp [0x901e79d38]` -> `0x1000000198`) hit NX/DEP `EXCEPTION_EXECUTE_FAULT`, and `RenderContext::HandleFault()` routed `PageFaultAccess::Execute` into `BufferCache::ReadMemory()` (no-op) and returned `true` -> infinite 242,756 faults/s livelock (`3.64M` faults in 15 s) at `3.69 GiB` WS.
  - **Fix**: Allocated `g_unresolved_stub_thunk_pages` via host `VirtualAlloc(..., PAGE_EXECUTE_READWRITE)` / `VirtualFree` outside guest space, and returned `false` for `PageFaultAccess::Execute` in `RenderContext::HandleFault()`. Verified **4/4 clean boots** straight past shader cache with `KYTY_DLSS_FG=1` (`2x`) + `1.64 GB` `_PipelineCache\PPSA26344.bin`.

### Verified Fullscreen In-Game Village Baselines (`8aea819e`, `KYTY_DLSS_FG=1`, `2x`, `1080p + Disable RTGI`, `KYTY_TRACE_PERF=0`)
| Build / Mode | PresentMon CSV (`Hardware: Independent Flip`) | FrameTime avg | p95 / p99 | CPUBusy avg | GPUBusy avg | >100ms | Village HUD (Native / 2x FG) |
|---|---|---|---|---|---|---|---|
| **`8aea819e` W64 (`KYTY_WAVE32_COMPUTE=0`)** | `presentmon-fs-base-8aea819-2x-live.csv` (`last_600`) | `28.58 ms` (`35.0 FPS`) | `70.82 / 91.45 ms` | `28.46 ms` | `19.87 ms` | `4` | `42.7 / 85.4 FPS` (`Worst 25.0 ms`) |
| **`8aea819e` W32 (`KYTY_WAVE32_COMPUTE=1`)** | `presentmon-fs-w32-8aea819-2x-20261130-012251.csv` (`last_339`) | **`13.02 ms` (`76.8 FPS`)** | **`28.93 / 45.00 ms`** | **`12.90 ms`** | **`10.02 ms`** | **`2`** | **`48.8 / 97.6 FPS` (`Worst 22.9 ms`)** |
| **`0aea0e5e` W32-default + `PlanStageEntry` (`v2` PGO, locked)** | `presentmon-fs-w32def-plan-0aea0e5-2x-20261130-013301.csv` (`after_load+10 n=333`) | **`13.55 ms` (`73.8 FPS`)** | **`29.01 / 45.72 ms`** | **`13.44 ms`** | **`10.61 ms`** | **`1`** | Verified clean village visuals, 0 PGO warnings |

### Real Village VTune HW Hotspots (`vtune-8aea819-village-hw`, 15 s)
- Top threads: Guest `Thread_Main` (`12.12 s`), `Thread_GpuExecute` (`11.50 s`, `8.84 s` active + `2.66 s` spin), `Thread_VkRecord` (`10.15 s`).
- Top active `Thread_GpuExecute` functions: `RenderExecutor::FindBuffers` (`0.594 s`), `RebindBuffers` (`0.540 s`), `CommitBindings` (`0.452 s`), `ReadsUnchangedFast` (`0.393 s`), `AdoptResolvedPrograms` (`0.371 s`), `BufferCache::ObtainBuffer` (`0.272 s`), `vcruntime140` `memcpy/memcmp` (`1.065 s`).

### Additional DO NOT RE-TRY / Lessons Learned
- **Hybrid P-core/E-core `ResolveHelper`/`ResolveDispatcher` re-pinning (`2947636f`..`ea232bfa`)**: Reverted — regressed 1% lows (`33.4 -> 24.5 FPS` or starvation).
- **Hot-page `VirtualProtect` skipping (`KytyPS5-GTA@c63adc3`, `ed438776`)**: Reverted — same-binary A/B regressed `-0.6 FPS` (zm-perf already batches protections via `UploadBatchScope` + `g_cpu_deferred_regions`).
- **Pre-allocated 64 KiB VMA pool (`ahead.rs`) & `ImageHeap` (`6c8f648`/`832d6da`)**: Not applicable (`vmaCreateBuffer` is `0.000 s` in village VTune; `m_image_heap` is `nullptr`).
- **LLVM IR PGO v2 CFG-hash sensitivity (`c323dd48`, reverted)**: Editing control flow directly inside hot functions (`RebindBuffers`, `CommitBindings`, `PrepareBindingsToday`) discarded `2.18B` PGO counts and regressed `CPUBusy` (`31.09 -> 38.40 ms`). Keep hot-path edits in separate helpers or re-collect LLVM IR PGO v2 afterward.

### Locked-In Commits (`5e5aaf6f` + `0aea0e5e`) & Reverted PGO v3 Experiment
- **`5e5aaf6f` (`src/graphics/shader/recompiler/backend/spirv/SpirvEmitter.cpp`)**: Enabled `KYTY_WAVE32_COMPUTE` by default on Wave32 GPUs (`host_subgroup_size == 32u`; `KYTY_WAVE32_COMPUTE=0` overrides). Delivers **~2.1×** fullscreen village performance (`28.58 ms` -> `13.02-13.55 ms` avg, `p95` `70.82` -> `29.01 ms`, `GPUBusy` `19.87` -> `10.02-10.61 ms`).
- **`0aea0e5e` (`src/graphics/host_gpu/renderer/cache/bufferCache.cpp`)**: PGO-safe `O(1)` fast-path + ascending-resource early-out in `PlanStageEntry` and zero-division cursor wrap in `PlanBufferFind` (zero PGO warnings, neutral within camera-pan variance, `>100 ms` hitches `2 -> 1`).
- **Reverted — `25c56435` + `yotei-zm-perf-v3.profdata`**: Lazy `null_share_kinds` + inline `FastBytesEqual`/`512`-slot `t_fv_cache` discarded `2.58B` counts against `yotei-zm-perf-v2.profdata`. Re-collecting `yotei-zm-perf-v3.profdata` from a short run produced only `68.7B` total counts (vs `124.7B` in `yotei-zm-perf-v2.profdata`, skewed toward boot/Main Menu) and regressed settled fullscreen village to `45.52 ms` (`22.0 FPS`, `p95 158.23 ms`, `>100 ms = 88`). Reverted to `0aea0e5e` + `yotei-zm-perf-v2.profdata` and redeployed.
- **Next-Session PGO-Safe Candidate**: Leaf-only lock-skip inside `ApplyNullFormattedShare` (`ResourceMaterialization.cpp:2845`) without touching `MaterializeResourcesImpl` (preserves 100% of `yotei-zm-perf-v2.profdata`), or a long (`>60s` pure village gameplay) PGO collection if modifying hot-path CFGs.
- **`01902cf7` (`src/graphics/shader/recompiler/ir/passes/ResourceMaterialization.cpp`)**: Leaf-only lock-skip in `ApplyNullFormattedShare` (`HasNonZeroKind` + `[[likely]]`) without touching `MaterializeResourcesImpl` (`818M` PGO counts preserved). Live village HUD lifted to **`102.6 FPS`** (`51.3 FPS` native, **`Worst: 21.7 ms`** vs `97.6 FPS` / `Worst 22.9 ms` on `8aea819e` W32), PresentMon v2 pre-screenshot window `ind[140:585]` (`n=445`): `16.00 ms` (`62.5 FPS`, `>100 ms = 1`, `GPUBusy 12.94 ms`).
- **Reverted — `5bfcabfe` (`BindlessTable::UpdateTableOwners` swap-and-pop)**: Discarded `103.9M` PGO counts on `UpdateTableOwners` with zero HUD gain (`102.3 FPS` / `Worst 21.6 ms`) and higher `p95` (`49.71 ms`, `>100 ms = 3`). Reverted to **`01902cf7`**.
- **PresentMon + Streamline Rule**: Always slice PresentMon CSVs strictly **before** taking a Desktop Duplication `screenshot` (Desktop Duplication on fullscreen 2x DLSS FG triggers Streamline `Frame rate over 100.00ms` / `FC feedback: 1` pacing drops).

### Opt-In 4-Part `VK_EXT_graphics_pipeline_library` (`KYTY_GPL=1`, default OFF) (`8c5c35dd`..`93f289ee`)
- **`graphicContext.h`, `vulkanWindow.cpp`, `pipelineCache.h/.cpp`, `shaders.cpp`**: Probes `VK_KHR_pipeline_library` + `VK_EXT_graphics_pipeline_library` (`graphicsPipelineLibrary` + `graphicsPipelineLibraryIndependentInterpolationDecoration`), caches 4 thread-safe library parts (`VI`, `PR`, `FS`, `FO`) in `tracy::unordered_flat_map`, fast-links without LTO on NVIDIA (depth-only `!ps_active` Z-prepass pipelines use monolithic path to preserve depth writes), logs `GPL_STATS`, and destroys all cached library handles on shutdown.
- **Verified `KYTY_GPL=0` vs `KYTY_GPL=1` (Fullscreen 1080p Village, 2x DLSS FG, `Hardware: Independent Flip`, `KYTY_TRACE_PERF=0`)**:
  - **`KYTY_GPL=0` (default, `7d225d78`)**: `12.94 ms` (`77.3 FPS`), `p95 28.85 ms`, `1% Low 7.8 FPS`, `CPUBusy 12.83 ms`, `GPUBusy 9.93 ms`, HUD `101.0 FPS` (`Worst 21.8 ms`), 100% clean visuals and warm `PPSA26344.bin` intact.
  - **`KYTY_GPL=1` (`93f289ee`)**: 100% clean village/character visuals, `GPL_STATS`: `links=1000`, `fallbacks=0`, **`avg_link=0.007 ms`**, `max_link=1.324 ms`, `VI=930/73` (92.7%), `FO=907/93` (90.7%); PresentMon `29.64 ms` (`33.7 FPS`, `p95 78.76 ms`, `1% Low 6.4 FPS`, `CPUBusy 29.51 ms`, `GPUBusy 19.22 ms`), HUD `101.8 FPS` (`Worst 20.9 ms`). Keep `KYTY_GPL=0` default for warm-cache steady-state FPS, and use `KYTY_GPL=1` opt-in for stutter-free exploration of unvisited areas.
