#!/usr/bin/env python3
"""Same-process alternating A/B benchmark harness (DevList1454 methodology)."""
import argparse, csv, hashlib, os, re, shutil, statistics, subprocess, sys, threading, time
from pathlib import Path

MEASURE_RE = re.compile(
    r"LIVE_MEASURE\s+label=(\S+)\s+sec=([\d.]+)\s+frames=(\d+)\s+fps=([\d.]+)\s+"
    r"p50=([\d.]+)ms\s+p95=([\d.]+)ms\s+p99=([\d.]+)ms\s+render_cpu=([-\d.]+)ms"
)
SET_RE = re.compile(r"LIVE_SET\s+(\S+)=(-?\d+)\s+ok=([01])")
REC_START_RE = re.compile(r"LIVE_PAD_RECORD\s+start\s+path=.*\s+ok=([01])")
REC_STOP_RE = re.compile(r"LIVE_PAD_RECORD\s+stop\s+records=(\d+)\s+duration_ms=(\d+)")
REPLAY_START_RE = re.compile(r"LIVE_PAD_REPLAY\s+start\s+path=.*\s+records=(\d+)\s+duration_ms=(\d+)\s+ok=([01])")
SB_STOP_RE = re.compile(r"LIVE_SHADER_BENCH\s+stop\s+shaders=(\d+)")
PROFILE_RE = re.compile(
    r"LIVE_PROFILE\s+label=(\S+)\s+sec=([\d.]+)\s+frames=(\d+)\s+measured_ms=([\d.]+)\s+"
    r"accounted_ms=([\d.]+)\s+overhead_ms=([\d.]+)\s+overhead_pct=([\d.]+)%\s+panel_ms=([\d.]+)"
)
PROFILE_PART_RE = re.compile(
    r"LIVE_PROFILE_PART\s+label=(\S+)\s+part=(\S+)\s+ms=([\d.]+)\s+pct=([\d.]+)%\s+calls=(\d+)"
)
PROFILE_SUB_RE = re.compile(
    r"LIVE_PROFILE_SUB\s+label=(\S+)\s+parent=(\S+)\s+part=(\S+)\s+ms=([\d.]+)\s+pct=([\d.]+)%\s+calls=(\d+)"
)

def sample_gpu_while(stop_evt, samples):
    cmd = ["nvidia-smi", "--query-gpu=utilization.gpu,utilization.memory,power.draw,clocks.gr,memory.used", "--format=csv,noheader,nounits"]
    while not stop_evt.is_set():
        try:
            out = subprocess.check_output(cmd, text=True, stderr=subprocess.DEVNULL, timeout=2).strip()
            parts = [float(x.strip()) for x in out.split(",")]
            if len(parts) == 5:
                samples.append(parts)
        except Exception:
            pass
        stop_evt.wait(0.5)

def write_live_file(live_file, cmd_id, lines):
    tmp = live_file.with_suffix(".tmp")
    tmp.write_text(f"id {cmd_id}\n" + "\n".join(lines) + "\n", encoding="utf-8")
    os.replace(tmp, live_file)

def wait_for_regex(log_file, start_pos, regex, timeout_sec):
    deadline = time.time() + timeout_sec
    while time.time() < deadline:
        if log_file.exists():
            with open(log_file, "r", encoding="utf-8", errors="ignore") as f:
                f.seek(start_pos)
                m = regex.search(f.read())
                if m: return m
        time.sleep(0.1)
    return None

def get_replay_duration_sec(replay_path):
    last_ms = 0
    with open(replay_path, "r", encoding="utf-8", errors="ignore") as f:
        for line in f:
            parts = line.split()
            if len(parts) == 8:
                try: last_ms = max(last_ms, int(parts[0]))
                except ValueError: pass
    return last_ms / 1000.0 if last_ms > 0 else 0.0

