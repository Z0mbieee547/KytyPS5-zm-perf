#!/usr/bin/env python3
"""Click-through on-screen A/B HUD + live switch + PresentMon + ExecCPU harness for manual playtesting."""
import argparse
import ctypes
import os
import queue
import random
import re
import statistics
import subprocess
import sys
import threading
import time
import tkinter as tk
from pathlib import Path

try:
    import winsound
except ImportError:
    winsound = None

REPO_ROOT = Path(__file__).resolve().parent.parent
LIVE_FILE_DEFAULT = REPO_ROOT / "_Build" / "live.txt"
LOG_FILE_DEFAULT = REPO_ROOT / "_Build" / "bench_live.log"
PM_CLI = Path(r"E:\Tools\PresentMon\presentmon-cli.exe")
PM_OUT_DIR = REPO_ROOT / "_Build" / "presentmon"

# Import PresentMon analyzer from sibling script
sys.path.insert(0, str(REPO_ROOT / "scripts"))
import presentmon_report as pmr  # noqa: E402

MEASURE_RE = re.compile(
    r"LIVE_MEASURE\s+label=(\S+)\s+sec=([\d.]+)\s+frames=(\d+)\s+fps=([\d.]+)\s+"
    r"p50=([\d.]+)ms\s+p95=([\d.]+)ms\s+p99=([\d.]+)ms\s+render_cpu=([-\d.]+)ms"
)
SET_RE = re.compile(r"LIVE_SET\s+(\S+)=(-?\d+)\s+ok=([01])")


def make_clickthrough_noactivate(root):
    """Apply Win32 WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE | WS_EX_TOPMOST."""
    try:
        hwnd = ctypes.windll.user32.GetParent(root.winfo_id())
        if not hwnd:
            hwnd = root.winfo_id()
        GWL_EXSTYLE = -20
        WS_EX_LAYERED = 0x00080000
        WS_EX_TRANSPARENT = 0x00000020
        WS_EX_TOPMOST = 0x00000008
        WS_EX_NOACTIVATE = 0x08000000
        WS_EX_TOOLWINDOW = 0x00000080
        style = ctypes.windll.user32.GetWindowLongW(hwnd, GWL_EXSTYLE)
        style |= WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW
        ctypes.windll.user32.SetWindowLongW(hwnd, GWL_EXSTYLE, style)
    except Exception:
        pass


def beep_async(freq, dur_ms):
    if winsound is None:
        return
    threading.Thread(target=lambda: winsound.Beep(freq, dur_ms), daemon=True).start()


def sample_gpu_while(stop_evt, samples):
    cmd = [
        "nvidia-smi",
        "--query-gpu=utilization.gpu,power.draw,clocks.gr,memory.used",
        "--format=csv,noheader,nounits",
    ]
    while not stop_evt.is_set():
        try:
            out = subprocess.check_output(cmd, text=True, stderr=subprocess.DEVNULL, timeout=2).strip()
            parts = [float(x.strip()) for x in out.split(",")]
            if len(parts) == 4:
                samples.append(parts)
        except Exception:
            pass
        stop_evt.wait(0.5)


def write_live_cmd(live_file, cmd_id, lines):
    tmp = live_file.with_suffix(".tmp")
    tmp.write_text(f"id {cmd_id}\n" + "\n".join(lines) + "\n", encoding="utf-8")
    os.replace(tmp, live_file)


