# `exec_bind` & `exec_record` Optimization Plan (`KytyPS5-exec-exp` / `exp/exec-rewrite-phase0`)

> **STATUS: PHASE 0 DIAGNOSTICS COMPLETE — ACTIVE TARGETED `Common::LiveSwitch` OPTIMIZATION LOOP (Dec 30 2026)**
> **ACTIVE WORKSPACE:** `E:\Emulator\KytyPS5-exec-exp` (branch `exp/exec-rewrite-phase0`, pushed to `github/exp/exec-rewrite-phase0`). Primary repo `E:\Emulator\KytyPS5-zm-perf` stays untouched until Workflow 03 Boot 2 passes.

> **MANDATORY AGENT CONTRACT (Read Before Every Task):**
> 1. **Always read `Tried_Tested.md` first** before proposing, creating, or modifying any code in this plan.
> 2. **Always update `Tried_Tested.md`** AND this plan doc after every tested, kept, opt-in, or reverted experiment.
> 3. **Manual Playtesting Only (`docs/workflows/03_ab_test_and_log_check.md`):** Never auto-click Continue or drive the game with a virtual gamepad. Always give the 2–3 line Pre-Test Brief, notify the user to manually load into in-game gameplay, and run `scripts/live_ab_hud.py` once ready.
> 4. **Never benchmark `-dirty` builds:** Commit cleanly before building/benchmarking so `KYTY_GIT_HASH` never ends with `-dirty`.
> 5. **Wipe ThinLTO cache on core header edits:** After modifying `graphicContext.h`, `hardwareContext.h`, `pm4.h`, `bindlessTable.h`, or `pipelineCache.h`, wipe **both** `_Build\windows\CMakeFiles\kyty_emulator.dir` AND `_Build\windows\lto_cache`.
> 6. **One test at a time:** Never overlap builds or emulator runs.
> 7. **Diagnose before reverting a `FAIL`:** Before reverting any failed/flat experiment, first verify whether the delta is a fixable implementation flaw that can still hit the planned target gain; iterate on it if fixable, and revert/move on only if the core hypothesis itself is capped or non-viable.

---

## 1. Verified Ground-Truth Diagnostics (`c04c7098`, Dec 30 2026)

- **Target Hardware:** Windows 11 | Intel Core Ultra 7 270K Plus (8P + 16E, 24 threads) | 32 GB RAM | NVIDIA GeForce RTX 5070 12 GB VRAM
- **Workload:** *Ghost of Yōtei* (`PPSA26344`), 1440p, RTGI off, DLSS FG off.
- **Key Phase 0 Findings (`c04c7098` `FrameProfile` + `KYTY_TRACE_SLOW_FRAMES=1`):**
  1. **`commands=18.87 ms/f` was a timer artifact:** `ChunkLead::NoteIdle` (`graphicsRun.cpp:1038`) misattributed `WaitForOperations()` sleeps whenever a tiny `DeferLabel` ran. Real `RunCommands()` is only **`0.6–1.0 ms/f`**, while `exec_wait_ops` (`WaitForOperations()`) is **`15.5–16.9 ms/f`** (5–9 gaps/frame of `~2.2–2.7 ms` waiting on game CPU / GPU sync).
  2. **`ResolveThread` is NOT starving `ExecutionThread`:** `resolve_work = 23.31 ms/f` is **`90.7%` `resolve_push = 21.15 ms/f`** (queue backpressure waiting for `ExecutionThread` to drain `m_resolved`), while `resolve_slot = 0.57 ms`, `resolve_tables = 0.35 ms`, `resolve_variant = 0.03 ms`.
  3. **`ExecutionThread` active CPU (`~31.0 ms/f` in a `50.0 ms` / `20.0 FPS` standing frame):**
     - **`exec_bind = 17.90 ms/f`** (`exec_bind_dispatch=6.80`, `exec_bind_draw=5.48`, `exec_stage_res=4.14`, `exec_write_desc=1.47`):
       - `RebindBuffers`: **`~8.7–9.2 ms/f`** (`NoteObtainedWrite` `WR` `~3.4 ms/f`, `srt_gpu_word_addrs` `~1.95 ms/f`, `RO_CLEAN` `~0.75 ms/f`).
       - `PrepareBindingsToday`: **`~5.6–6.2 ms/f`** (includes `bindless = 1.2–2.3 ms/f`).
       - `PrepareBda`: **`~2.2–2.3 ms/f`** (~3,400 calls/f, ~6,800 mutex locks/f in `MapTimeInstall`/`ApplyFallbackMaps`, `18.4` `RegionPass` syncs/f).
       - `PageManager` `protect`: **`~2.1–2.4 ms/f`** (~950 `VirtualProtect` calls/f).
     - **`exec_record = 12.32 ms/f`**:
       - `exec_adopt`: **`4.60 ms/f`** (`ReadsUnchangedFast` in `ResourceMaterialization.cpp:3064`).
       - `exec_target_memo`: **`1.81 ms/f`**.
       - `exec_vk_cmd`: **`1.11 ms/f`**, `exec_rt`: **`1.08 ms/f`**, `exec_vk_dispatch`: **`0.34 ms/f`**, `exec_pipeline`: **`0.26 ms/f`**, unlabeled remainder `~3.1 ms/f`.
     - **`exec_check_ahead = 0.72 ms/f`**.