def parse_profile_chunk(chunk, expected_label):
    summary = None
    for m in PROFILE_RE.finditer(chunk):
        if m.group(1) == expected_label:
            summary = {
                "measured_ms": float(m.group(4)),
                "accounted_ms": float(m.group(5)),
                "overhead_ms": float(m.group(6)),
                "overhead_pct": float(m.group(7)),
                "panel_ms": float(m.group(8)),
                "parts": {},
                "subs": {},
            }
            break
    if summary is None:
        return None
    for m in PROFILE_PART_RE.finditer(chunk):
        if m.group(1) == expected_label:
            summary["parts"][m.group(2)] = {
                "ms": float(m.group(3)), "pct": float(m.group(4)), "calls": int(m.group(5)),
            }
    for m in PROFILE_SUB_RE.finditer(chunk):
        if m.group(1) == expected_label:
            summary["subs"][(m.group(2), m.group(3))] = {
                "ms": float(m.group(4)), "pct": float(m.group(5)), "calls": int(m.group(6)),
            }
    return summary

def send_live_cmd(live_file, log_file, cmd_id, lines, expected_label, expected_set, measure_sec, settle_sec, expect_replay=False, expect_profile=False):
    start_pos = log_file.stat().st_size if log_file.exists() else 0
    tmp = live_file.with_suffix(".tmp")
    tmp.write_text(f"id {cmd_id}\n" + "\n".join(lines) + "\n", encoding="utf-8")
    os.replace(tmp, live_file)
    if settle_sec > 0:
        time.sleep(settle_sec + 0.15)
    gpu_samples, stop_evt = [], threading.Event()
    t = threading.Thread(target=sample_gpu_while, args=(stop_evt, gpu_samples), daemon=True)
    t.start()
    deadline = time.time() + measure_sec + 15.0
    end_marker = f"LIVE_END id={cmd_id}"
    found_measure, found_set, found_replay, found_profile = None, None, None, None
    try:
        while time.time() < deadline:
            if log_file.exists():
                with open(log_file, "r", encoding="utf-8", errors="ignore") as f:
                    f.seek(start_pos)
                    chunk = f.read()
                if expected_set is not None and found_set is None:
                    for m in SET_RE.finditer(chunk):
                        if m.group(1).lower() == expected_set[0].lower() and int(m.group(2)) == expected_set[1]:
                            found_set = int(m.group(3))
                if expect_replay and found_replay is None:
                    mr = REPLAY_START_RE.search(chunk)
                    if mr: found_replay = int(mr.group(3))
                if found_measure is None:
                    for m in MEASURE_RE.finditer(chunk):
                        if m.group(1) == expected_label:
                            found_measure = {
                                "label": m.group(1), "sec": float(m.group(2)), "frames": int(m.group(3)),
                                "fps": float(m.group(4)), "p50": float(m.group(5)), "p95": float(m.group(6)),
                                "p99": float(m.group(7)), "render_cpu": float(m.group(8)),
                            }
                            break
                if found_measure is not None:
                    if not expect_profile:
                        break
                    if end_marker in chunk:
                        found_profile = parse_profile_chunk(chunk, expected_label)
                        break
            time.sleep(0.15)
    finally:
        stop_evt.set()
        t.join(timeout=2.0)
    if expected_set is not None and found_set != 1:
        raise RuntimeError(f"LIVE_SET FAILED for {expected_set[0]}={expected_set[1]} (ok={found_set})")
    if expect_replay and found_replay != 1:
        raise RuntimeError(f"LIVE_PAD_REPLAY FAILED (ok={found_replay})")
    if found_measure is None:
        raise RuntimeError(f"Timed out waiting for LIVE_MEASURE label={expected_label}")
    if expect_profile:
        if found_profile is None:
            raise RuntimeError(f"Timed out waiting for LIVE_PROFILE label={expected_label}")
        found_measure["profile"] = found_profile
    for i, k in enumerate(("gpu_util", "mem_util", "gpu_w", "gpu_mhz", "vram_mib")):
        found_measure[k] = statistics.mean(x[i] for x in gpu_samples) if gpu_samples else 0.0
    return found_measure