def start_presentmon(csv_path, duration_sec):
    PM_OUT_DIR.mkdir(parents=True, exist_ok=True)
    if not PM_CLI.exists():
        return None
    if csv_path.exists():
        try:
            csv_path.unlink()
        except OSError:
            pass
    cmd = [
        str(PM_CLI),
        "--process_name", "kyty_emulator.exe",
        "--timed", str(max(1, int(round(duration_sec)))),
        "--output_file", str(csv_path),
        "--terminate_after_timed",
        "--no_console_stats",
    ]
    return subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def run_single_window(hud_q, live_file, log_file, cmd_id, switch, val, label, display_title, color_bg,
                      prompt_text, measure_sec, settle_sec, use_beep, tag, info_line=""):
    # 1. Settle phase
    if switch is not None:
        write_live_cmd(live_file, cmd_id, [f"set {switch} {val}"])
        cmd_id += 1
    if use_beep:
        beep_async(520, 90)
    t_end = time.time() + settle_sec
    while True:
        rem = t_end - time.time()
        if rem <= 0:
            break
        hud_q.put((
            "UPDATE",
            f"SETTLE -> {display_title}  |  {rem:0.1f}s",
            info_line,
            f"NEXT: {prompt_text}",
            "Reset position/camera now — recording starts when HUD turns BLUE/GREEN",
            "#B45309",
        ))
        time.sleep(0.1)

    # 2. Active measurement phase
    start_pos = log_file.stat().st_size if log_file.exists() else 0
    pm_csv = PM_OUT_DIR / f"hud_{tag}_{label}.csv"
    pm_proc = start_presentmon(pm_csv, measure_sec)

    lines = []
    if switch is not None:
        lines.append(f"set {switch} {val}")
    lines.append(f"measure {measure_sec:.2f} {label}")
    write_live_cmd(live_file, cmd_id, lines)
    cmd_id += 1

    if use_beep:
        beep_async(880 if label.startswith("B") else 660, 140)

    gpu_samples, stop_evt = [], threading.Event()
    gt = threading.Thread(target=sample_gpu_while, args=(stop_evt, gpu_samples), daemon=True)
    gt.start()

    t_start = time.time()
    deadline = t_start + measure_sec + 12.0
    found_measure, found_set = None, None
    try:
        while time.time() < deadline:
            rem = max(0.0, measure_sec - (time.time() - t_start))
            hud_q.put((
                "UPDATE",
                f"RECORDING  {display_title}  |  {rem:0.1f}s",
                info_line,
                f"DO NOW: {prompt_text}",
                "Keep movement identical between A & B for a clean comparison",
                color_bg,
            ))
            if log_file.exists():
                with open(log_file, "r", encoding="utf-8", errors="ignore") as f:
                    f.seek(start_pos)
                    chunk = f.read()
                if switch is not None and found_set is None:
                    for m in SET_RE.finditer(chunk):
                        if m.group(1).lower() == switch.lower() and int(m.group(2)) == int(val):
                            found_set = int(m.group(3))
                for m in MEASURE_RE.finditer(chunk):
                    if m.group(1) == label:
                        found_measure = {
                            "label": label,
                            "val": val,
                            "sec": float(m.group(2)),
                            "frames": int(m.group(3)),
                            "fps": float(m.group(4)),
                            "p50": float(m.group(5)),
                            "p95": float(m.group(6)),
                            "p99": float(m.group(7)),
                            "render_cpu": float(m.group(8)),
                        }
                        break
                if found_measure is not None:
                    break
            time.sleep(0.1)
    finally:
        stop_evt.set()
        gt.join(timeout=2.0)
        if pm_proc is not None:
            try:
                pm_proc.wait(timeout=15)
            except subprocess.TimeoutExpired:
                pm_proc.kill()

    if switch is not None and found_set != 1:
        raise RuntimeError(f"LIVE_SET failed for {switch}={val} (ok={found_set})")
    if found_measure is None:
        raise RuntimeError(f"Timed out waiting for LIVE_MEASURE label={label}")

    found_measure["gpu_util"] = statistics.mean(x[0] for x in gpu_samples) if gpu_samples else 0.0
    found_measure["gpu_w"] = statistics.mean(x[1] for x in gpu_samples) if gpu_samples else 0.0
    found_measure["gpu_mhz"] = statistics.mean(x[2] for x in gpu_samples) if gpu_samples else 0.0
    found_measure["vram_mib"] = statistics.mean(x[3] for x in gpu_samples) if gpu_samples else 0.0
    found_measure["pm_csv"] = pm_csv if pm_csv.exists() else None
    found_measure["pm"] = None
    if found_measure["pm_csv"]:
        try:
            rows = pmr.load_presentmon_rows(found_measure["pm_csv"], "kyty_emulator")
            found_measure["pm"] = pmr.analyze(rows)
        except Exception:
            found_measure["pm"] = None
    return found_measure, cmd_id


