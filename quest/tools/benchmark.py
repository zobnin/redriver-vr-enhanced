#!/usr/bin/env python3
"""Record and compare repeatable OpenXR driving benchmarks on a physical Quest."""
import argparse
import collections
from contextlib import contextmanager, nullcontext
import csv
import json
import math
import os
from pathlib import Path
import re
import statistics
import subprocess
import sys
import time


PACKAGE = "io.github.opendriver2.quest"
DEFAULT_SCENES = ("chicago-day", "havana-dusk")
SCENES = (*DEFAULT_SCENES, "havana-night-chase", "havana-dawn-chase", "havana-dusk-chase", "havana-late-dusk-chase",
          "havana-dusk-seat", "miami-day", "miami-day-seat", "frisco-day", "la-night", "newyork-day", "newcastle-day")
EFFECTS = ("full", "full-runtime", "no-grade", "no-haze", "no-grade-haze", "no-local-lights",
           "no-sun-shadows", "no-water-detail", "no-ocean-waves", "blended-water", "low-foveation", "no-disc-cache")
LOG = re.compile(r"^\s*(\d+\.\d+)\s+(\d+)\s+\d+\s+\w\s+(\S+)\s*:\s*(.*)$")
STEREO = {"eye", "sky", "city", "water", "opaque", "world", "fade", "effects"}
SWITCHES = ("facades", "skyline", "distant", "bilinear")
PERCENTAGES = ("treeVariation", "streetDensity", "eventFrequency", "ambienceVolume")
CELL_METRES = 8


class IncompleteCapture(ValueError):
    """The app may have finished, but this log cannot prove it."""


def command(args, *, optional=False, timeout=20, cwd=None):
    try:
        result = subprocess.run(args, cwd=cwd, text=True, capture_output=True, timeout=timeout)
    except (FileNotFoundError, subprocess.TimeoutExpired):
        if optional:
            return ""
        raise
    if result.returncode and not optional:
        raise ValueError((result.stderr or result.stdout or f"{args} failed").strip())
    return result.stdout.strip() if not result.returncode else ""


def stats(values):
    values = sorted(values)
    index = (len(values) - 1) * .9
    lower = int(index)
    p90 = values[lower] + (index - lower) * (values[math.ceil(index)] - values[lower])
    return {"samples": len(values), "median": statistics.median(values), "p90": p90}


def save_json(path, data):
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(data, indent=2, allow_nan=False) + "\n")
    tmp.replace(path)


def fields(text):
    return dict(re.findall(r"(\w+)=([^\s,]+)", text))


def run_settings(data):
    values = {key: int(data[key]) for key in SWITCHES if key in data}
    if any(value not in (0, 1) for value in values.values()):
        raise ValueError(f"Invalid renderer settings: {values}")
    if any(key in data for key in PERCENTAGES):
        for key in PERCENTAGES:
            if key not in data:
                raise ValueError(f"Incomplete enhancement settings: missing {key}")
            values[key] = int(data[key])
            if not 0 <= values[key] <= 200:
                raise ValueError(f"Invalid {key} setting: {values[key]}")
    else:
        # Captures predating the tuning controls used the fixed 100% behavior.
        values.update(dict.fromkeys(PERCENTAGES, 100))
    return values


def check_repeat_settings(rows):
    # A resumed capture can span a config edit. Its per-route median then
    # combines different workloads, even if paired with an identical report.
    reference = {}
    for row in rows:
        key = row["scene"], row["effect"]
        values = run_settings(row.get("renderer_settings", {}))
        expected = reference.setdefault(key, {})
        for name, value in values.items():
            if expected.setdefault(name, value) != value:
                raise ValueError(f"Different {name} setting for {key}, repeat {row['repeat']}")


def route_position(data, point):
    x, z = point + "_x", point + "_z"
    if x not in data and z not in data:
        return None
    return [int(data[x]), int(data[z])]