def print_row(r):
    avg_ms = 1000.0 / r["fps"] if r["fps"] > 0 else 0.0
    print(f"  {r['label']:10s} | {r['fps']:6.2f} FPS ({avg_ms:5.2f}ms) | p50={r['p50']:5.2f} p95={r['p95']:5.2f} p99={r['p99']:5.2f} | cpu={r['render_cpu']:5.2f}ms | GPU={r['gpu_util']:4.1f}% {r['gpu_w']:5.1f}W {r['vram_mib']:5.0f}MiB")

def summarize(name, rows):
    tf, ts = sum(r["frames"] for r in rows), sum(r["sec"] for r in rows)
    fps = tf / ts if ts > 0 else 0.0
    return {
        "name": name, "frames": tf, "sec": ts, "fps": fps, "avg_ms": 1000.0 / fps if fps > 0 else 0.0,
        "p50": statistics.mean(r["p50"] for r in rows), "p95": statistics.mean(r["p95"] for r in rows),
        "p99": statistics.mean(r["p99"] for r in rows), "render_cpu": statistics.mean(r["render_cpu"] for r in rows),
        "gpu_util": statistics.mean(r["gpu_util"] for r in rows), "gpu_w": statistics.mean(r["gpu_w"] for r in rows),
        "min_fps": min(r["fps"] for r in rows), "max_fps": max(r["fps"] for r in rows),
    }

def aggregate_profiles(rows):
    profs = [r["profile"] for r in rows if r.get("profile")]
    if not profs:
        return None
    part_keys = sorted({k for p in profs for k in p["parts"]})
    sub_keys = sorted({k for p in profs for k in p["subs"]})
    return {
        "count": len(profs),
        "measured_ms": statistics.mean(p["measured_ms"] for p in profs),
        "accounted_ms": statistics.mean(p["accounted_ms"] for p in profs),
        "overhead_ms": statistics.mean(p["overhead_ms"] for p in profs),
        "overhead_pct": statistics.mean(p["overhead_pct"] for p in profs),
        "panel_ms": statistics.mean(p["panel_ms"] for p in profs),
        "parts": {k: statistics.mean(p["parts"].get(k, {}).get("ms", 0.0) for p in profs) for k in part_keys},
        "subs": {k: statistics.mean(p["subs"].get(k, {}).get("ms", 0.0) for p in profs) for k in sub_keys},
    }

def print_profile_baseline(rows):
    agg = aggregate_profiles(rows)
    if not agg:
        return
    base_ms = agg["measured_ms"] if agg["measured_ms"] > 0 else 1.0
    print(f"\n=== FRAME PROFILE BREAKDOWN (mean across {agg['count']} rounds) ===")
    print(f"  measured={agg['measured_ms']:.2f}ms | accounted={agg['accounted_ms']:.2f}ms | overhead={agg['overhead_ms']:.2f}ms ({agg['overhead_pct']:.1f}%) | panel={agg['panel_ms']:.2f}ms")
    for part, ms in sorted(agg["parts"].items(), key=lambda kv: -kv[1]):
        print(f"  {part:22s} | {ms:6.2f} ms/frame ({ms / base_ms * 100.0:5.1f}%)")
        subs = [(sk[1], sms) for sk, sms in agg["subs"].items() if sk[0] == part]
        for sub, sms in sorted(subs, key=lambda kv: -kv[1]):
            print(f"    {sub:20s} | {sms:6.2f} ms/frame ({sms / base_ms * 100.0:5.1f}%)")

