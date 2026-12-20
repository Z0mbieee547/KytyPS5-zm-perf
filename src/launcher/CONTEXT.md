# Subsystem Context: Qt Launcher UI, Presets & Updater

> Check root `Tried_Tested.md` before changing default env vars or presets.

## Key Files
- `include/configuration.h`, `src/configurationEditDialog.cpp`, `forms/configuration_edit_dialog.ui`, `forms/main_dialog.ui` — Global and per-game settings UI, including **Skip Sony intro** (`skip_sony_intro` -> `--no-splash --skip-notice-screen`, `c71b35c6`), PC-style Graphics Quality presets (`1007d5db`), clean Screen + Render resolution controls (`41abbeea`, DLSS SR removed), NVIDIA Reflex (`4879d759`), AMD FSR Frame Generation (`c8fd5d0f`), and pinned live VRAM meter in the header banner (`fb08b81a`).
- `src/mainDialog.cpp` — Main UI, `GameEnvironment()`, `Apply Recommended Settings` presets, hardware auto-tune (`auto_tuned_v1`), `KYTY_SSD_TEMP_CACHE_MB` & `KYTY_PERF_SHADER_REUSE_MB` controls, windowed-mode usable-bounds clamping, and env-var cleanup (`7d16d2c1`).
- `src/updateChecker.cpp` — GitHub Releases check + in-place Windows updater (`b49d1ade`, hardened semantic-version comparison in `923c826b`; preserves `_SaveData`, `_PipelineCache`, `_Logs`, `Kyty.ini`, `streamline`, `fsr`, `_Patches`).

## Hard Invariants (Verify All Callers Before Editing)
1. **Respect manual overrides (`1c600aa7`, `7d16d2c1`):** Never overwrite existing user `Kyty.ini` edits or pre-set environment variables on launch, and explicitly clear disabled toggle env vars when unchecked.
2. **Preserve install parity:** After building `launcher.exe` or `kyty_emulator.exe`, sync BOTH into `_Build\windows\` and `_Build\windows\install\` (and verify Windows Defender clean on `launcher.exe`). Qt toolchain lives at `_Build\toolchain\Qt\6.10.3\msvc2022_64`.
3. **RAM safety on 32 GB PCs:** Keep recommended `KYTY_PERF_SHADER_REUSE_MB` at `2048-4096 MiB` (never `8192-12288 MiB`).
4. **Never commit proprietary DLLs:** NVIDIA Streamline (`Get-NVIDIA-DLSS.cmd`) and AMD FidelityFX (`Get-AMD-FSR.cmd`) DLLs are fetched by users at setup time, never committed to git.
