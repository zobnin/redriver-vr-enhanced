"""Offline regression checks for logcat captures and paired route comparisons."""
import argparse
from contextlib import redirect_stdout, redirect_stderr
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

if __package__:
    from . import benchmark
else:
    import benchmark


class BenchmarkTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.log = Path(folder.name) / "logcat.txt"
        self.messages = [
            "START city=chicago-day effect=full width=1680 height=1760 facades=1 skyline=1 distant=1 bilinear=0 start_x=10 start_z=20",
            "GPU frame=0 pass=eye eye=0 ns=1000000 cpu_ns=100",
            "GPU frame=0 pass=eye eye=1 ns=2000000 cpu_ns=150",
            "GPU frame=1 pass=eye eye=0 ns=99000000 cpu_ns=100",
            "GPU frame=2 pass=eye eye=0 ns=2500000 cpu_ns=100",
            "GPU frame=2 pass=eye eye=1 ns=2500000 cpu_ns=100",
            "GPU frame=3 pass=frame eye=-1 ns=6000000 cpu_ns=100",
            "GPU frame=4 pass=frame eye=-1 ns=8000000 cpu_ns=100",
            "GPU_META supported=1 disjoint=0 dropped=1 reported=7",
            "END frames=720 elapsed_ns=10000000000 metres=110 mid_x=10 mid_z=14000 end_x=10 end_z=28180",
        ]

    def parse(self, effect="full"):
        self.log.write_text("".join(f"{i}.000 501 503 I QuestPerf: {m}\n" for i, m in enumerate(self.messages)))
        return benchmark.parse_run(self.log, "501", "chicago-day", effect)

    def test_stereo_pairs_and_route_checkpoints(self):
        run = self.parse()
        eye = run["passes"]["eye"]
        self.assertEqual(eye["incomplete_frames"], 1)
        self.assertEqual(eye["gpu_ms"]["samples"], 2)
        self.assertAlmostEqual(eye["gpu_ms"]["p90"], 4.8)
        self.assertEqual(run["passes"]["frame"]["gpu_ms"]["median"], 7)
        self.assertEqual(run["stereo_fps"], 72)
        self.assertEqual([run[k] for k in ("start_world", "mid_world", "end_world")],
                         [[10, 20], [10, 14000], [10, 28180]])
        self.messages[-1] = self.messages[-1].split(" mid_x")[0]
        self.assertIsNone(self.parse()["mid_world"])

    def test_truncated_gpu_log_is_rejected(self):
        self.messages.pop(2)
        with self.assertRaisesRegex(ValueError, "received 6 of 7"):
            self.parse()

    def test_runtime_only_requires_complete_intervals_and_no_gpu_queries(self):
        self.messages = [self.messages[0].replace("effect=full", "effect=full-runtime"),
                         "GAP frame=5 x=100 z=40 interval_ns=27777778", self.messages[-1] + " gaps=1"]
        run = self.parse("full-runtime")
        self.assertEqual(run["passes"], {})
        self.assertEqual(run["long_intervals"], {"count": 1, "longest_ms": 27.777778})
        self.messages[1] = "GAPS 5:100:40:27777778"
        self.assertEqual(self.parse("full-runtime")["long_intervals"], run["long_intervals"])
        self.messages.insert(1, "GPU_META supported=1 disjoint=0 dropped=0 reported=0")
        with self.assertRaisesRegex(ValueError, "GPU queries"):
            self.parse("full-runtime")
        del self.messages[1:3]
        with self.assertRaisesRegex(benchmark.IncompleteCapture, "frame interval"):
            self.parse("full-runtime")

    def test_runtime_counters_exclude_headset_shell_and_startup(self):
        self.parse()
        messages = [
            "0.700 501 509 I VrApi: FPS=20/90,CPU4/GPU=8/5,2361/599MHz",
            "4.000 999 503 I VrApi: FPS=72/90,CPU4/GPU=8/5,2361/599MHz",
            "4.001 501 509 I VrApi: FPS=38/72,CPU4/GPU=4/4,1920/640MHz,TW=1.43ms,Free=3500MB,LCnt=5(DR0)",
            "5.001 501 509 I VrApi: FPS=50/72,CPU4/GPU=4/4,1920/640MHz,TW=1.33ms,Free=3520MB,LCnt=5(DR0)",
        ]
        lines = sorted(self.log.read_text().splitlines() + messages, key=lambda line: float(line.split()[0]))
        self.log.write_text("\n".join(lines))
        runtime = benchmark.parse_run(self.log, "501", "chicago-day", "full")["runtime"]
        self.assertEqual((runtime["fps"]["min"], runtime["fps"]["max"]), (38, 50))
        self.assertEqual(runtime["gpu_mhz"]["median"], 640)
        self.assertAlmostEqual(runtime["timewarp_ms"]["median"], 1.38)

    def test_effect_and_renderer_settings_must_match_request(self):
        with self.assertRaisesRegex(ValueError, "Unexpected measurement start"):
            self.parse(effect="no-water-detail")
        before = dict(self.parse(), repeat=1)
        after = dict(before, renderer_settings={**before["renderer_settings"], "facades": 0})
        with self.assertRaisesRegex(ValueError, "Different facades"):
            benchmark.validate_pairs({("chicago-day", "full"): [(before, after)]})

    def test_archive_defaults_and_tuned_comparisons(self):
        before = dict(self.parse(), repeat=1)
        # Already-written JSON summaries only have the original four switches.
        before["renderer_settings"] = {k: before["renderer_settings"][k] for k in benchmark.SWITCHES}
        legacy_start = self.messages[0]
        knobs = dict.fromkeys(benchmark.PERCENTAGES, 100)
        key = ("chicago-day", "full")
        for name in knobs:
            for value in (0, 100, 200):
                with self.subTest(name=name, value=value):
                    tuning = {**knobs, name: value}
                    self.messages[0] = legacy_start + "".join(f" {k}={v}" for k, v in tuning.items())
                    after = dict(self.parse(), repeat=2)
                    self.assertEqual(after["renderer_settings"][name], value)
                    if value == 100:
                        benchmark.validate_pairs({key: [(before, after)]})
                        benchmark.check_repeat_settings([before, after])
                    else:
                        with self.assertRaisesRegex(ValueError, "Different " + name):
                            benchmark.validate_pairs({key: [(before, after)]})
                        with self.assertRaisesRegex(ValueError, "Different " + name):
                            benchmark.check_repeat_settings([before, after])
        self.messages[0] = legacy_start + " streetDensity=100"
        with self.assertRaisesRegex(ValueError, "missing treeVariation"):
            self.parse()
        self.messages[0] = legacy_start + " treeVariation=201 streetDensity=0 eventFrequency=0 ambienceVolume=0"
        with self.assertRaisesRegex(ValueError, "Invalid treeVariation"):
            self.parse()

    def test_lost_stream_line_can_be_recovered_from_android_buffer(self):
        self.parse()
        full = self.log.read_text()
        self.messages.pop(2)
        with self.assertRaises(benchmark.IncompleteCapture):
            self.parse()
        truncated = self.log.read_text()
        with patch.object(benchmark, "command", return_value=full) as adb, redirect_stderr(io.StringIO()):
            row = benchmark.verify_capture(["adb"], self.log.parent, "501", "chicago-day", "full")
        self.assertIn("--pid=501", adb.call_args.args[0])
        self.assertEqual(row["log_file"], "logcat-buffer.txt")
        self.assertEqual(row["passes"]["eye"]["gpu_ms"]["samples"], 2)
        self.assertEqual(self.log.read_text(), truncated)
        with patch.object(benchmark, "command", return_value=truncated), redirect_stderr(io.StringIO()):
            with self.assertRaisesRegex(benchmark.IncompleteCapture, "both logs retained"):
                benchmark.verify_capture(["adb"], self.log.parent, "501", "chicago-day", "full")

    def test_resume_revalidates_saved_drives_and_preserves_failed_attempt(self):
        self.parse()
        full = self.log.read_text()
        folder = self.log.parent / "report"
        done = folder / "01-chicago-day-full"
        failed = folder / "01-chicago-day-no-haze"
        done.mkdir(parents=True)
        failed.mkdir()
        partial = full.split("GPU_META")[0]
        (done / "logcat.txt").write_text(partial)
        (done / "logcat-buffer.txt").write_text(full)
        (failed / "logcat.txt").write_text(partial.replace("effect=full", "effect=no-haze"))
        device = {"serial": "Q3", "apk_sha256": "a" * 64}
        report = {"schema": 1, "complete": False, "device": device, "repeats": 1,
                  "scenes": ["chicago-day"], "effects": ["full", "no-haze"], "runs": []}
        benchmark.save_json(folder / "report.json", report)
        args = argparse.Namespace(resume=True, out=folder, serial=None, timeout=60,
                                  scene=None, effect=None, repeats=None)

        def finish(adb, scene, effect, dest, timeout):
            dest.mkdir()
            log = dest / "logcat.txt"
            log.write_text(full.replace("effect=full", "effect=" + effect))
            return benchmark.verify_capture(adb, dest, "501", scene, effect)

        with patch.object(benchmark, "select_adb", return_value=["adb"]), \
             patch.object(benchmark, "identify", return_value=device) as identify, \
             patch.object(benchmark, "command"), patch.object(benchmark, "collect", side_effect=finish) as collect, \
             redirect_stdout(io.StringIO()):
            benchmark.run(args)
            finished = json.loads((folder / "report.json").read_text())
            self.assertTrue(finished["complete"])
            self.assertEqual([r["directory"] for r in finished["runs"]],
                             [done.name, failed.name + "-attempt-02"])
            self.assertEqual(finished["runs"][0]["log_file"], "logcat-buffer.txt")
            self.assertEqual((done / "logcat.txt").read_text(), partial)
            self.assertEqual((failed / "logcat.txt").read_text(), partial.replace("effect=full", "effect=no-haze"))
            benchmark.run(args)
            collect.assert_called_once()
            for key, value in (("scene", ["havana-dusk"]), ("effect", ["full"]), ("repeats", 3)):
                with self.subTest(key=key), patch.object(args, key, value), self.assertRaisesRegex(ValueError, "different"):
                    benchmark.run(args)
            for key, value in (("serial", "another-headset"), ("apk_sha256", "b" * 64)):
                identify.return_value = {**device, key: value}
                with self.subTest(key=key), self.assertRaises(ValueError):
                    benchmark.run(args)
            with patch.object(args, "resume", False), self.assertRaisesRegex(ValueError, "must be empty"):
                benchmark.run(args)
            collect.assert_called_once()


if __name__ == "__main__":
    unittest.main()
