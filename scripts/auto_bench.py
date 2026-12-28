#!/usr/bin/env python3
"""Automated Boot -> Click Continue -> In-Game Verify -> Record/Replay + PresentMon Bench."""
import argparse
import statistics
import subprocess
import sys
import time
from pathlib import Path

REPO_ROOT = Path(r"E:\Emulator\KytyPS5-zm-perf")
LAUNCH_SCRIPT = REPO_ROOT / "scripts" / "launch_bench.ps1"
BENCH_AB = REPO_ROOT / "scripts" / "bench_ab.py"
PM_REPORT = REPO_ROOT / "scripts" / "presentmon_report.py"
PRESENTMON_CLI = Path(r"E:\Tools\PresentMon\presentmon-cli.exe")
ROUTES_DIR = REPO_ROOT / "_Build" / "routes"
PM_OUT_DIR = REPO_ROOT / "_Build" / "presentmon"
LOG_FILE = REPO_ROOT / "_Build" / "bench_live.log"


def get_gpu_vram_and_clock():
    try:
        out = subprocess.check_output(
            [
                "nvidia-smi",
                "--query-gpu=memory.used,clocks.gr,utilization.gpu",
                "--format=csv,noheader,nounits",
            ],
            text=True,
            stderr=subprocess.DEVNULL,
            timeout=2,
        ).strip()
        parts = [float(x.strip()) for x in out.split(",")]
        if len(parts) == 3:
            return parts[0], parts[1], parts[2]
    except Exception:
        pass
    return 0.0, 0.0, 0.0


def is_emulator_running():
    out = subprocess.check_output(
        ["tasklist", "/FI", "IMAGENAME eq kyty_emulator.exe"],
        text=True,
        stderr=subprocess.DEVNULL,
    )
    return "kyty_emulator.exe" in out.lower()


