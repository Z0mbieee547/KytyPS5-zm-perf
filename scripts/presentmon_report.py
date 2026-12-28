#!/usr/bin/env python3
"""PresentMon 2.6.0 CSV stutter, hitch, jitter, GPU-Busy, and A/B comparator."""
import argparse
import csv
import math
import statistics
import sys
from pathlib import Path


def _pick_col(fieldnames, candidates):
    lower = {f.strip().lower(): f for f in fieldnames}
    for c in candidates:
        if c.lower() in lower:
            return lower[c.lower()]
    return None


def _percentile(sorted_vals, pct):
    if not sorted_vals:
        return 0.0
    k = (len(sorted_vals) - 1) * (pct / 100.0)
    f = math.floor(k)
    c = math.ceil(k)
    if f == c:
        return sorted_vals[int(k)]
    return sorted_vals[f] * (c - k) + sorted_vals[c] * (k - f)


def _low_fps(sorted_ft_ms, low_pct):
    """Mean frametime of the slowest `low_pct`% of frames, converted to FPS."""
    if not sorted_ft_ms:
        return 0.0
    n = max(1, int(math.ceil(len(sorted_ft_ms) * (low_pct / 100.0))))
    worst = sorted_ft_ms[-n:]
    mean_ms = statistics.mean(worst)
    return (1000.0 / mean_ms) if mean_ms > 0 else 0.0


def load_presentmon_rows(csv_path, process_filter=None):
    rows = []
    with open(csv_path, "r", encoding="utf-8", errors="ignore", newline="") as f:
        reader = csv.DictReader(f)
        if not reader.fieldnames:
            raise ValueError(f"Empty CSV: {csv_path}")
        col_app = _pick_col(reader.fieldnames, ["Application", "ProcessName"])
        col_time = _pick_col(reader.fieldnames, ["TimeInSeconds", "CPUStartTime"])
        col_ft = _pick_col(reader.fieldnames, ["FrameTime", "MsBetweenPresents", "msBetweenPresents"])
        col_gpu_busy = _pick_col(reader.fieldnames, ["GPUBusy", "MsGPUBusy", "msGPUBusy"])
        col_disp_lat = _pick_col(
            reader.fieldnames,
            ["DisplayLatency", "MsUntilDisplayed", "msUntilDisplayed", "ClickToPhotonLatency"],
        )
        col_dropped = _pick_col(reader.fieldnames, ["Dropped", "IsDropped"])

        if not col_ft:
            raise ValueError(f"No FrameTime / MsBetweenPresents column in {csv_path}: {reader.fieldnames}")

        t0 = None
        for r in reader:
            if process_filter and col_app:
                app = (r.get(col_app) or "").strip().lower()
                if process_filter.lower() not in app:
                    continue
            try:
                ft = float(r[col_ft])
            except (TypeError, ValueError):
                continue
            if ft <= 0.0 or ft > 10000.0:
                continue

            t_val = None
            if col_time:
                try:
                    t_raw = float(r[col_time])
                    if t0 is None:
                        t0 = t_raw
                    t_val = t_raw - t0
                except (TypeError, ValueError):
                    t_val = None

            gpu_busy = None
            if col_gpu_busy:
                try:
                    v = float(r[col_gpu_busy])
                    if v >= 0.0:
                        gpu_busy = v
                except (TypeError, ValueError):
                    pass

            disp_lat = None
            if col_disp_lat:
                try:
                    v = float(r[col_disp_lat])
                    if v >= 0.0:
                        disp_lat = v
                except (TypeError, ValueError):
                    pass

            dropped = 0
            if col_dropped:
                val = (r.get(col_dropped) or "").strip().lower()
                dropped = 1 if val in ("1", "true", "yes") else 0

            rows.append({
                "t": t_val,
                "ft": ft,
                "gpu_busy": gpu_busy,
                "disp_lat": disp_lat,
                "dropped": dropped,
            })
    return rows


