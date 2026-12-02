# Agent Instructions (`KytyPS5-zm-perf`)

## Session Handoff (Read First)
- **Always read `SESSION_HANDOFF.md` on Turn 1** for current HEAD, build/PGO commands, verified PresentMon v2 baselines, reverted/incompatible changes (DO NOT RE-TRY), and the prioritized next-session queue.

## Build & Git Hygiene
- Keep `main` clean (commit changes before benchmarking) so `kytyGitVersion.h` is not marked `-dirty` and `_PipelineCache` stays enabled.
- Machine-specific tool paths live in the gitignored `TOOLS.local.md` in the repo root — read it before invoking profiling, debugging, or reverse-engineering tools.

## Installed Local Toolchain & When to Use It
Proactively invoke the matching local CLI tool (exact paths in `TOOLS.local.md`) instead of guessing or relying solely on `KYTY_TRACE_*` logs:

| Task / Investigation | Required Tool(s) |
| :--- | :--- |
| Clean FPS / CPU vs. GPU Busy A/B benchmarks (no `KYTY_TRACE_*` overhead) | `presentmon-cli` |
| CPU single-thread / Execution Thread / lock-contention profiling (P-core/E-core aware) | `vtune` + `nsys` (Vulkan + WDDM timeline) |
| Windows `VirtualProtect` TLB shootdowns & page-fault latency | `wpr` + `wpa` / `wpaexporter` |
| Megashader SPIR-V bloat & offline frame replay (without PlayGo boot) | `spirv-cross` (to GLSL), `spirv-dis`, `spirv-opt`, `gfxrecon-capture-vulkan.py` + `gfxrecon-replay` |
| Visual bugs, descriptor/barrier inspection & SASS bottlenecks | `renderdoccmd` / RenderDoc + `ngfx` (NVIDIA Nsight Graphics) |
| Crashes, access violations & multi-thread deadlocks | `procdump64` (minidumps) + `cdb` (call stacks / `!analyze -v`) |
| PS5 `eboot.bin` / `.prx` reverse engineering & `PPSA26344.json` patches | `analyzeHeadless.bat` (Ghidra) or `ghidra-mcp` |
| Fast incremental C++ rebuilds (`clang-cl` / Ninja) | `sccache` (or `ccache`) |