def kill_emulator():
    subprocess.run(
        ["taskkill", "/F", "/IM", "kyty_emulator.exe"],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    time.sleep(1.5)


def press_ds4_cross(presses=1, hold_sec=0.25, gap_sec=1.5):
    try:
        import vgamepad as vg
    except ImportError:
        print("WARN: Python 'vgamepad' not installed in this interpreter; press Cross manually or use MCP gamepad_control.")
        return False
    pad = vg.VDS4Gamepad()
    time.sleep(0.5)
    try:
        for _ in range(presses):
            pad.press_button(button=vg.DS4_BUTTONS.DS4_BUTTON_CROSS)
            pad.update()
            time.sleep(hold_sec)
            pad.release_button(button=vg.DS4_BUTTONS.DS4_BUTTON_CROSS)
            pad.update()
            time.sleep(gap_sec)
    finally:
        pad.reset()
        pad.update()
    return True


def wait_for_vram(min_mib, timeout_sec, label):
    deadline = time.time() + timeout_sec
    while time.time() < deadline:
        if not is_emulator_running():
            raise RuntimeError(f"kyty_emulator.exe exited unexpectedly while waiting for {label}.")
        vram, clk, util = get_gpu_vram_and_clock()
        if vram >= min_mib:
            print(f"[auto_bench] {label} reached (VRAM={vram:.0f} MiB, GPU={util:.0f}% @ {clk:.0f} MHz)", flush=True)
            return True
        time.sleep(1.0)
    raise RuntimeError(f"Timed out after {timeout_sec}s waiting for {label} (VRAM >= {min_mib} MiB).")


def run_presentmon_async(output_csv, duration_sec):
    PM_OUT_DIR.mkdir(parents=True, exist_ok=True)
    if not PRESENTMON_CLI.exists():
        print(f"WARN: PresentMon not found at {PRESENTMON_CLI}; skipping PresentMon capture.")
        return None
    cmd = [
        str(PRESENTMON_CLI),
        "--process_name", "kyty_emulator.exe",
        "--timed", str(int(duration_sec)),
        "--output_file", str(output_csv),
        "--terminate_after_timed",
        "--no_console_stats",
    ]
    return subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def main():
    ap = argparse.ArgumentParser(description="Automate save-restore -> launch -> click Continue -> record/replay + PresentMon.")
    ap.add_argument("--save-restore", help="Save snapshot name under _Build/save_snapshots to restore before boot")
    ap.add_argument("--save-backup", help="Save snapshot name to back up BEFORE launch")
    ap.add_argument("--title-vram-mib", type=float, default=6500.0, help="VRAM threshold indicating title screen loaded (default: 6500)")
    ap.add_argument("--ingame-vram-mib", type=float, default=8400.0, help="VRAM threshold indicating in-game world loaded (default: 8400)")
    ap.add_argument("--boot-timeout", type=float, default=120.0, help="Max seconds to reach title screen")
    ap.add_argument("--load-timeout", type=float, default=120.0, help="Max seconds to load into gameplay after Continue")
    ap.add_argument("--settle-sec", type=float, default=5.0, help="Seconds to settle after gameplay loads")
    ap.add_argument("--skip-boot", action="store_true", help="Attach to already-running in-game kyty_emulator.exe")
    ap.add_argument("--record-route", help="Record a new .pad route name (saved to _Build/routes/<name>.pad)")
    ap.add_argument("--run-route", help="Replay an existing .pad route name with PresentMon + clock guard")
    ap.add_argument("--seconds", type=float, default=20.0, help="Recording duration in seconds (default: 20)")
    ap.add_argument("--rounds", type=int, default=3, help="Replay rounds (Round 1 = Cold Pass, Rounds 2..N = Warm Passes)")
    ap.add_argument("--switch", help="Optional LiveSwitch name for 1-boot live sweep")
    ap.add_argument("--sweep", help="Comma-separated LiveSwitch values to test in 1 boot (e.g. 0,1 or 0,8,16,24)")
    ap.add_argument("--tag", default="run", help="Output filename tag for PresentMon CSV")
    ap.add_argument("--keep-open", action="store_true", help="Leave kyty_emulator.exe running after completion")
    args = ap.parse_args()

    if args.save_backup:
        subprocess.check_call([sys.executable, str(BENCH_AB), "--save-backup", args.save_backup])

    if not args.skip_boot:
        if is_emulator_running():
            print("[auto_bench] Stopping existing kyty_emulator.exe before clean boot...", flush=True)
            kill_emulator()
        if args.save_restore:
            subprocess.check_call([sys.executable, str(BENCH_AB), "--save-restore", args.save_restore])

        print("[auto_bench] Launching clean kyty_emulator.exe via scripts/launch_bench.ps1...", flush=True)
        subprocess.check_call(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(LAUNCH_SCRIPT)])

        wait_for_vram(args.title_vram_mib, args.boot_timeout, "title screen")
        time.sleep(3.0)
        print("[auto_bench] Pressing DS4 Cross to select Continue...", flush=True)
        press_ds4_cross(presses=2, hold_sec=0.25, gap_sec=2.0)
        wait_for_vram(args.ingame_vram_mib, args.load_timeout, "in-game world")
        time.sleep(args.settle_sec)
        print("[auto_bench] In-game ready! (Always verify gameplay visually via screenshot before trusting results.)", flush=True)

    if args.record_route:
        ROUTES_DIR.mkdir(parents=True, exist_ok=True)
        route_path = ROUTES_DIR / f"{args.record_route}.pad"
        print(f"[auto_bench] Recording {args.seconds:.1f}s of live controller/D-pad input -> {route_path}", flush=True)
        subprocess.check_call([sys.executable, str(BENCH_AB), "--record", str(route_path), "--seconds", str(args.seconds)])
        if not args.keep_open:
            kill_emulator()
        return

    if args.run_route:
        route_path = ROUTES_DIR / f"{args.run_route}.pad"
        if not route_path.exists():
            sys.exit(f"ERROR: Route file not found: {route_path}")

        clocks = []
        if args.switch and args.sweep:
            vals = [v.strip() for v in args.sweep.split(",") if v.strip()]
            print(f"[auto_bench] 1-boot live sweep: {args.switch} in {vals} over {route_path.name}", flush=True)
            for v in vals:
                pm_csv = PM_OUT_DIR / f"{args.tag}_{args.run_route}_{args.switch}_{v}.csv"
                est_sec = int(args.rounds * (args.seconds + 3.0)) + 5
                pm_proc = run_presentmon_async(pm_csv, est_sec)
                try:
                    subprocess.check_call([
                        sys.executable, str(BENCH_AB),
                        "--switch", args.switch, "--val-a", vals[0], "--val-b", v,
                        "--rounds", str(args.rounds), "--replay", str(route_path),
                    ])
                finally:
                    if pm_proc:
                        pm_proc.wait(timeout=30)
                if pm_csv.exists():
                    subprocess.run([sys.executable, str(PM_REPORT), str(pm_csv), "--split-cold-sec", str(args.seconds)])
        else:
            pm_csv = PM_OUT_DIR / f"{args.tag}_{args.run_route}.csv"
            est_sec = int(args.rounds * (args.seconds + 2.0)) + 4
            pm_proc = run_presentmon_async(pm_csv, est_sec)
            _, c0, _ = get_gpu_vram_and_clock()
            if c0 > 0:
                clocks.append(c0)
            try:
                subprocess.check_call([
                    sys.executable, str(BENCH_AB),
                    "--baseline", "--rounds", str(args.rounds), "--replay", str(route_path),
                ])
            finally:
                _, c1, _ = get_gpu_vram_and_clock()
                if c1 > 0:
                    clocks.append(c1)
                if pm_proc:
                    pm_proc.wait(timeout=30)
            if len(clocks) >= 2 and abs(clocks[1] - clocks[0]) > 75.0:
                print(f"WARN [CLOCK GUARD]: GPU clock drifted {clocks[1]-clocks[0]:+.0f} MHz ({clocks[0]:.0f} -> {clocks[1]:.0f} MHz) — check thermals!")
            if pm_csv.exists():
                subprocess.run([sys.executable, str(PM_REPORT), str(pm_csv), "--split-cold-sec", str(args.seconds)])

        if not args.keep_open:
            kill_emulator()


if __name__ == "__main__":
    main()