def analyze(rows):
    if not rows:
        return None
    fts = [r["ft"] for r in rows]
    s_fts = sorted(fts)
    total_ms = sum(fts)
    dur_s = total_ms / 1000.0
    avg_ms = total_ms / len(fts)
    avg_fps = 1000.0 / avg_ms if avg_ms > 0 else 0.0
    p50 = _percentile(s_fts, 50.0)
    p95 = _percentile(s_fts, 95.0)
    p99 = _percentile(s_fts, 99.0)
    p999 = _percentile(s_fts, 99.9)
    low1 = _low_fps(s_fts, 1.0)
    low01 = _low_fps(s_fts, 0.1)

    hitch_thresh = 2.0 * p50
    hitches_2x = [x for x in fts if x > hitch_thresh]
    hitches_50 = [x for x in fts if x > 50.0]
    stutter_pct = (sum(hitches_2x) / total_ms * 100.0) if total_ms > 0 else 0.0
    worst_hitch = s_fts[-1]
    hitches_per_min = (len(hitches_2x) / dur_s * 60.0) if dur_s > 0 else 0.0

    jitters = sorted(abs(fts[i] - fts[i - 1]) for i in range(1, len(fts)))
    jitter_p50 = _percentile(jitters, 50.0) if jitters else 0.0
    jitter_p95 = _percentile(jitters, 95.0) if jitters else 0.0

    gb = sorted(r["gpu_busy"] for r in rows if r["gpu_busy"] is not None)
    dl = sorted(r["disp_lat"] for r in rows if r["disp_lat"] is not None)
    dropped = sum(r["dropped"] for r in rows)

    return {
        "frames": len(fts),
        "dur_s": dur_s,
        "avg_fps": avg_fps,
        "avg_ms": avg_ms,
        "p50": p50,
        "p95": p95,
        "p99": p99,
        "p999": p999,
        "low1": low1,
        "low01": low01,
        "hitch_thresh": hitch_thresh,
        "hitches_2x": len(hitches_2x),
        "hitches_50": len(hitches_50),
        "hitches_per_min": hitches_per_min,
        "stutter_pct": stutter_pct,
        "worst_hitch": worst_hitch,
        "jitter_p50": jitter_p50,
        "jitter_p95": jitter_p95,
        "gpu_busy_avg": statistics.mean(gb) if gb else None,
        "gpu_busy_p95": _percentile(gb, 95.0) if gb else None,
        "disp_lat_avg": statistics.mean(dl) if dl else None,
        "disp_lat_p95": _percentile(dl, 95.0) if dl else None,
        "dropped": dropped,
    }


def print_summary(title, m):
    if not m:
        print(f"=== {title}: NO FRAMES ===")
        return
    print(f"=== {title} ({m['frames']} frames, {m['dur_s']:.2f}s) ===")
    print(
        f"  FPS        : avg={m['avg_fps']:6.2f} ({m['avg_ms']:5.2f}ms) | "
        f"1%Low={m['low1']:5.2f} | 0.1%Low={m['low01']:5.2f}"
    )
    print(
        f"  Frametime  : p50={m['p50']:5.2f}ms | p95={m['p95']:5.2f}ms | "
        f"p99={m['p99']:5.2f}ms | p99.9={m['p999']:5.2f}ms"
    )
    print(
        f"  Stutter    : >2x({m['hitch_thresh']:.1f}ms)={m['hitches_2x']} ({m['hitches_per_min']:.1f}/min) | "
        f">50ms={m['hitches_50']} | worst={m['worst_hitch']:6.2f}ms | stutter_time={m['stutter_pct']:4.2f}%"
    )
    print(
        f"  Pacing     : jitter_p50={m['jitter_p50']:5.2f}ms | jitter_p95={m['jitter_p95']:5.2f}ms | "
        f"dropped={m['dropped']}"
    )
    gb_str = f"avg={m['gpu_busy_avg']:5.2f}ms p95={m['gpu_busy_p95']:5.2f}ms" if m["gpu_busy_avg"] is not None else "n/a"
    dl_str = f"avg={m['disp_lat_avg']:5.2f}ms p95={m['disp_lat_p95']:5.2f}ms" if m["disp_lat_avg"] is not None else "n/a"
    print(f"  GPU/Queue  : GPU_Busy=[{gb_str}] | DisplayLatency=[{dl_str}]")


