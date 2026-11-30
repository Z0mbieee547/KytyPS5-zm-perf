# Session Handoff — `KytyPS5-Erlou` (Ghost of Yōtei `PPSA26344`)

> **Read this file on Turn 1 of every new session** alongside `TOOLS.local.md` and `AGENTS.md`.
> Last updated: 2026-11-29 (code HEAD `d2f08455` on `main`).

## 1. Current HEAD, Environment & Build Recipe

- **Repo & Branch**: `E:\Emulator\KytyPS5-Erlou` (`Erlou93/KytyPS5-Erlou`), branch `main`
- **Code HEAD**: `d2f08455` (*Pace TextureCache VRAM-budget GC per frame (32/64/256 frees, 32/64/256 MiB downloads) to eliminate >100 ms eviction spikes*)
- **Deployed Executable**: `E:\Emulator\KytyPS5-Erlou\_Build\windows\install\kyty_emulator.exe`
- **Target Game**: *Ghost of Yōtei* (`PPSA26344`, `v02.002.000`, `C:/Ghost of Yotei/PPSA26344-app/eboot.bin`)
- **Host Hardware**: NVIDIA GeForce RTX 5070 (12 GB) + Intel Core Ultra 7 270K Plus (24 logical CPUs) on Windows 11
- **Active Game Patch (`_Build\windows\launcher\_Patches\PPSA26344.json`)**: `Render 1080p` ON, `Disable RTGI` ON, `Disable Cascaded Shadow Map Draws` OFF.

### Build & Deploy Commands (Ninja + `clang-cl` + `sccache` + LLVM IR PGO v2)
- **Compiler**: `E:/Emulator/KytyPS5-GTA/_Build/toolchain/LLVM/bin/clang-cl.exe` (`CMAKE_BUILD_TYPE=Release`, `KYTY_PGO_MODE=USE`, `KYTY_PGO_PROFILE=E:/Emulator/KytyPS5-Erlou/_Build/windows/pgo/yotei-erlou-v2.profdata`).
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
  # Run 1080p village pan with LLVM_PROFILE_FILE=E:/Emulator/KytyPS5-Erlou/_Build/windows/pgo/%p.profraw
  & 'E:\Emulator\KytyPS5-GTA\_Build\toolchain\LLVM\bin\llvm-profdata.exe' merge -output=_Build/windows/pgo/yotei-erlou-v2.profdata _Build/windows/pgo/*.profraw
  cmake -B _Build/windows -DKYTY_PGO_MODE=USE -DKYTY_PGO_PROFILE=E:/Emulator/KytyPS5-Erlou/_Build/windows/pgo/yotei-erlou-v2.profdata
  cmake --build _Build/windows --target kyty_emulator -j 24
  ```

### Key Runtime Environment Variables
- `KYTY_DLSS_FG=1` / `KYTY_DLSS_FG_MULT=2|3|4` / `KYTY_STREAMLINE_DIR=E:\Emulator\KytyPS5-Erlou\_Build\windows\install\streamline\bin\x64` (Streamline v2.14.16 downloaded via `Get-NVIDIA-DLSS.cmd`, never committed).
- `KYTY_WAVE32_COMPUTE=0` (default) | `1` (opt-in selective 1× Wave32 compute lowering for eligible `<=512`-thread wave64 shaders without ballot/barrier/LDS/permute).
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

All logs & PresentMon v2 CSVs live in `E:\Emulator\KytyPS5-Erlou\_Build\windows\_Logs\`:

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
4. **Finish `KytyPS5-upstream` `6c8f648` (`ImageHeap` physical-view slot sharing) & `832d6da` (init order)** when/if `m_image_heap` is enabled in `RenderContext` (currently `m_pipeline_cache(graphics, nullptr)` because Erlou uses `BindlessTable`).