def runtime_sample(text):
    match = re.search(r"\bFPS=(\d+)/(\d+)", text)
    if not match:
        return {}
    out = {"fps": int(match[1]), "target_hz": int(match[2])}
    for name, field in (("App", "app_ms"), ("CPU&GPU", "cpu_gpu_ms"), ("GPU%", "gpu_fraction"),
                        ("CPU%", "cpu_fraction"), ("Temp", "temperature_c"), ("Stale", "stale"),
                        ("Tear", "tears"), ("TW", "timewarp_ms"), ("LCnt", "layers"),
                        ("Free", "free_mb")):
        value = re.search(r"(?:^|,)" + re.escape(name) + r"=(-?[\d.]+)", text)
        if value:
            out[field] = float(value[1])
    clocks = re.search(r"CPU\d*/GPU=\d+/\d+,(\d+)/(\d+)MHz", text)
    if clocks:
        out.update(cpu_mhz=int(clocks[1]), gpu_mhz=int(clocks[2]))
    return out


def parse_run(path, pid, scene, effect):
    start = end = meta = None
    samples = collections.defaultdict(lambda: collections.defaultdict(dict))
    runtime = []
    gaps = {}
    for line in path.read_text(errors="replace").splitlines():
        m = LOG.match(line)
        if not m or m[2] != pid:
            continue
        timestamp, tag, message = float(m[1]), m[3], m[4]
        if tag == "VrApi" and start and not end and timestamp >= start[0] + 1:
            sample = runtime_sample(message)
            if sample:
                runtime.append(sample)
        if tag != "QuestPerf":
            continue
        kind = message.split(maxsplit=1)[0] if message else ""
        data = fields(message)
        if kind == "ABORT":
            raise ValueError(f"Headset aborted the route: {message}")
        if kind == "START":
            if start or (data["city"], data["effect"]) != (scene, effect):
                raise ValueError(f"Unexpected measurement start: {message}")
            start = timestamp, data
        elif kind == "END":
            if not start:
                raise IncompleteCapture("END without a matching START")
            if end:
                raise ValueError(f"Unexpected measurement end: {message}")
            end = timestamp, data
        elif kind == "GPU_META" and start:
            if meta is not None:
                raise ValueError("Duplicate GPU_META")
            meta = {k: int(v) for k, v in data.items()}
        elif kind in ("GAP", "GAPS") and start:
            entries = ([tuple(map(int, entry.split(":"))) for entry in message[5:].split(",")]
                       if kind == "GAPS" else [tuple(int(data[k]) for k in ("frame", "x", "z", "interval_ns"))])
            for frame, x, z, interval in entries:
                if frame < 0 or frame in gaps or interval <= 0:
                    raise ValueError(f"Invalid frame interval: {message}")
                gaps[frame] = interval
        elif kind == "GPU" and start:
            name, frame, eye = data["pass"], int(data["frame"]), int(data["eye"])
            pair = samples[name][frame]
            gpu, cpu = int(data["ns"]), int(data["cpu_ns"])
            valid_eye = eye in (0, 1) if name in STEREO else eye == -1
            if not valid_eye or eye in pair or min(frame, gpu, cpu) < 0:
                raise ValueError(f"Invalid GPU sample: {message}")
            pair[eye] = (gpu, cpu)
    if not start or not end or (meta is None and effect != "full-runtime"):
        raise IncompleteCapture("Incomplete route; expected START, END and GPU_META")
    width, height = int(start[1]["width"]), int(start[1]["height"])
    settings = run_settings(start[1])
    frames, elapsed = int(end[1]["frames"]), int(end[1]["elapsed_ns"])
    if "gaps" in end[1] and len(gaps) != int(end[1]["gaps"]):
        raise IncompleteCapture("Truncated frame interval log")
    if any(frame >= frames for frame in gaps):
        raise ValueError("Frame interval outside measurement")
    metres = float(end[1]["metres"])
    if min(width, height, frames, elapsed, metres) <= 0 or not math.isfinite(metres):
        raise ValueError(f"Invalid stereo route measurements: {end[1]}")
    if effect == "full-runtime":
        if meta is not None or samples:
            raise ValueError("GPU queries were issued during a runtime-only drive")
        meta = {"enabled": 0}
    elif meta["supported"] not in (0, 1) or min(meta["disjoint"], meta["dropped"]) < 0:
        raise ValueError(f"Invalid GPU_META: {meta}")
    received = sum(len(pair) for frames_by_pass in samples.values() for pair in frames_by_pass.values())
    if "reported" in meta and received != meta["reported"]:
        raise IncompleteCapture(f"GPU log truncated: received {received} of {meta['reported']} samples")
    passes = {}
    for name, by_frame in sorted(samples.items()):
        times, submits = [], []
        for pair in by_frame.values():
            if name in STEREO and set(pair) != {0, 1}:
                continue
            if name not in STEREO and len(pair) != 1:
                raise ValueError(f"Expected a single {name} timer per frame")
            times.append(sum(v[0] for v in pair.values()) / 1e6)
            submits.append(sum(v[1] for v in pair.values()) / 1e6)
        if times:
            passes[name] = {"gpu_ms": stats(times), "cpu_submit_ms": stats(submits),
                            "incomplete_frames": len(by_frame) - len(times)}
    if meta.get("supported") and not passes:
        raise ValueError("GPU timers advertised support but returned no complete samples")
    runtime_stats = {key: stats([r[key] for r in runtime if key in r])
                     for key in sorted({key for r in runtime for key in r})}
    if runtime:
        fps = [sample["fps"] for sample in runtime]
        runtime_stats["fps"].update(min=min(fps), max=max(fps))
    return {"scene": scene, "effect": effect, "eye_size": [width, height], "frames": frames,
            "renderer_settings": settings, "start_world": route_position(start[1], "start"),
            "mid_world": route_position(end[1], "mid"), "end_world": route_position(end[1], "end"),
            "seconds": elapsed / 1e9, "metres": metres, "stereo_fps": frames * 1e9 / elapsed,
            "gpu_meta": meta, "passes": passes,
            "lighting": {point: {k: int(data[k]) for k in ("lights", "sky_ticks") if k in data}
                         for point, data in (("start", start[1]), ("end", end[1]))},
            "long_intervals": ({"count": len(gaps), "longest_ms": max(gaps.values(), default=0) / 1e6}
                               if "gaps" in end[1] else None),
            "runtime": runtime_stats}


