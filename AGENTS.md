# Developer & Agent Instructions (KytyPS5-zm-perf)

## Mandatory Pre-Flight & Post-Test Rules
1. **Check `Tried_Tested.md` FIRST** before proposing or implementing any optimization, fix, or refactor. Verify whether the idea (or a similar one) was already tried, which functions and references it touched, what worked, and what failed.
2. **Audit ALL references** (follow `docs/workflows/01_reference_audit.md`) before editing any function, struct, or Vulkan hook.
3. **Read the local `CONTEXT.md`** in the subsystem folder you are modifying (see map below) and `SESSION_HANDOFF.md` for current release/session state.
4. **Update `Tried_Tested.md`** after every tested, kept, or reverted change (commit hash, touched functions/references, log metrics, root cause, and retry condition).

## Subsystem Context Map (Scoped Guides)
| Subsystem | Context Guide |
| :--- | :--- |
| GPU Caches, VMA, Barriers & Direct Ranges | `src/graphics/host_gpu/renderer/cache/CONTEXT.md` |
| Pipeline Cache, Fast-First, Precompile & Spill | `src/graphics/host_gpu/renderer/pipeline/CONTEXT.md` |
| RDNA2 Shader Recompiler, IR Passes & SPIR-V | `src/graphics/shader/recompiler/CONTEXT.md` |
| Guest Memory, Address Space & VirtualProtect | `src/kernel/CONTEXT.md` |
| Qt Launcher UI, Presets, Updater & Install Sync | `src/launcher/CONTEXT.md` |
| Live Control, Diagnostics (`VK_EXT_device_fault`) & A/B Harness | `src/common/CONTEXT.md` |

## Repeatable Workflows (`docs/workflows/`)
1. `docs/workflows/01_reference_audit.md` — Pre-edit reference & invariant verification
2. `docs/workflows/02_build_and_sync.md` — Clean ThinLTO+PGO build, unit tests, and `_Build\windows\install\` sync
3. `docs/workflows/03_ab_test_and_log_check.md` — Gameplay A/B test & log pass/fail gates
4. `docs/workflows/04_pgo_refresh.md` — Recording and applying a fresh PGO profile

## Legal & Clean-Room Hygiene
- Never commit copyrighted game files, firmware, system software, decryption keys, shader dumps, `.kyhints` files, decompiler output, or addresses/symbols from game executables.
- Never commit proprietary third-party SDK binaries (such as NVIDIA Streamline DLLs; users fetch them separately via `Get-NVIDIA-DLSS.cmd`).
- Keep upstream GPL-2.0-only (`LICENSE`) and original Kyty MIT (`LICENSES/Kyty-MIT.txt`) notices intact.

## Build & Git Hygiene
- Keep `main` clean (commit changes before final builds/benchmarks) so `kytyGitVersion.h` is not marked `-dirty` and `_PipelineCache` stays enabled.
- Write all new/edited text files in **UTF-8 without BOM**.
- Machine-specific local tool paths belong in the gitignored `TOOLS.local.md` in the repo root.

## Recommended Local Profiling & Debugging Toolchain

| Task / Investigation | Recommended Tool(s) |
| :--- | :--- |
| Same-process alternating A/B benchmarks + 2 Hz live GPU telemetry | `scripts/live_ab_hud.py`, `scripts/bench_ab.py`, `scripts/launch_bench.ps1`, `scripts/presentmon_report.py` + `presentmon-cli` |
| CPU single-thread / Execution Thread / lock-contention profiling | `Tracy` (0.14.1, built-in) + `vtune` + `nsys` |
| Windows `VirtualProtect` TLB shootdowns & page-fault latency | `wpr` + `wpa` / `wpaexporter` |
| SPIR-V inspection & offline Vulkan frame replay | `spirv-cross`, `spirv-dis`, `spirv-opt`, `gfxrecon-replay` |
| Visual bugs, descriptor/barrier inspection & shader bottlenecks | `renderdoccmd` / RenderDoc + NVIDIA Nsight Graphics |
| Crashes, access violations & multi-thread deadlocks | `procdump64` + `cdb` |
| Fast incremental C++ rebuilds (`clang-cl` / Ninja) | `sccache` (or `ccache`) |