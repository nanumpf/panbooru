"""Tests of the progress tools: python3 -B tools/dev/progress/test_progress.py (ctest: devprogress)."""
import http.client
import os
import signal
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import common
import estimate
import parse
import runner
import server


def record(**changes):
    now = time.time()
    return {"id": "1", "path": tempfile.gettempdir(), "label": "dev", "status": "running",
            "started": now, "updated": now, "finished": None, **changes}


class Parsing(unittest.TestCase):
    def test_ninja_steps_and_failures(self):
        output = parse.NinjaOutput()
        for line in ("[1/9 ?] Building a", "[2/9 12] Building b", "FAILED: [code=1] src/b.o ",
                     "/usr/bin/c++ -c b.cpp", "b.cpp:1: error: no", "[3/9 11] Building c",
                     "c.cpp: warning", "ninja: build stopped: subcommand failed."):
            output.feed(line)
        self.assertEqual((output.done, output.total, output.left), (3, 9, 11.0))
        self.assertEqual(output.failures, [
            {"name": "src/b.o", "reason": "did not build", "output": "b.cpp:1: error: no\n"}])

    def test_ninja_older_failure_line(self):
        output = parse.NinjaOutput()
        output.feed("FAILED: src/b.o")
        self.assertEqual(output.failures[0]["name"], "src/b.o")

    def test_ctest(self):
        output = parse.CTestOutput()
        for line in ("Test project /x", "      Start 84: searchbar", "      Start 14: albums",
                     "      Start  7: notes",
                     "  1/122 Test  #14: albums ...........................   Passed    0.05 sec",
                     "  2/122 Test  #84: searchbar ........................***Failed    1.20 sec",
                     "FAIL!  : Searchbar::opens()", "      Start 15: cover",
                     "  3/122 Test  #15: cover ............................***Skipped   0.01 sec"):
            output.feed(line)
        self.assertEqual((output.done, output.total, output.running), (3, 122, ["notes"]))
        self.assertEqual(output.failures, [{"name": "searchbar", "reason": "Failed",
                                            "output": "FAIL!  : Searchbar::opens()\n"}])
        output.feed("  4/122 Test  #7: notes ....***Exception: SegFault  0.30 sec")
        self.assertEqual(output.failures[1]["reason"], "Exception: SegFault")

    def test_long_output_keeps_its_end(self):
        failure = {"output": ""}
        for number in range(5000):
            parse.add_output(failure, f"line {number}")
        self.assertLessEqual(len(failure["output"]), parse.OUTPUT_LIMIT)
        self.assertTrue(failure["output"].endswith("line 4999\n"))


class Estimating(unittest.TestCase):
    def test_tests_left(self):
        usual = {"long": 60.0, "a": 10.0, "b": 10.0}
        self.assertEqual(estimate.tests_left(["a", "b", "long"], {}, usual, 2), 60)
        self.assertEqual(estimate.tests_left(["a", "b"], {}, usual, 1), 20)
        self.assertEqual(estimate.tests_left(["a"], {"long": 55.0}, usual, 1), 15)
        self.assertEqual(estimate.tests_left([], {"a": 99.0}, usual, 8), 0)
        self.assertEqual(estimate.tests_left(["new"], {}, usual, 8), 10)
        self.assertIsNone(estimate.tests_left(["a"], {}, {}, 8))

    def test_ctest_history(self):
        with tempfile.TemporaryDirectory() as folder:
            data = Path(folder, "Testing/Temporary/CTestCostData.txt")
            self.assertEqual(estimate.test_times(Path(folder)), {})
            data.parent.mkdir(parents=True)
            data.write_text("albums 329 0.39\nnever 0 0\n---\nalbums 1 9\n")
            self.assertEqual(estimate.test_times(Path(folder)), {"albums": 0.39})

    def test_borrowed_build_times(self):
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder, ".ninja_log")
            log.write_text("# ninja log v7\n0\t9000\t1\ta.o\taa\n0\t30000\t1\ta.o\tab\n"
                           "0\t10000\t1\tm1\tcc\n0\t10000\t1\tm2\tcc\n")
            times = estimate.BorrowedBuildTimes(log, 4)
            self.assertEqual(times.left(1), 10)  # 40 s of work, 4 jobs
            times.finished("Building CXX object a.o")
            self.assertEqual(times.left(30), 10)  # 30 s of work took 30 s
        self.assertIsNone(estimate.BorrowedBuildTimes(log, 4).left(1))

    def test_jobs_follow_inherits(self):
        presets = common.ROOT / "CMakePresets.json"
        self.assertEqual(runner.test_jobs(presets, "asan"), runner.test_jobs(presets, "dev"))
        self.assertEqual(runner.test_jobs(presets, "ci-realtime"), 1)


