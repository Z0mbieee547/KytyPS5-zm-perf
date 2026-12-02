# Developer & Agent Instructions (KytyPS5-zm-perf)

## Session Handoff
- Read SESSION_HANDOFF.md for current progress, build/PGO workflow, verified regressions (do not re-try), and active optimization priorities.

## Legal & Clean-Room Hygiene
- Never commit copyrighted game files, firmware, system software, decryption keys, shader dumps, .kyhints files, decompiler output, or addresses/symbols from game executables.
- Never commit proprietary third-party SDK binaries (such as NVIDIA Streamline DLLs; users fetch them separately via Get-NVIDIA-DLSS.cmd).
- Keep upstream GPL-2.0-only (LICENSE) and original Kyty MIT (LICENSES/Kyty-MIT.txt) notices intact.

## Build & Git Hygiene
- Keep main clean (commit changes before final builds/benchmarks) so kytyGitVersion.h is not marked -dirty and _PipelineCache stays enabled.
- Machine-specific local tool paths belong in the gitignored TOOLS.local.md in the repo root.

## Recommended Local Profiling & Debugging Toolchain

| Task / Investigation | Recommended Tool(s) |
| :--- | :--- |
| Clean FPS / CPU vs. GPU Busy A/B benchmarks | presentmon-cli |
| CPU single-thread / Execution Thread / lock-contention profiling | vtune + nsys |
| Windows VirtualProtect TLB shootdowns & page-fault latency | wpr + wpa / wpaexporter |
| SPIR-V inspection & offline Vulkan frame replay | spirv-cross, spirv-dis, spirv-opt, gfxrecon-replay |
| Visual bugs, descriptor/barrier inspection & shader bottlenecks | renderdoccmd / RenderDoc + NVIDIA Nsight Graphics |
| Crashes, access violations & multi-thread deadlocks | procdump64 + cdb |
| Fast incremental C++ rebuilds (clang-cl / Ninja) | sccache (or ccache) |