def print_profile_ab(rows_a, rows_b, name_a, name_b):
    pa, pb = aggregate_profiles(rows_a), aggregate_profiles(rows_b)
    if not pa or not pb:
        return
    print(f"\n=== FRAME PROFILE BREAKDOWN A/B ({name_a} vs {name_b}, mean ms/frame) ===")
    print(
        f"  overhead: A={pa['overhead_ms']:.2f}ms ({pa['overhead_pct']:.1f}%) -> B={pb['overhead_ms']:.2f}ms ({pb['overhead_pct']:.1f}%) | "
        f"panel: A={pa['panel_ms']:.2f}ms -> B={pb['panel_ms']:.2f}ms"
    )
    all_parts = sorted(set(pa["parts"]) | set(pb["parts"]), key=lambda k: -max(pa["parts"].get(k, 0.0), pb["parts"].get(k, 0.0)))
    all_subs = set(pa["subs"]) | set(pb["subs"])
    for part in all_parts:
        va, vb = pa["parts"].get(part, 0.0), pb["parts"].get(part, 0.0)
        dp = ((vb - va) / va * 100.0) if va > 0.0 else 0.0
        print(f"  {part:22s} | A={va:6.2f}ms -> B={vb:6.2f}ms ({vb - va:+6.2f}ms, {dp:+5.1f}%)")
        child_keys = sorted([sk for sk in all_subs if sk[0] == part], key=lambda k: -max(pa["subs"].get(k, 0.0), pb["subs"].get(k, 0.0)))
        for sk in child_keys:
            sa_v, sb_v = pa["subs"].get(sk, 0.0), pb["subs"].get(sk, 0.0)
            sdp = ((sb_v - sa_v) / sa_v * 100.0) if sa_v > 0.0 else 0.0
            print(f"    {sk[1]:20s} | A={sa_v:6.2f}ms -> B={sb_v:6.2f}ms ({sb_v - sa_v:+6.2f}ms, {sdp:+5.1f}%)")


def load_shader_csv(path):
    out = {}
    with open(path, "r", encoding="utf-8", errors="ignore") as f:
        for row in csv.DictReader(f):
            key = (row["kind"], row["primary_hash"], row["secondary_hash"])
            out[key] = {
                "calls": int(row["calls"]), "total_ms": float(row["total_ms"]),
                "avg_us": float(row["avg_us"]), "p50_us": float(row["p50_us"]),
                "p95_us": float(row["p95_us"]), "cpu_only": float(row.get("cpu_only_avg_us", 0.0)),
                "sync_us": float(row["sync_buf_avg_us"]), "protect_us": float(row.get("protect_avg_us", 0.0)),
                "rebind_us": float(row["rebind_buf_avg_us"]), "gpu_comm": float(row["gpu_comm_avg_us"]),
                "prep_today": float(row.get("prep_today_avg_us", row.get("prep_avg_us", 0.0))),
                "bindless": float(row.get("bindless_avg_us", 0.0)),
                "bda": float(row.get("bda_avg_us", 0.0)),
            }
    return out

