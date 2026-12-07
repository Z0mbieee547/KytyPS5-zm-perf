# Workflow 02: Build, Unit Tests & Install Sync

1. **Keep git clean before final builds:** Commit changes so `kytyGitVersion.h` is not `-dirty` and `_PipelineCache` remains valid.
2. **Clean ThinLTO relink rule:** If `CMakeLists.txt` flags OR any core header struct layout (e.g., `graphicContext.h`) changed, delete BOTH `_Build\windows\CMakeFiles\kyty_emulator.dir` AND `_Build\windows\lto_cache` (and `common\CMakeFiles\common.dir` if `common` headers changed) before rebuilding.
3. **Build with ThinLTO + PGO:** Use `_Build/windows/pgo/yotei-zm-perf-v5.profdata` via `clang-cl` / Ninja (run long builds via detached `.cmd` + `Start-Process -WindowStyle Hidden` and poll logs).
4. **Run unit tests:** Confirm all unit tests pass (11/11 baseline, plus any new regression test).
5. **Sync binaries:** Copy freshly built `kyty_emulator.exe` (and `launcher.exe` if modified) to BOTH `_Build\windows\` and `_Build\windows\install\`.