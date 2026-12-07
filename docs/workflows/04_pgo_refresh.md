# Workflow 04: Refreshing the PGO Profile (Run Last)

Only refresh the PGO profile **after** all code changes are finalized and verified clean on `main`:

1. Build an instrumented `kyty_emulator.exe` (`-fprofile-generate`).
2. Play a representative 2–3 minute loop covering heavy village/inn draws, open-field camera pans, and area transitions.
3. Merge raw `.profraw` files with `llvm-profdata merge` into `_Build\windows\pgo\yotei-zm-perf-vX.profdata`.
4. Update `CMakeLists.txt` if the profile filename changed, delete `_Build\windows\CMakeFiles\kyty_emulator.dir` for a clean ThinLTO relink, rebuild `kyty_emulator.exe`, sync to `_Build\windows\` and `_Build\windows\install\`, and verify zero PGO hash-mismatch warnings in the build log.