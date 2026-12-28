# Workflow 02: Build, Unit Tests & Install Sync

1. **Keep git clean before final builds:** Commit changes so `kytyGitVersion.h` is not `-dirty` and `_PipelineCache\PPSA26344.bin` remains enabled.
2. **Clean ThinLTO relink rule:** If `CMakeLists.txt` flags OR any core header struct layout (e.g., `graphicContext.h`) changed, delete BOTH `_Build\windows\CMakeFiles\kyty_emulator.dir` AND `_Build\windows\lto_cache` (and `common\CMakeFiles\common.dir` if `common` headers changed) before rebuilding.
3. **Build with ThinLTO + PGO:** Use the latest verified PGO profile (currently `_Build/windows/pgo/yotei-zm-perf-v11.profdata`) via `clang-cl` / Ninja (`sccache` enabled). Run long builds via Computer Use MCP `ps_start` + `ps_poll` (or a detached background PowerShell job) so the session never hits HTTP/tunnel timeouts.
4. **Run unit tests:** Confirm `gpu_pipeline_tests.exe` and all unit tests pass (plus any new regression test).
5. **Sync binaries:** Copy freshly built `kyty_emulator.exe` (and `launcher.exe` if modified) to BOTH `_Build\windows\` and `_Build\windows\install\`.