class Records(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.folder = Path(temporary.name)

    def add(self, name, **changes):
        common.write_record(self.folder / f"{name}.json", record(id=name, **changes))

    def ids(self):
        return [(r["id"], r["status"]) for r in common.visible_runs(self.folder)]

    def test_what_the_page_shows(self):
        now = time.time()
        self.add("old", status="passed", started=now - 90, finished=now - 80)
        self.add("new", status="failed", started=now - 50, finished=now - 40)
        self.add("asan", label="asan", status="passed", started=now - 70, finished=now - 60)
        self.add("gone", path="/no/such/worktree")
        (self.folder / "broken.json").write_text("{")
        self.assertEqual(self.ids(), [("new", "failed"), ("asan", "passed")])
        self.add("running")
        self.assertEqual(self.ids(), [("running", "running"), ("asan", "passed")])

    def test_silent_run_is_stopped(self):
        self.add("killed", updated=time.time() - common.SILENT_AFTER - 1)
        self.assertEqual(self.ids(), [("killed", "stopped")])

    def test_prune_keeps_running_and_other_slots(self):
        now = time.time()
        self.add("done", status="passed", finished=now)
        self.add("busy")
        self.add("other", label="asan", status="passed", finished=now)
        common.prune(self.folder, record())
        self.assertEqual({p.stem for p in self.folder.glob("*.json")}, {"busy", "other"})

    def test_server(self):
        self.add("one")
        page = server.Server(0, self.folder)
        threading.Thread(target=page.serve_forever, daemon=True).start()
        self.addCleanup(page.server_close)
        self.addCleanup(page.shutdown)

        def get(path, host=None):
            connection = http.client.HTTPConnection("127.0.0.1", page.server_port, timeout=5)
            connection.request("GET", path, headers={"Host": host} if host else {})
            reply = connection.getresponse()
            body = reply.read()
            connection.close()
            return reply.status, body

        self.assertIn(b"Builds and tests", get("/")[1])
        self.assertIn(b'"id": "one"', get("/api/runs")[1])
        self.assertEqual(get("/../common.py")[0], 404)
        self.assertEqual(get("/api/runs", "evil.example")[0], 403)


class Terminating(unittest.TestCase):
    def test_terminated_run_says_stopped_and_ends_its_child(self):
        with tempfile.TemporaryDirectory() as folder:
            tools = Path(folder, "bin")
            tools.mkdir()
            fake = tools / "cmake"
            fake.write_text(f"#!/bin/sh\necho $$ > {folder}/child\nexec sleep 60\n")
            fake.chmod(0o755)
            code = ("import sys; sys.path.insert(0, sys.argv[1]); import common, runner; "
                    "from pathlib import Path; common.ROOT = Path(sys.argv[2]); "
                    "runner.ensure_server = lambda: False; sys.exit(runner.main([], ''))")
            process = subprocess.Popen(
                [sys.executable, "-B", "-c", code, str(Path(__file__).parent), folder],
                env={**os.environ, "PATH": f"{tools}:{os.environ['PATH']}",
                     "PANBOORU_PROGRESS_DIR": f"{folder}/records"},
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
            child = Path(folder, "child")
            deadline = time.time() + 20
            while not (child.exists() and child.read_text().strip()) and time.time() < deadline:
                time.sleep(0.05)
            process.send_signal(signal.SIGTERM)
            self.assertEqual(process.wait(20), 130)
            runs = common.visible_runs(Path(folder, "records"))
            self.assertEqual([r["status"] for r in runs], ["stopped"])
            with self.assertRaises(ProcessLookupError):
                os.kill(int(child.read_text()), 0)


if __name__ == "__main__":
    unittest.main()