def collect(adb, scene, effect, folder, timeout):
    folder.mkdir()
    log_path = folder / "logcat.txt"
    # Start following before launch. PID filtering below also rejects buffered events from other runs.
    with log_path.open("w") as out:
        logger = subprocess.Popen([*adb, "logcat", "-v", "epoch", "-T", "1",
                                   "QuestPerf:I", "VrApi:I", "AndroidRuntime:E", "*:S"],
                                  stdout=out, stderr=subprocess.STDOUT)
        try:
            response = command([*adb, "shell", "am", "start", "-S", "-n", PACKAGE + "/.DriveActivity",
                                "--es", "questBenchmark", scene, "--es", "questBenchmarkEffect", effect])
            if "Error" in response:
                raise ValueError(response)
            deadline = time.monotonic() + timeout
            pid = ""
            while not pid and time.monotonic() < deadline:
                pid = command([*adb, "shell", "pidof", "-s", PACKAGE], optional=True)
                if not pid:
                    time.sleep(.2)
            if not pid:
                raise ValueError("Activity did not start")
            got_start = got_end = got_meta = False
            next_pid_check = time.monotonic() + 2
            with log_path.open(errors="replace") as stream:
                pending = ""
                while time.monotonic() < deadline:
                    lines = (pending + stream.read()).split("\n")
                    pending = lines.pop()
                    for line in lines:
                        match = LOG.match(line)
                        if not match or match[2] != pid:
                            continue
                        if match[3] == "AndroidRuntime" and "FATAL EXCEPTION" in match[4]:
                            raise ValueError(f"Android application crashed (see {log_path})")
                        if match[3] != "QuestPerf":
                            continue
                        msg = match[4]
                        if msg.startswith("ABORT"):
                            raise ValueError(msg)
                        got_start |= msg.startswith("START ")
                        if got_start:
                            got_end |= msg.startswith("END ")
                            got_meta |= msg.startswith("GPU_META ")
                    if got_end and (got_meta or effect == "full-runtime"):
                        break
                    if logger.poll() is not None:
                        break
                    if time.monotonic() >= next_pid_check:
                        if command([*adb, "shell", "pidof", "-s", PACKAGE], optional=True) != pid:
                            break
                        next_pid_check = time.monotonic() + 2
                    time.sleep(.15)
        finally:
            if logger.poll() is None:
                logger.terminate()
            logger.wait(timeout=5)
    row = verify_capture(adb, folder, pid, scene, effect)
    save_json(folder / "summary.json", row)
    return row