def run_shader_bench_ab(live_file, log_file, cmd_id, switch, val_a, val_b, sec, settle, spin, spin_rx):
    out_dir = Path(r"E:\Emulator\KytyPS5-zm-perf\_Build\shader_ab")
    out_dir.mkdir(parents=True, exist_ok=True)
    csv_a = out_dir / f"{switch}_A.csv"
    csv_b = out_dir / f"{switch}_B.csv"
    for tag, val, csv_p in [("SB_A", val_a, csv_a), ("SB_B", val_b, csv_b)]:
        if csv_p.exists(): csv_p.unlink()
        pos = log_file.stat().st_size
        lines = [f"set {switch} {val}", f"sleep {settle:.2f}", f"shader_bench_start {csv_p}"]
        if spin: lines.append(f"pad 128 128 {spin_rx} 128 0 {sec + 0.5:.2f}")
        lines += [f"measure {sec:.2f} {tag}", "shader_bench_stop"]
        r = send_live_cmd(live_file, log_file, cmd_id, lines, tag, (switch, val), sec, settle)
        cmd_id += 1
        m = wait_for_regex(log_file, pos, SB_STOP_RE, 5.0)
        if not m: raise RuntimeError(f"Timed out waiting for LIVE_SHADER_BENCH stop ({tag})")
    da, db = load_shader_csv(csv_a), load_shader_csv(csv_b)
    common = [k for k in da if k in db and da[k]["calls"] >= 5 and db[k]["calls"] >= 5]
    if not common:
        print("  SHADER_BENCH: no matched shaders with >=5 calls in both A and B.")
        return
    tot_a_ms = sum(da[k]["avg_us"] * da[k]["calls"] for k in common) / 1000.0
    tot_b_ms = sum(db[k]["avg_us"] * da[k]["calls"] for k in common) / 1000.0
    tot_p50_a = sum(da[k]["p50_us"] * da[k]["calls"] for k in common) / 1000.0
    tot_p50_b = sum(db[k]["p50_us"] * da[k]["calls"] for k in common) / 1000.0
    d_avg = (tot_b_ms - tot_a_ms) / tot_a_ms * 100.0 if tot_a_ms > 0 else 0.0
    d_p50 = (tot_p50_b - tot_p50_a) / tot_p50_a * 100.0 if tot_p50_a > 0 else 0.0
    print(f"\n=== CAMERA-INDEPENDENT PER-SHADER A/B ({len(common)} matched shaders, A-call-weighted) ===")
    print(f"  Weighted avg_us total : A={tot_a_ms:7.2f}ms -> B={tot_b_ms:7.2f}ms ({tot_b_ms-tot_a_ms:+7.2f}ms, {d_avg:+5.2f}%)")
    print(f"  Weighted p50_us total : A={tot_p50_a:7.2f}ms -> B={tot_p50_b:7.2f}ms ({tot_p50_b-tot_p50_a:+7.2f}ms, {d_p50:+5.2f}%)")
    for lbl, fld in [("cpu_only", "cpu_only"), ("bda", "bda"), ("bindless", "bindless"), ("prep_today", "prep_today"), ("sync_buf", "sync_us"), ("protect", "protect_us"), ("rebind_buf", "rebind_us")]:
        va = sum(da[k][fld] * da[k]["calls"] for k in common) / 1000.0
        vb = sum(db[k][fld] * da[k]["calls"] for k in common) / 1000.0
        dp = (vb - va) / va * 100.0 if va > 0 else 0.0
        print(f"  Weighted {lbl:11s}  : A={va:7.2f}ms -> B={vb:7.2f}ms ({vb-va:+7.2f}ms, {dp:+5.2f}%)")
    diffs = sorted(common, key=lambda k: (db[k]["avg_us"] - da[k]["avg_us"]) * da[k]["calls"])
    print("  Top 8 shader changes (A-weighted ms delta):")
    for k in diffs[:4] + diffs[-4:]:
        a, b = da[k], db[k]
        dms = (b["avg_us"] - a["avg_us"]) * a["calls"] / 1000.0
        print(f"    {k[0]:8s} {k[1][:10]} | calls={a['calls']:5d}/{b['calls']:5d} | avg {a['avg_us']:6.2f}->{b['avg_us']:6.2f}us | p50 {a['p50_us']:6.2f}->{b['p50_us']:6.2f}us | rebind {a['rebind_us']:5.2f}->{b['rebind_us']:5.2f}us | {dms:+6.2f}ms")

