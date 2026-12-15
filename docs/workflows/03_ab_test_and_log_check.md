# Workflow 03: Same-Process A/B Test & Log Gate

Before keeping any optimization on `perf/phase2-memmap` or `main`:

1. **Launch cleanly with `scripts/launch_bench.ps1`:**
   - Uses `--vblank-frequency 120`, `--no-splash --skip-notice-screen`, `KYTY_DLSS_FG=0`, `KYTY_LIVE_FILE` enabled, and **zero** trace flags.
   - Load into a fixed standing spot and go hands-off the controller.
2. **Run same-process alternating `A -> B -> A -> B` via `scripts/bench_ab.py`:**
   - Baseline: `python scripts/bench_ab.py --baseline --rounds 3 --seconds 8` (plus `--spin` for deterministic right-stick pan via `pad` override).
   - Switch A/B: `python scripts/bench_ab.py --switch <name> --rounds 3 --seconds 8` (and re-verify with `--spin`).
   - Recorded-route A/B (heavy + light areas): record once via `python scripts/bench_ab.py --record _Build/routes/yotei_route.pad --seconds 15`, then replay identically on every A/B window via `--replay _Build/routes/yotei_route.pad`.
   - Cross-boot tests: back up/restore save slot with `--save-backup` / `--save-restore` (SHA-256 verified).
3. **Mandatory Pass/Fail Gates:**
   - Log confirms `LIVE_SET <name>=<val> ok=1` on every flip.
   - **Every `B` window must beat every `A` window** (no overlapping ranges).
   - Continuous 2 Hz `nvidia-smi` GPU % and watts collected *during* each window (never a 1-shot post-run poll).
   - `0` `ErrorDeviceLost` / `FATAL_FRAMES` / `FAULT_PAGE`, VRAM `< 10.0 GiB`, RAM `< 26 GB`, zero visual artifacts.
4. **Record the outcome in `Tried_Tested.md`** with commit hash, touched functions/references, exact A/B window metrics + live GPU %, root cause, and retry condition.