def verify_capture(adb, folder, pid, scene, effect):
    log_path = folder / "logcat.txt"
    try:
        row = parse_run(log_path, pid, scene, effect)
    except (IncompleteCapture, KeyError) as error:
        print(f"{error}; checking the device log buffer for PID {pid}", file=sys.stderr)
        log_path = folder / "logcat-buffer.txt"
        dump = command([*adb, "logcat", "-v", "epoch", "-b", "main", "-d", f"--pid={pid}",
                        "-s", "QuestPerf:I", "VrApi:I", "AndroidRuntime:E"])
        log_path.write_text(dump + "\n")
        try:
            row = parse_run(log_path, pid, scene, effect)
        except IncompleteCapture as missing:
            raise IncompleteCapture(f"{missing}; both logs retained in {folder}") from missing
    row.update(pid=pid, log_file=log_path.name)
    return row


def identify(adb):
    serial = command([*adb, "get-serialno"])
    dumpsys = command([*adb, "shell", "dumpsys", "package", PACKAGE])
    path = command([*adb, "shell", "pm", "path", PACKAGE])
    apk = next((s.removeprefix("package:") for s in path.splitlines() if s.endswith("/base.apk")), "")
    if not apk:
        raise ValueError(f"{PACKAGE} is not installed")
    device = {key: command([*adb, "shell", "getprop", prop], optional=True) for key, prop in
              (("model", "ro.product.model"), ("system_build", "ro.build.fingerprint"),
               ("hardware_serial", "ro.serialno"))}
    props = {m[1]: m[2] for m in re.finditer(r"^\s*(versionName|versionCode|lastUpdateTime)=(.+)$", dumpsys, re.M)}
    sha = command([*adb, "shell", "sha256sum", apk], optional=True)
    repo = Path(__file__).resolve().parents[2]
    git = {}
    if command(["git", "rev-parse", "--is-inside-work-tree"], cwd=repo, optional=True):
        git = {"head": command(["git", "rev-parse", "HEAD"], cwd=repo),
               "dirty": bool(command(["git", "status", "--porcelain"], cwd=repo))}
    return {"serial": serial, **device, "package": PACKAGE, "apk_sha256": sha.split()[0] if sha else None,
            "package_info": props, "host_checkout": git}


def select_adb(serial):
    if not serial:
        devices = [line.split()[0] for line in command(["adb", "devices"]).splitlines()
                   if line.split()[1:] == ["device"]]
        if not devices:
            raise ValueError("No authorized ADB device is online")
        if len(devices) == 1:
            serial = devices[0]
        else:
            # Let the ADB server distinguish USB from TCP and paired Wi-Fi transports.
            serial = command(["adb", "-d", "get-serialno"], optional=True)
            if serial not in devices:
                raise ValueError(f"Select a headset with --serial from: {', '.join(devices)}")
    return ["adb", "-s", serial]