---

## 2. Experiment Ledger & Development Progress

| # | Switch / Experiment | Commit | Target Bucket | Result & Metrics | Status |
| :--- | :--- | :--- | :--- | :--- | :--- |
| 0 | `FrameProfile` decomposition (`exec_adopt`, `exec_target_memo`, `resolve_slot`, `resolve_push`, `exec_wait_ops`) | `c04c7098` | Diagnostics | Proved `resolve_push=21.15 ms`, `exec_wait_ops=16.93 ms`, `exec_adopt=4.60 ms` | **KEPT** |
| 1 | `perf_page_write_memo` (4 KiB single-page L2 write memo in `ObtainBufferPath`) | `50123da5` (reverted `72afc40f`) | `exec_bind` (`rebind_buf` `WR`) | `A(0) 20.00 FPS (cpu 40.94 ms)` vs `B(1) 20.07 FPS (cpu 41.73 ms)`, `+0.33%`, strict gate FAIL | **REVERTED** |
| 2A | `perf_bda_lockfree_fallback` (`bufferCache.h/.cpp` atomic `has_ready`/`has_pending` fast-path) | `d0401970` (promoted default=1) | `PrepareBda` (`ApplyFallbackMaps` / `MapTimeInstall`) | **Manual pan (`live_ab_hud.py` 3×8s):** `+1.54 FPS (+9.74%)`, `ExecCPU -5.05 ms`, `p99 -2.25 ms`, hitches `1 -> 0`. **Standing (`bench_ab.py` 3×5s):** `ExecCPU 49.91 -> 48.28 ms (-1.63 ms / -3.27%)`, `p99 -5.95 ms`, every B beat A (`exec_bind -0.40`, `exec_record -0.23`, `resolve_work -0.89`) | **KEPT (default=1)** |
| 2B | `perf_write_tick_fast` (`InsertTickRangeJoined` right-extend fast-path) | `d0401970` (reverted) | `NoteObtainedWrite` (`3.4 ms`) | `live_ab_hud.py` 3×8s: `-0.08 FPS (-0.51%)`, `ExecCPU +0.31 ms`, `p99 +11.3 ms` — FAIL / NOISE | **REVERTED** |
| 2C | `perf_srt_words_fast` (`ResolveSrtWords` direct span) | `d0401970` (reverted) | `srt_gpu_word_addrs` (`1.95 ms`) | `live_ab_hud.py` 3×8s: standing flat (`18.25 -> 18.25`), aggregate `+0.82%`, `ExecCPU -0.78 ms` — FAIL / NOISE | **REVERTED** |
| 3 | `perf_fv_region_epoch` v1 (`d546a29c`) -> v2 (`83ae4693`, miss-only re-promotion) | `83ae4693` (reverted after ceiling proof) | `exec_record` (`exec_adopt`) | v1 regressed `exec_adopt +0.73 ms`; v2 fixed the regression (`21.67 -> 22.13 FPS`, `cpu -0.29 ms`, `p99 -7.39 ms` standing) but proved `t_fv_cache` false-invalidation ceiling is only **`-0.06 ms/f`** (`exec_adopt 3.72 -> 3.67 ms`) — below promotion floor | **REVERTED (capped)** |
| 4 | `exec_adopt` (`5.93 ms/f`) & `exec_bind` (`21.70 ms/f`) Tracy / `DiagAdoptAssume` breakdown + `exec_wait_ops` (`18.08 ms/f`) audit | *Next* | `exec_bind` (`21.70 ms`), `exec_wait_ops` (`18.08 ms`), `exec_adopt` (`5.93 ms`) | Measure exact `FastVerifyLoggedReads` vs `ProgramCache::Adopt` split and `exec_bind` sub-functions before next patch | **NEXT** |

---

## 3. Verified Codebase Invariants & Do-Not-Repeat Guardrails

- **Do NOT expand `g_obtain_memo` / `g_write_memo` to 64K entries** (Step 4A `8.7 MiB` L3 thrash) or add front-end single-page write memos (`50123da5` flat).
- **Do NOT use `MEM_WRITE_WATCH` / `GetWriteWatch`** on PS5 `MapViewOfFile3` section views (OS impossible).
- **Do NOT batch/narrow `Image::Transit` barriers** (Step 6A-1 regressed `-5.98%`).
- **Do NOT hard-pin Execution/Resolve threads to P-cores** (keep only `KYTY_SHADER_BG_ECORES=1`).
- **Do NOT move `TableSet` lookup to helpers or lower `PlanMargin` to 16** (Step 6C regressed).
- **Workflow 03 Promotion Gate:** `>= 3%` or `>= 1.0 ms` gain on primary metric (`render_cpu` / `ExecCPU` / `exec_bind` / `exec_record`), `0` `p99` regression, VRAM `< 10.0 GiB`, clean manual feel & visuals.