def sha256_dir(d):
    return {str(p.relative_to(d)): hashlib.sha256(p.read_bytes()).hexdigest() for p in sorted(d.rglob("*")) if p.is_file()}

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--live-file", default=r"E:\Emulator\KytyPS5-zm-perf\_Build\live.txt")
    ap.add_argument("--log", default=r"E:\Emulator\KytyPS5-zm-perf\_Build\bench_live.log")
    ap.add_argument("--switch")
    ap.add_argument("--val-a", type=int, default=0)
    ap.add_argument("--val-b", type=int, default=1)
    ap.add_argument("--baseline", action="store_true")
    ap.add_argument("--rounds", type=int, default=3)
    ap.add_argument("--seconds", type=float, default=None)
    ap.add_argument("--settle", type=float, default=2.0)
    ap.add_argument("--spin", action="store_true")
    ap.add_argument("--spin-rx", type=int, default=180)
    ap.add_argument("--record", help="Record live pad inputs to file for --seconds")
    ap.add_argument("--replay", help="Replay recorded pad inputs during each round")
    ap.add_argument("--profile-breakdown", action="store_true", help="Use profile_measure instead of measure and print per-bucket frame-time breakdown / A/B deltas")
    ap.add_argument("--shader-bench", action="store_true", help="Also run camera-independent per-shader A/B comparison")
    ap.add_argument("--shader-bench-sec", type=float, default=6.0, help="Seconds per A/B window for per-shader bench")
    ap.add_argument("--shader-bench-only", action="store_true", help="Run only camera-independent per-shader A/B comparison")
    ap.add_argument("--save-backup")
    ap.add_argument("--save-restore")
    args = ap.parse_args()

    save_dir = Path(r"E:\Emulator\KytyPS5-zm-perf\_Build\windows\_SaveData\PPSA26344")
    snap_root = Path(r"E:\Emulator\KytyPS5-zm-perf\_Build\save_snapshots")
    if args.save_backup:
        dst = snap_root / args.save_backup
        if dst.exists(): shutil.rmtree(dst)
        shutil.copytree(save_dir, dst)
        print(f"Backed up {len(sha256_dir(dst))} files to {dst}")
        return
    if args.save_restore:
        if "kyty_emulator.exe" in subprocess.check_output(["tasklist", "/FI", "IMAGENAME eq kyty_emulator.exe"], text=True):
            sys.exit("ERROR: Refusing to restore save while kyty_emulator.exe is running!")
        src = snap_root / args.save_restore
        expected = sha256_dir(src)
        if save_dir.exists(): shutil.rmtree(save_dir)
        shutil.copytree(src, save_dir)
        if sha256_dir(save_dir) != expected:
            sys.exit("ERROR: SHA-256 mismatch after save restore!")
        print(f"Restored {len(expected)} files from {src} (SHA-256 verified)")
        return

    live_file, log_file = Path(args.live_file), Path(args.log)
    if not log_file.exists():
        sys.exit(f"ERROR: Log {log_file} not found. Launch via scripts/launch_bench.ps1.")
    cmd_id = int(time.time()) % 1000000

    if args.record:
        rec_path = Path(args.record).resolve()
        rec_path.parent.mkdir(parents=True, exist_ok=True)
        rec_sec = args.seconds if args.seconds is not None else 15.0
        pos = log_file.stat().st_size
        write_live_file(live_file, cmd_id, [f"pad_record_start {rec_path}"])
        cmd_id += 1
        m = wait_for_regex(log_file, pos, REC_START_RE, 5.0)
        if not m or int(m.group(1)) != 1:
            sys.exit(f"ERROR: Failed to start pad recording to {rec_path}")
        print(f"RECORDING for {rec_sec:.1f}s -> {rec_path}", flush=True)
        time.sleep(rec_sec)
        pos2 = log_file.stat().st_size
        write_live_file(live_file, cmd_id, ["pad_record_stop"])
        m2 = wait_for_regex(log_file, pos2, REC_STOP_RE, 5.0)
        if not m2:
            sys.exit("ERROR: Timed out waiting for LIVE_PAD_RECORD stop")
        print(f"RECORDED {m2.group(1)} state transitions ({int(m2.group(2))/1000.0:.2f}s) -> {rec_path}")
        return

    replay_path = None
    if args.replay:
        replay_path = Path(args.replay).resolve()
        if not replay_path.exists():
            sys.exit(f"ERROR: Replay file {replay_path} not found.")
        dur = get_replay_duration_sec(replay_path)
        if dur <= 0.0:
            sys.exit(f"ERROR: Replay file {replay_path} has no valid records.")
        measure_sec = args.seconds if args.seconds is not None else dur
    else:
        measure_sec = args.seconds if args.seconds is not None else 8.0
    mode_desc = f"replay={replay_path.name}" if replay_path else f"spin={args.spin}"
    measure_cmd = "profile_measure" if args.profile_breakdown else "measure"

    if args.baseline:
        hdr = "PROFILED BASELINE" if args.profile_breakdown else "CLEAN BASELINE"
        print(f"=== {hdr} ({args.rounds} x {measure_sec:.2f}s, {mode_desc}) ===")
        rows = []
        for i in range(1, args.rounds + 1):
            label = f"base_{i}"
            lines = ([f"pad_replay {replay_path}"] if replay_path else ([f"pad 128 128 {args.spin_rx} 128 0 {measure_sec + 0.5:.2f}"] if args.spin else []))
            lines.append(f"{measure_cmd} {measure_sec:.2f} {label}")
            if replay_path: lines.append("pad_replay_stop")
            r = send_live_cmd(live_file, log_file, cmd_id, lines, label, None, measure_sec, 0.0, expect_replay=bool(replay_path), expect_profile=args.profile_breakdown)
            cmd_id += 1
            print_row(r)
            rows.append(r)
        s = summarize("BASELINE", rows)
        print("-" * 92)
        print(f"  AGGREGATE  | {s['fps']:6.2f} FPS ({s['avg_ms']:5.2f}ms) | p50={s['p50']:5.2f} p95={s['p95']:5.2f} p99={s['p99']:5.2f} | cpu={s['render_cpu']:5.2f}ms | GPU={s['gpu_util']:4.1f}% {s['gpu_w']:5.1f}W | range=[{s['min_fps']:.2f}, {s['max_fps']:.2f}]")
        if args.profile_breakdown:
            print_profile_baseline(rows)
        return

    if not args.switch:
        sys.exit("Specify --record <path>, --baseline, or --switch <name>")
    if args.shader_bench_only:
        run_shader_bench_ab(live_file, log_file, cmd_id, args.switch, args.val_a, args.val_b, args.shader_bench_sec, args.settle, args.spin, args.spin_rx)
        return
    print(f"=== SAME-PROCESS A/B: {args.switch} (A={args.val_a} vs B={args.val_b}, {args.rounds}x{measure_sec:.2f}s, {mode_desc}) ===")
    rows_a, rows_b = [], []
    for rnd in range(1, args.rounds + 1):
        for tag, val, bucket in [("A", args.val_a, rows_a), ("B", args.val_b, rows_b)]:
            label = f"{tag}{rnd}"
            lines = [f"set {args.switch} {val}", f"sleep {args.settle:.2f}"]
            if replay_path: lines.append(f"pad_replay {replay_path}")
            elif args.spin: lines.append(f"pad 128 128 {args.spin_rx} 128 0 {measure_sec + 0.5:.2f}")
            lines.append(f"{measure_cmd} {measure_sec:.2f} {label}")
            if replay_path: lines.append("pad_replay_stop")
            r = send_live_cmd(live_file, log_file, cmd_id, lines, label, (args.switch, val), measure_sec, args.settle, expect_replay=bool(replay_path), expect_profile=args.profile_breakdown)
            cmd_id += 1
            print_row(r)
            bucket.append(r)
    sa, sb = summarize(f"A({args.val_a})", rows_a), summarize(f"B({args.val_b})", rows_b)
    dfps = sb["fps"] - sa["fps"]
    dpct = (dfps / sa["fps"] * 100.0) if sa["fps"] > 0 else 0.0
    strict = sb["min_fps"] > sa["max_fps"]
    print("-" * 92)
    for s in (sa, sb):
        print(f"  {s['name']:10s} | {s['fps']:6.2f} FPS ({s['avg_ms']:5.2f}ms) | p50={s['p50']:5.2f} p95={s['p95']:5.2f} p99={s['p99']:5.2f} | cpu={s['render_cpu']:5.2f}ms | GPU={s['gpu_util']:4.1f}% {s['gpu_w']:5.1f}W")
    print(f"  DELTA      | {dfps:+6.2f} FPS ({dpct:+5.2f}%) | {sb['avg_ms']-sa['avg_ms']:+6.2f} ms/frame | STRICT GATE (every B > every A): {'PASS' if strict else 'FAIL'}")
    if args.profile_breakdown:
        print_profile_ab(rows_a, rows_b, sa["name"], sb["name"])
    if args.shader_bench:
        run_shader_bench_ab(live_file, log_file, cmd_id, args.switch, args.val_a, args.val_b, args.shader_bench_sec, args.settle, args.spin, args.spin_rx)

if __name__ == "__main__":
    main()