def print_window_row(r):
    pm = r.get("pm")
    pm_str = ""
    if pm:
        gb = f"{pm['gpu_busy_avg']:5.2f}ms" if pm["gpu_busy_avg"] is not None else "  n/a"
        pm_str = (
            f" | PM: 1%={pm['low1']:5.2f} 0.1%={pm['low01']:5.2f} "
            f"hitch={pm['hitches_2x']:2d}(worst={pm['worst_hitch']:5.1f}ms) "
            f"jit95={pm['jitter_p95']:4.1f}ms GPUBusy={gb}"
        )
    print(
        f"  {r['label']:8s} (val={r['val']}) | {r['fps']:6.2f} FPS | "
        f"p50={r['p50']:5.2f} p95={r['p95']:5.2f} p99={r['p99']:5.2f} | "
        f"ExecCPU={r['render_cpu']:5.2f}ms | GPU={r['gpu_util']:4.1f}% {r['gpu_w']:5.1f}W {r['gpu_mhz']:4.0f}MHz{pm_str}",
        flush=True,
    )


def aggregate_bucket(rows):
    tf = sum(r["frames"] for r in rows)
    ts = sum(r["sec"] for r in rows)
    fps = tf / ts if ts > 0 else 0.0
    pm_rows = []
    for r in rows:
        if r.get("pm_csv") and r["pm_csv"].exists():
            try:
                pm_rows.extend(pmr.load_presentmon_rows(r["pm_csv"], "kyty_emulator"))
            except Exception:
                pass
    return {
        "fps": fps,
        "avg_ms": 1000.0 / fps if fps > 0 else 0.0,
        "p50": statistics.mean(r["p50"] for r in rows),
        "p95": statistics.mean(r["p95"] for r in rows),
        "p99": statistics.mean(r["p99"] for r in rows),
        "render_cpu": statistics.mean(r["render_cpu"] for r in rows),
        "gpu_util": statistics.mean(r["gpu_util"] for r in rows),
        "gpu_w": statistics.mean(r["gpu_w"] for r in rows),
        "gpu_mhz": statistics.mean(r["gpu_mhz"] for r in rows),
        "min_fps": min(r["fps"] for r in rows),
        "max_fps": max(r["fps"] for r in rows),
        "pm": pmr.analyze(pm_rows) if pm_rows else None,
    }