def print_compare(base, cand):
    print("\n=== CANDIDATE vs BASELINE DELTA ===")
    dfps = cand["avg_fps"] - base["avg_fps"]
    dpct = (dfps / base["avg_fps"] * 100.0) if base["avg_fps"] > 0 else 0.0
    dms = cand["avg_ms"] - base["avg_ms"]
    dp99 = cand["p99"] - base["p99"]
    dworst = cand["worst_hitch"] - base["worst_hitch"]
    dhitch = cand["hitches_2x"] - base["hitches_2x"]
    hitch_red = ((base["hitches_2x"] - cand["hitches_2x"]) / base["hitches_2x"] * 100.0) if base["hitches_2x"] > 0 else 0.0

    print(f"  Avg FPS     : {base['avg_fps']:.2f} -> {cand['avg_fps']:.2f} ({dfps:+.2f} FPS, {dpct:+.2f}%, {dms:+.2f}ms)")
    print(f"  1% / 0.1%   : {base['low1']:.2f}/{base['low01']:.2f} -> {cand['low1']:.2f}/{cand['low01']:.2f}")
    print(f"  p99 / p99.9 : {base['p99']:.2f}/{base['p999']:.2f}ms -> {cand['p99']:.2f}/{cand['p999']:.2f}ms (p99 {dp99:+.2f}ms)")
    print(f"  Hitches >2x : {base['hitches_2x']} -> {cand['hitches_2x']} ({dhitch:+d}, reduction {hitch_red:+.1f}%) | worst {base['worst_hitch']:.2f} -> {cand['worst_hitch']:.2f}ms ({dworst:+.2f}ms)")
    print(f"  Jitter p95  : {base['jitter_p95']:.2f}ms -> {cand['jitter_p95']:.2f}ms ({cand['jitter_p95']-base['jitter_p95']:+.2f}ms)")
    if base["gpu_busy_avg"] is not None and cand["gpu_busy_avg"] is not None:
        print(f"  GPU Busy    : {base['gpu_busy_avg']:.2f}ms -> {cand['gpu_busy_avg']:.2f}ms ({cand['gpu_busy_avg']-base['gpu_busy_avg']:+.2f}ms)")
    if base["disp_lat_avg"] is not None and cand["disp_lat_avg"] is not None:
        print(f"  DispLatency : {base['disp_lat_avg']:.2f}ms -> {cand['disp_lat_avg']:.2f}ms ({cand['disp_lat_avg']-base['disp_lat_avg']:+.2f}ms)")

    # Minimum effect-size floor check
    fps_win = (dpct >= 3.0) or (dms <= -1.0)
    hitch_win = (base["hitches_2x"] >= 4 and hitch_red >= 25.0) or (dworst <= -15.0)
    p99_regressed = dp99 > max(2.0, base["p99"] * 0.05)
    verdict = "PASS" if ((fps_win or hitch_win) and not p99_regressed) else "FAIL / NOISE"
    print(f"  EFFECT GATE : {verdict} (fps_win={fps_win}, hitch_win={hitch_win}, p99_regressed={p99_regressed})")


def main():
    ap = argparse.ArgumentParser(description="Analyze PresentMon 2.6.0 CSV for stutter, hitch, jitter, GPU Busy, and A/B deltas.")
    ap.add_argument("csv_path", nargs="?", help="Single PresentMon CSV to analyze")
    ap.add_argument("--baseline", help="Baseline PresentMon CSV (e.g. clean main)")
    ap.add_argument("--candidate", help="Candidate PresentMon CSV")
    ap.add_argument("--process", default="kyty_emulator", help="Process name substring filter (default: kyty_emulator)")
    ap.add_argument("--split-cold-sec", type=float, default=0.0, help="Split first N seconds as Cold Pass vs remaining Warm Pass")
    args = ap.parse_args()

    if args.baseline and args.candidate:
        b_rows = load_presentmon_rows(args.baseline, args.process)
        c_rows = load_presentmon_rows(args.candidate, args.process)
        bm, cm = analyze(b_rows), analyze(c_rows)
        print_summary(f"BASELINE ({Path(args.baseline).name})", bm)
        print_summary(f"CANDIDATE ({Path(args.candidate).name})", cm)
        if bm and cm:
            print_compare(bm, cm)
        return

    target = args.csv_path or args.baseline or args.candidate
    if not target:
        ap.error("Provide a CSV path or --baseline and --candidate.")
    rows = load_presentmon_rows(target, args.process)
    print_summary(Path(target).name, analyze(rows))

    if args.split_cold_sec > 0.0 and rows and rows[0]["t"] is not None:
        cold = [r for r in rows if r["t"] is not None and r["t"] <= args.split_cold_sec]
        warm = [r for r in rows if r["t"] is not None and r["t"] > args.split_cold_sec]
        print_summary(f"COLD PASS (0..{args.split_cold_sec:.1f}s)", analyze(cold))
        print_summary(f"WARM PASS (>{args.split_cold_sec:.1f}s)", analyze(warm))


if __name__ == "__main__":
    main()