@contextmanager
def lock_report(folder):
    # OS file locks are released even if the host process is killed mid-drive.
    with (folder / ".quest-benchmark.lock").open("a+b") as lock:
        try:
            if os.name == "nt":
                import msvcrt
                lock.seek(0)
                msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
            else:
                import fcntl
                fcntl.flock(lock.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            raise ValueError(f"Another benchmark owns {folder}") from error
        yield


def resume_plan(report, args, device):
    if report["schema"] != 1:
        raise ValueError("Unsupported saved benchmark format")
    for supplied, key in ((args.scene, "scenes"), (args.effect, "effects")):
        if supplied is not None and sorted(supplied) != sorted(report[key]):
            raise ValueError(f"Cannot resume with different {key}")
    if args.repeats is not None and args.repeats != report["repeats"]:
        raise ValueError("Cannot resume with a different repeat count")
    if getattr(args, "system_load", False) and not report.get("system_load"):
        raise ValueError("Cannot add system load sampling to an existing series")
    saved = report["device"]
    old_hw, new_hw = saved.get("hardware_serial"), device.get("hardware_serial")
    if old_hw and new_hw and old_hw.lower() != "unknown" and new_hw.lower() != "unknown":
        same_device = old_hw == new_hw
    else:
        same_device = saved["serial"] == device["serial"]
    if not same_device:
        raise ValueError("Cannot resume on a different headset")
    if not saved.get("apk_sha256") or saved["apk_sha256"] != device.get("apk_sha256"):
        raise ValueError("Cannot verify the same installed APK SHA-256 for this report")


def schedule(scenes, effects, repeats):
    for n in range(repeats):
        for scene in (scenes if n % 2 == 0 else reversed(scenes)):
            offset = (n + scenes.index(scene)) % len(effects)
            for effect in effects[offset:] + effects[:offset]:
                yield n + 1, scene, effect


def restore_attempt(folder, scene, effect):
    # Validate the originals again. A killed host may have a complete raw capture
    # even if it did not reach the per-drive or report JSON write.
    for filename in ("logcat.txt", "logcat-buffer.txt"):
        log = folder / filename
        if not log.is_file():
            continue
        pids = set()
        for line in log.read_text(errors="replace").splitlines():
            match = LOG.match(line)
            if match and match[3] == "QuestPerf" and match[4].startswith("START "):
                details = fields(match[4])
                if (details.get("city"), details.get("effect")) == (scene, effect):
                    pids.add(match[2])
        good = []
        for pid in pids:
            try:
                row = parse_run(log, pid, scene, effect)
            except (ValueError, KeyError):
                continue
            row.update(pid=pid, log_file=filename)
            good.append(row)
        if len(good) == 1:
            return good[0]
    return None


def run(args):
    if args.timeout <= 0 or (args.repeats is not None and args.repeats < 1):
        raise ValueError("Repeats and timeout must be positive")
    folder = args.out
    folder.mkdir(parents=True, exist_ok=True)
    if not args.resume and any(folder.iterdir()):
        raise ValueError(f"Output directory must be empty: {folder}")
    with lock_report(folder):
        record(args, folder)


@contextmanager
def system_load(adb, folder, name):
    """Sample Android outside the app, using logcat's device wall clock."""
    state = "date +%s.%N; dumpsys thermalservice; dumpsys battery"
    (folder / f"{name}-before.txt").write_text(command([*adb, "shell", state]) + "\n")
    # top's default sort column changes when -o selects fewer columns.
    script = ("top -b -d 2 -m 20 -o PID,%CPU,ARGS -s 2 | while IFS= read -r line; do "
              'case "$line" in Tasks:*) date +%s.%N;; esac; echo "$line"; done')
    with (folder / f"{name}-processes.txt").open("w") as out:
        sampler = subprocess.Popen([*adb, "shell", script], stdout=out, stderr=subprocess.STDOUT)
        try:
            yield
        finally:
            sampler.terminate()
            sampler.wait(timeout=5)
            (folder / f"{name}-after.txt").write_text(command([*adb, "shell", state], optional=True) + "\n")


def record(args, folder):
    path = folder / "report.json"
    occupied = any(p.name != ".quest-benchmark.lock" for p in folder.iterdir())
    if occupied and not (args.resume and path.is_file()):
        raise ValueError(f"Nonempty output directory without a resumable report: {folder}")
    adb = select_adb(args.serial)
    device = identify(adb)
    if path.is_file():
        report = json.loads(path.read_text())
        resume_plan(report, args, device)
        if report["complete"]:
            read_report(path)
            print(f"Already complete: {path}")
            return
    else:
        report = {"schema": 1, "complete": False, "device": device, "repeats": args.repeats or 3,
                  "system_load": getattr(args, "system_load", False),
                  "scenes": args.scene or list(DEFAULT_SCENES), "effects": args.effect or ["full"], "runs": []}
    scenes, effects = report["scenes"], report["effects"]
    if not scenes or not effects or report["repeats"] < 1:
        raise ValueError("Empty route schedule")
    if not set(scenes) <= set(SCENES) or not set(effects) <= set(EFFECTS):
        raise ValueError("Unknown scene or effect in saved route schedule")
    if len(set(scenes)) != len(scenes) or len(set(effects)) != len(effects):
        raise ValueError("Specify each scene or effect once")
    kept, pending = [], []
    for repeat, scene, effect in schedule(scenes, effects, report["repeats"]):
        name = f"{repeat:02d}-{scene}-{effect}"
        attempts = [folder / name] + sorted(folder.glob(name + "-attempt-*"))
        row = None
        if args.resume:
            for attempt in attempts:
                row = restore_attempt(attempt, scene, effect)
                if row is not None:
                    if not (attempt / "summary.json").exists():
                        save_json(attempt / "summary.json", row)
                    row.update(repeat=repeat, directory=attempt.name)
                    kept.append(row)
                    print(f"Verified {attempt.name}", flush=True)
                    break
        if row is None:
            dest = folder / name
            number = 1
            while dest.exists():
                number += 1
                dest = folder / f"{name}-attempt-{number:02d}"
            pending.append((repeat, scene, effect, dest))
    report["runs"] = kept
    save_json(path, report)
    try:
        for repeat, scene, effect, dest in pending:
            print(f"Recording {dest.name}", flush=True)
            with system_load(adb, folder, dest.name) if report.get("system_load") else nullcontext():
                row = collect(adb, scene, effect, dest, args.timeout)
            row.update(repeat=repeat, directory=dest.name)
            report["runs"].append(row)
            save_json(path, report)
            print(f"  {row['stereo_fps']:.2f} stereo FPS over {row['metres']:.1f} m", flush=True)
    finally:
        if pending:
            command([*adb, "shell", "am", "force-stop", PACKAGE], optional=True)
    check_repeat_settings(report["runs"])
    report["complete"] = True
    report["summary"] = []
    for scene in scenes:
        for effect in effects:
            rows = [r for r in report["runs"] if r["scene"] == scene and r["effect"] == effect]
            fps = stats([r["stereo_fps"] for r in rows])
            fps.update(min=min(r["stereo_fps"] for r in rows), max=max(r["stereo_fps"] for r in rows))
            summary = {"scene": scene, "effect": effect, "stereo_fps": fps}
            for point in ("start", "mid", "end"):
                positions = [r[point + "_world"] for r in rows if r[point + "_world"] is not None]
                if positions:
                    spread = max(math.dist(a, b) for i, a in enumerate(positions) for b in positions[i:]) / 256
                    summary[point + "_spread_m"] = spread
                    if spread > CELL_METRES:
                        print(f"{scene} {effect}: repeat {point} positions span {spread:.1f} m", file=sys.stderr)
            report["summary"].append(summary)
            print(f"{scene} {effect}: median {fps['median']:.2f}, range {fps['min']:.2f}–{fps['max']:.2f} "
                  f"stereo FPS across {len(rows)} drives")
    save_json(folder / "report.json", report)


def read_report(path):
    if path.is_dir():
        path = path / "report.json"
    data = json.loads(path.read_text())
    if data["schema"] != 1 or not data["complete"]:
        raise ValueError(f"Incomplete or unsupported report: {path}")
    rows = {(r["scene"], r["effect"], r["repeat"]): r for r in data["runs"]}
    expected = {(s, e, n) for s in data["scenes"] for e in data["effects"] for n in range(1, data["repeats"]+1)}
    if len(rows) != len(data["runs"]) or not rows or set(rows) != expected:
        raise ValueError(f"Missing or duplicate measurement in {path}")
    check_repeat_settings(rows.values())
    return data, rows


def compare(args):
    base, left = read_report(args.base)
    candidate, right = read_report(args.candidate)
    if left.keys() != right.keys():
        raise ValueError("Reports cover different scenes, effects or repeat counts")
    if base["device"]["serial"] != candidate["device"]["serial"]:
        print("Reports were recorded on different headsets.", file=sys.stderr)
    grouped = collections.defaultdict(list)
    for key, before in sorted(left.items()):
        after = right[key]
        grouped[key[:2]].append((before, after))
    validate_pairs(grouped)
    write_details(grouped)


def validate_pairs(grouped):
    for key, pairs in grouped.items():
        if any(before["eye_size"] != after["eye_size"] for before, after in pairs):
            raise ValueError(f"Different render resolution for {key}")
        unknown = set()
        max_drift = dict.fromkeys(("start", "mid", "end"), 0.0)
        for before, after in pairs:
            old = run_settings(before.get("renderer_settings", {}))
            new = run_settings(after.get("renderer_settings", {}))
            for field in SWITCHES + PERCENTAGES:
                if field not in old or field not in new:
                    unknown.add(field)
                elif old[field] != new[field]:
                    raise ValueError(f"Different {field} setting for {key}, repeat {before['repeat']}")
            for point in max_drift:
                a, b = before.get(point + "_world"), after.get(point + "_world")
                if a is not None and b is not None:
                    max_drift[point] = max(max_drift[point], math.dist(a, b) / 256)
        if unknown:
            print(f"{key}: settings missing from older measurements: {', '.join(sorted(unknown))}", file=sys.stderr)
        for point, drift in max_drift.items():
            if drift > CELL_METRES:
                print(f"{key}: paired {point} positions differ by up to {drift:.1f} m", file=sys.stderr)


def paired_stats(old, new):
    return [statistics.median(old), statistics.median(new),
            statistics.median(n - o for o, n in zip(old, new))]


def write_details(grouped, baseline_effect=None):
    writer = csv.writer(sys.stdout, lineterminator="\n")
    extra_header = ["baseline_effect"] if baseline_effect else []
    extra_label = [baseline_effect] if baseline_effect else []
    writer.writerow(["scene", *extra_header, "effect", "metric", "baseline", "candidate", "paired_delta", "repeats"])
    for (scene, effect), pairs in grouped.items():
        def summary(metric, old, new):
            writer.writerow([scene, *extra_label, effect, metric,
                             *(f"{v:.3f}" for v in paired_stats(old, new)), len(old)])
        summary("stereo_fps", [o["stereo_fps"] for o,n in pairs], [n["stereo_fps"] for o,n in pairs])
        summary("distance_m", [o["metres"] for o,n in pairs], [n["metres"] for o,n in pairs])
        for name in ("app_ms", "gpu_fraction", "gpu_mhz", "temperature_c"):
            if all(name in result["runtime"] for pair in pairs for result in pair):
                summary(f"runtime_{name}_median", [o["runtime"][name]["median"] for o,n in pairs],
                        [n["runtime"][name]["median"] for o,n in pairs])
        common = set.intersection(*(set(r["passes"]) for pair in pairs for r in pair))
        missing = set.union(*(set(r["passes"]) for pair in pairs for r in pair)) - common
        if missing:
            print(f"{scene} {effect}: incomplete pass comparisons for {', '.join(sorted(missing))}", file=sys.stderr)
        for name in sorted(common):
            for quantile in ("median", "p90"):
                summary(f"{name}_gpu_ms_{quantile}", [o["passes"][name]["gpu_ms"][quantile] for o,n in pairs],
                        [n["passes"][name]["gpu_ms"][quantile] for o,n in pairs])


def effects(args):
    report, rows = read_report(args.report)
    if args.baseline not in report["effects"] or len(report["effects"]) < 2:
        raise ValueError(f"The report must include {args.baseline} and at least one other effect")
    grouped = collections.defaultdict(list)
    for (scene, effect, repeat), after in sorted(rows.items()):
        if effect != args.baseline:
            grouped[scene, effect].append((rows[scene, args.baseline, repeat], after))
    validate_pairs(grouped)
    if args.details:
        write_details(grouped, args.baseline)
        return
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["scene", "baseline", "effect", "repeats", "baseline_fps", "effect_fps", "delta_fps",
                     "baseline_gpu_ms", "effect_gpu_ms", "delta_gpu_ms", "delta_gpu_p90_ms"])
    for (scene, effect), pairs in grouped.items():
        before, after = zip(*pairs)
        values = paired_stats([r["stereo_fps"] for r in before], [r["stereo_fps"] for r in after])
        if all("frame" in r["passes"] for r in (*before, *after)):
            for quantile in ("median", "p90"):
                stats_ms = paired_stats([r["passes"]["frame"]["gpu_ms"][quantile] for r in before],
                                        [r["passes"]["frame"]["gpu_ms"][quantile] for r in after])
                values.extend(stats_ms if quantile == "median" else stats_ms[2:])
        else:
            values.extend([None] * 4)
        writer.writerow([scene, args.baseline, effect, len(pairs),
                         *("" if v is None else f"{v:.3f}" for v in values)])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="action", required=True)
    record = sub.add_parser("run", help="launch and measure driving routes")
    record.add_argument("--scene", action="append", choices=SCENES)
    record.add_argument("--effect", action="append", choices=EFFECTS)
    record.add_argument("--serial", help="ADB serial for the headset")
    record.add_argument("--repeats", type=int, help="repetitions per scene and effect (default 3)")
    record.add_argument("--resume", action="store_true", help="verify saved drives and finish this report")
    record.add_argument("--system-load", action="store_true", help="record Android CPU usage, thermal state and battery")
    record.add_argument("--timeout", type=float, default=90, help="seconds allowed per route")
    record.add_argument("--out", type=Path, required=True)
    diff = sub.add_parser("compare", help="print paired report differences as CSV")
    diff.add_argument("base", type=Path)
    diff.add_argument("candidate", type=Path)
    effect_diff = sub.add_parser("effects", help="compare effects within one report as CSV")
    effect_diff.add_argument("report", type=Path)
    effect_diff.add_argument("--baseline", choices=EFFECTS, default="full")
    effect_diff.add_argument("--details", action="store_true", help="include individual GPU passes and runtime metrics")
    args = parser.parse_args()
    try:
        {"run": run, "compare": compare, "effects": effects}[args.action](args)
    except (ValueError, OSError, KeyError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Benchmark failed: {error}\n")


if __name__ == "__main__":
    main()