def worker_thread(args, hud_q):
    live_file, log_file = Path(args.live_file), Path(args.log)
    if not log_file.exists():
        hud_q.put(("ERROR", f"Log not found: {log_file} (launch game with scripts/launch_bench.ps1 first)"))
        return

    round_prompts = [p.strip() for p in args.round_prompts.split("|") if p.strip()] if args.round_prompts else []
    def prompt_for_round(rnd):
        if round_prompts:
            return round_prompts[min(rnd - 1, len(round_prompts) - 1)]
        return args.prompt

    info_line = f"Switch: {args.switch}  |  Metric: {args.metric}"
    cmd_id = int(time.time()) % 1000000
    try:
        if args.sweep:
            vals = [int(v.strip()) for v in args.sweep.split(",") if v.strip()]
            results_by_val = {v: [] for v in vals}
            print(f"\n=== MANUAL LIVE SWEEP: {args.switch} in {vals} ({args.rounds} rounds x {args.seconds:.1f}s) ===", flush=True)
            for rnd in range(1, args.rounds + 1):
                rnd_prompt = prompt_for_round(rnd)
                for idx, v in enumerate(vals):
                    label = f"V{v}_R{rnd}"
                    title = f"ROUND {rnd}/{args.rounds} — {args.switch}={v}" if not args.blind else f"ROUND {rnd}/{args.rounds} — PHASE {idx + 1}"
                    color = "#1D4ED8" if idx == 0 else "#15803D"
                    r, cmd_id = run_single_window(
                        hud_q, live_file, log_file, cmd_id, args.switch, v, label, title, color,
                        rnd_prompt, args.seconds, args.settle, not args.no_beep, args.tag, info_line
                    )
                    print_window_row(r)
                    results_by_val[v].append(r)
            print("\n=== SWEEP SUMMARY ===", flush=True)
            for v in vals:
                agg = aggregate_bucket(results_by_val[v])
                pm_s = f" | 1%={agg['pm']['low1']:.2f} 0.1%={agg['pm']['low01']:.2f} hitches={agg['pm']['hitches_2x']}" if agg["pm"] else ""
                print(f"  {args.switch}={v:<4d} | {agg['fps']:6.2f} FPS ({agg['avg_ms']:5.2f}ms) | ExecCPU={agg['render_cpu']:5.2f}ms | p99={agg['p99']:5.2f}ms{pm_s}", flush=True)
        else:
            # Standard A/B alternating (optionally blind)
            order = [("A", args.val_a, "#1D4ED8"), ("B", args.val_b, "#15803D")]
            if args.blind and random.choice([True, False]):
                order.reverse()
            rows_a, rows_b = [], []
            print(f"\n=== MANUAL LIVE A/B: {args.switch} (A={args.val_a} vs B={args.val_b}, {args.rounds}x{args.seconds:.1f}s, blind={args.blind}) ===", flush=True)
            for rnd in range(1, args.rounds + 1):
                rnd_prompt = prompt_for_round(rnd)
                for p_idx, (tag_ab, val, color) in enumerate(order, start=1):
                    label = f"{tag_ab}{rnd}"
                    if args.blind:
                        title = f"ROUND {rnd}/{args.rounds} — PHASE {p_idx}"
                        hud_color = "#1D4ED8" if p_idx == 1 else "#0F766E"
                    else:
                        role = "BASELINE" if tag_ab == "A" else "CANDIDATE"
                        title = f"ROUND {rnd}/{args.rounds}  {tag_ab}{rnd}: {role} ({val})"
                        hud_color = color
                    r, cmd_id = run_single_window(
                        hud_q, live_file, log_file, cmd_id, args.switch, val, label, title, hud_color,
                        rnd_prompt, args.seconds, args.settle, not args.no_beep, args.tag, info_line
                    )
                    print_window_row(r)
                    (rows_a if tag_ab == "A" else rows_b).append(r)

            sa, sb = aggregate_bucket(rows_a), aggregate_bucket(rows_b)
            clk_drift = abs(sb["gpu_mhz"] - sa["gpu_mhz"])
            print("\n" + "=" * 96, flush=True)
            if args.blind:
                print(f"  BLIND REVEAL : Phase 1 was {order[0][0]}({order[0][1]}), Phase 2 was {order[1][0]}({order[1][1]})", flush=True)
            print(f"  A({args.val_a}) | {sa['fps']:6.2f} FPS ({sa['avg_ms']:5.2f}ms) | p50={sa['p50']:5.2f} p95={sa['p95']:5.2f} p99={sa['p99']:5.2f} | ExecCPU={sa['render_cpu']:5.2f}ms | GPU={sa['gpu_util']:4.1f}% {sa['gpu_mhz']:4.0f}MHz", flush=True)
            print(f"  B({args.val_b}) | {sb['fps']:6.2f} FPS ({sb['avg_ms']:5.2f}ms) | p50={sb['p50']:5.2f} p95={sb['p95']:5.2f} p99={sb['p99']:5.2f} | ExecCPU={sb['render_cpu']:5.2f}ms | GPU={sb['gpu_util']:4.1f}% {sb['gpu_mhz']:4.0f}MHz", flush=True)
            dfps = sb["fps"] - sa["fps"]
            dpct = (dfps / sa["fps"] * 100.0) if sa["fps"] > 0 else 0.0
            dcpu = sb["render_cpu"] - sa["render_cpu"]
            strict = sb["min_fps"] > sa["max_fps"]
            print(f"  DELTA | {dfps:+6.2f} FPS ({dpct:+5.2f}%) | ExecCPU {dcpu:+5.2f}ms | STRICT (every B > A): {'PASS' if strict else 'FAIL'}", flush=True)
            if clk_drift > 75.0:
                print(f"  WARN [CLOCK GUARD]: GPU clock drifted {clk_drift:.0f} MHz between A and B — check thermals!", flush=True)
            if sa["pm"] and sb["pm"]:
                pmr.print_compare(sa["pm"], sb["pm"])
        if not args.no_beep:
            beep_async(1046, 180)
        hud_q.put(("DONE", "A/B COMPLETE — Check terminal"))
    except Exception as exc:
        hud_q.put(("ERROR", str(exc)))


