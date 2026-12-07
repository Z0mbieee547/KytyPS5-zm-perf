# Subsystem Context: Qt Launcher UI, Presets & Updater

> Check root `Tried_Tested.md` before changing default env vars or presets.

## Key Files
- `src/mainDialog.cpp` — Main UI, `GameEnvironment()`, `Apply Recommended Settings` presets, hardware auto-tune (`auto_tuned_v1`), `KYTY_SSD_TEMP_CACHE_MB` & `KYTY_PERF_SHADER_REUSE_MB` controls.
- `src/updateChecker.cpp` — GitHub Releases check + in-place Windows updater (`b49d1ade`, preserves `_SaveData`, `_PipelineCache`, `_Logs`, `Kyty.ini`, `streamline`, `_Patches`).

## Hard Invariants (Verify All Callers Before Editing)
1. **Respect manual overrides (`1c600aa7`):** Never overwrite existing user `Kyty.ini` edits or pre-set environment variables on launch.
2. **Preserve install parity:** After building `launcher.exe` or `kyty_emulator.exe`, sync BOTH into `_Build\windows\` and `_Build\windows\install\` (and verify Windows Defender clean on `launcher.exe`).
3. **RAM safety on 32 GB PCs:** Keep recommended `KYTY_PERF_SHADER_REUSE_MB` at `2048–4096 MiB` (never `8192–12288 MiB`) so Windows does not thrash the pagefile during heavy area transitions.
4. **Never commit proprietary DLLs:** NVIDIA Streamline DLLs are fetched by users via `Get-NVIDIA-DLSS.cmd`, never committed to git.