def main():
    ap = argparse.ArgumentParser(description="Live click-through on-screen A/B HUD for manual playtesting.")
    ap.add_argument("--switch", required=True, help="Common::LiveSwitch name to toggle")
    ap.add_argument("--val-a", type=int, default=0, help="Baseline value A (default: 0)")
    ap.add_argument("--val-b", type=int, default=1, help="Candidate value B (default: 1)")
    ap.add_argument("--sweep", help="Optional comma-separated values for 1-boot live sweep (e.g. 0,8,16,24)")
    ap.add_argument("--rounds", type=int, default=3, help="Number of A/B rounds (default: 3)")
    ap.add_argument("--seconds", type=float, default=10.0, help="Seconds per window (default: 10)")
    ap.add_argument("--settle", type=float, default=3.0, help="Settle/reset countdown seconds between windows (default: 3)")
    ap.add_argument("--prompt", default="Perform the agreed camera pan / movement", help="Short movement cue shown on HUD")
    ap.add_argument("--round-prompts", default="", help="Pipe-separated per-round movement cues (e.g. 'Standing|Pan L/R|Pan L/R')")
    ap.add_argument("--metric", default="ExecCPU (ms/f) & p99", help="Primary pass/fail metric shown on HUD")
    ap.add_argument("--blind", action="store_true", help="Hide A/B identity on HUD until run finishes")
    ap.add_argument("--no-beep", action="store_true", help="Disable audio cue on phase switch")
    ap.add_argument("--tag", default="manual", help="Filename tag for PresentMon CSVs")
    ap.add_argument("--live-file", default=str(LIVE_FILE_DEFAULT))
    ap.add_argument("--log", default=str(LOG_FILE_DEFAULT))
    args = ap.parse_args()

    hud_q = queue.Queue()
    root = tk.Tk()
    root.overrideredirect(True)
    root.attributes("-topmost", True)
    root.attributes("-alpha", 0.90)

    w, h = 580, 142
    sw = root.winfo_screenwidth()
    root.geometry(f"{w}x{h}+{sw - w - 24}+24")

    frame = tk.Frame(root, bg="#1F2937", bd=2, relief="solid")
    frame.pack(fill="both", expand=True)
    lbl_title = tk.Label(frame, text="STARTING A/B HUD...", fg="#FFFFFF", bg="#1F2937", font=("Segoe UI", 13, "bold"))
    lbl_title.pack(pady=(8, 2))
    lbl_info = tk.Label(frame, text=f"Switch: {args.switch}  |  Metric: {args.metric}", fg="#D1D5DB", bg="#1F2937", font=("Segoe UI", 9))
    lbl_info.pack(pady=(0, 4))
    lbl_action = tk.Label(frame, text=args.prompt, fg="#FEF08A", bg="#1F2937", font=("Segoe UI", 11, "bold"), wraplength=556)
    lbl_action.pack(pady=(0, 4))
    lbl_tip = tk.Label(frame, text="Waiting for first window...", fg="#E5E7EB", bg="#1F2937", font=("Segoe UI", 9))
    lbl_tip.pack(pady=(0, 6))

    root.update_idletasks()
    make_clickthrough_noactivate(root)

    t = threading.Thread(target=worker_thread, args=(args, hud_q), daemon=True)
    t.start()

    def poll():
        try:
            while True:
                msg = hud_q.get_nowait()
                kind = msg[0]
                if kind == "UPDATE":
                    _, title, info, action, tip, bg = msg
                    frame.config(bg=bg)
                    lbl_title.config(text=title, bg=bg)
                    lbl_info.config(text=info, bg=bg)
                    lbl_action.config(text=action, bg=bg)
                    lbl_tip.config(text=tip, bg=bg)
                elif kind == "DONE":
                    frame.config(bg="#065F46")
                    lbl_title.config(text=msg[1], bg="#065F46")
                    lbl_info.config(text=f"Switch: {args.switch} finished", bg="#065F46")
                    lbl_action.config(text="Check terminal / chat for A/B verdict", bg="#065F46")
                    lbl_tip.config(text="Closing HUD in 2s...", bg="#065F46")
                    root.after(2000, root.destroy)
                    return
                elif kind == "ERROR":
                    print(f"ERROR: {msg[1]}", file=sys.stderr, flush=True)
                    frame.config(bg="#991B1B")
                    lbl_title.config(text="A/B ERROR — Check terminal", bg="#991B1B")
                    lbl_info.config(text="", bg="#991B1B")
                    lbl_action.config(text=msg[1][:75], bg="#991B1B")
                    lbl_tip.config(text="Closing HUD in 3s...", bg="#991B1B")
                    root.after(3000, root.destroy)
                    return
        except queue.Empty:
            pass
        root.after(80, poll)

    root.after(80, poll)
    root.mainloop()


if __name__ == "__main__":
    main()
