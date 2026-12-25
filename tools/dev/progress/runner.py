"""tools/dev/check: runs the build and the tests and records their progress for the page."""
from __future__ import annotations

import contextlib
import fcntl
import http.client
import json
import os
import re
import signal
import subprocess
import sys
import threading
import time
from pathlib import Path

import common
import estimate
import parse

JOBS = os.cpu_count() or 4
APP_ONLY = "app only"


class Stopped(Exception):
    pass


def clock(seconds: float) -> str:
    seconds = int(seconds + 0.5)
    hours, rest = divmod(seconds, 3600)
    return f"{hours}:{rest // 60:02}:{rest % 60:02}" if hours else f"{rest // 60}:{rest % 60:02}"


def about(seconds: float | None) -> str:
    return "no estimate" if seconds is None else f"about {clock(seconds)}"


def test_jobs(presets: Path, name: str) -> int:
    """How many tests the preset runs at once, following `inherits`."""
    by_name = {p["name"]: p for p in json.loads(presets.read_text())["testPresets"]}
    while name in by_name:
        jobs = by_name[name].get("execution", {}).get("jobs")
        if jobs:
            return jobs
        parent = by_name[name].get("inherits", "")
        name = parent if isinstance(parent, str) else parent[0]
    return 1


def ninja_status(build: Path) -> str:
    """NINJA_STATUS for parse.NINJA_STEP. Ninja knows %E (seconds left) since 1.12."""
    try:
        cache = (build / "CMakeCache.txt").read_text(errors="replace")
        program = re.search(r"^CMAKE_MAKE_PROGRAM:\w+=(.+)$", cache, re.M)
        version = subprocess.run([program[1] if program else "ninja", "--version"],
                                 capture_output=True, text=True).stdout
        numbers = re.match(r"(\d+)\.(\d+)", version)
        if numbers and (int(numbers[1]), int(numbers[2])) >= (1, 12):
            return "[%f/%t %E] "
    except OSError:
        pass
    return "[%f/%t ?] "


class Run:
    """One run and its record. A thread rewrites the record every second."""

    def __init__(self, preset: str, label: str, phases: list[str]):
        self.build = common.ROOT / "build" / preset
        self.preset = preset
        self.folder = common.records_dir()
        self.main = common.main_checkout()
        now = time.time()
        self.path = self.folder / f"{int(now * 1000)}-{os.getpid()}.json"
        self.record = {
            "id": self.path.stem,
            "path": str(common.ROOT),
            "folder": common.ROOT.name,
            "main": common.ROOT == self.main,
            "branch": common.git("branch", "--show-current"),
            "label": label,
            "status": "running",
            "waiting": False,
            "started": now,
            "updated": now,
            "finished": None,
            "phases": [
                {"name": name, "state": "waiting", "started": None, "finished": None,
                 "done": 0, "total": 0, "left": None}
                for name in phases
            ],
            "step": "",
            "running": [],
            "failures": [],
        }
        self.child: subprocess.Popen | None = None
        self.refresh = lambda: None
        self.lock = threading.RLock()
        self.ended = threading.Event()
        self.folder.mkdir(parents=True, exist_ok=True)
        self.build.mkdir(parents=True, exist_ok=True)
        # A new file, not an emptied one: an earlier run may still be writing the old one.
        log = self.build / ("reload.log" if label == APP_ONLY else "check.log")
        log.unlink(missing_ok=True)
        self.log = log.open("w", encoding="utf-8")
        self.lock_file = (self.build / ".build-lock").open("w")
        common.prune(self.folder, self.record)
        self.save()
        self.writer = threading.Thread(target=self._keep_saving, daemon=True)
        self.writer.start()

    def save(self) -> None:
        with self.lock:
            self.refresh()
            self.record["updated"] = time.time()
            common.write_record(self.path, self.record)

    def _keep_saving(self) -> None:
        ticks = 0
        while not self.ended.wait(1):
            ticks += 1
            try:
                self.save()
                if ticks % 10 == 0:  # it quits when its files change or its worktree goes
                    ensure_server()
            except OSError as error:  # a full disk must not stop the build
                print(f"check: progress not recorded: {error}", file=sys.stderr)
                return

    def phase(self, name: str) -> dict:
        return next(p for p in self.record["phases"] if p["name"] == name)

    def begin(self, name: str, refresh) -> dict:
        with self.lock:
            phase = self.phase(name)
            phase.update(state="running", started=time.time())
            self.refresh = refresh
        self.save()
        return phase

    def end(self, phase: dict, ok: bool) -> None:
        with self.lock:
            self.refresh()
            self.refresh = lambda: None
            phase.update(state="done" if ok else "failed", finished=time.time(), left=None)
            self.record["running"] = []
            self.record["step"] = ""
        self.save()

    def execute(self, command: list[str], feed, env: dict | None = None,
                pass_fds: tuple = ()) -> int:
        """Runs a command, handing each output line to `feed` under the lock."""
        self.child = subprocess.Popen(
            command, cwd=common.ROOT, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace",
            env={**os.environ, **(env or {})}, pass_fds=pass_fds)
        for line in self.child.stdout:
            line = parse.ANSI.sub("", line.rstrip("\r\n"))
            self.log.write(line + "\n")
            with self.lock:
                feed(line)
        code = self.child.wait()
        self.log.flush()
        return code

    @contextlib.contextmanager
    def only_build(self, report: Reporter):
        """Waits until no other run builds in this folder: two Ninjas there damage its records."""
        try:
            fcntl.flock(self.lock_file, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            self.record["waiting"] = True
            self.save()
            report.say("Waiting", "for another build in this folder")
            fcntl.flock(self.lock_file, fcntl.LOCK_EX)
            self.record["waiting"] = False
            self.save()
        try:
            yield
        finally:
            self.end_child()  # when stopped: the next build starts after this one has ended
            fcntl.flock(self.lock_file, fcntl.LOCK_UN)

    def end_child(self) -> None:
        if self.child and self.child.poll() is None:
            self.child.terminate()
            try:
                self.child.wait(5)
            except subprocess.TimeoutExpired:
                self.child.kill()
                self.child.wait()

    def finish(self, status: str) -> None:
        self.end_child()
        self.ended.set()
        self.writer.join()
        with self.lock:
            self.refresh = lambda: None
            self.record.update(status=status, waiting=False, finished=time.time())
        self.save()
        self.log.close()


class Reporter:
    """The few lines the terminal gets; the page has the rest."""

    def __init__(self, quiet: bool):
        self.quiet = quiet
        self.quarter = 0

    def say(self, topic: str, text: str) -> None:
        if not self.quiet:
            print(f"{topic:<8}{text}", flush=True)

    def progress(self, name: str, phase: dict) -> None:
        if phase["total"] < 20:
            return
        quarter = 4 * phase["done"] // phase["total"]
        if quarter < self.quarter:  # Ninja counts again after it re-ran CMake
            self.quarter = quarter
        if self.quarter < quarter < 4:
            self.quarter = quarter
            left = "" if phase["left"] is None else f", about {clock(phase['left'])} left"
            self.say(name, f"{25 * quarter}%  {phase['done']}/{phase['total']}{left}")

    def failure(self, failure: dict) -> None:
        self.say("FAILED", f"{failure['name']} ({failure['reason']})")


def configure(run: Run, report: Reporter) -> bool:
    phase = run.begin("Configure", lambda: None)
    lines: list[str] = []
    code = run.execute(["cmake", "--preset", run.preset], lines.append,
                       pass_fds=(run.lock_file.fileno(),))
    if code:
        failure = {"name": "CMake", "reason": "did not configure", "output": ""}
        for line in lines:
            parse.add_output(failure, line)
        run.record["failures"].append(failure)
        report.failure(failure)
        if report.quiet:
            print("\n".join(lines))
    run.end(phase, code == 0)
    return code == 0


def build(run: Run, report: Reporter, target: str | None) -> bool:
    output = parse.NinjaOutput()
    borrowed = None
    # A new worktree has no history: Ninja can't tell the time left, the main checkout's log can.
    # It covers a build of everything, so not one of a single target.
    if not target and not (run.build / ".ninja_log").exists():
        borrowed = estimate.BorrowedBuildTimes(
            run.main / "build" / run.preset / ".ninja_log", JOBS + 2)
        if not borrowed.total:
            borrowed = None

    def refresh() -> None:
        left = borrowed.left(time.time() - phase["started"]) if borrowed else output.left
        phase.update(done=output.done, total=output.total, left=left)
        run.record["step"] = output.step

    raw: list[str] = []

    def feed(line: str) -> None:
        known = len(output.failures)
        if output.feed(line) and borrowed:
            borrowed.finished(output.step)
        if len(output.failures) > known:
            run.record["failures"].append(output.failures[-1])
            report.failure(output.failures[-1])
        refresh()
        report.progress("Build", phase)
        if report.quiet:
            raw.append(line)

    report.quarter = 0
    phase = run.begin("Build", lambda: None)
    run.refresh = refresh
    command = ["cmake", "--build", "--preset", run.preset]
    if target:
        command += ["--target", target]
    code = run.execute(command, feed, {"NINJA_STATUS": ninja_status(run.build)},
                       pass_fds=(run.lock_file.fileno(),))  # held on if this runner is killed
    if code and not output.failures:
        failure = {"name": "Build", "reason": f"exit status {code}, see {Path(run.log.name).name}", "output": ""}
        run.record["failures"].append(failure)
        report.failure(failure)
    run.end(phase, code == 0)
    if code and report.quiet:
        print("\n".join(raw))
    if code == 0:
        report.say("Build", f"done in {clock(phase['finished'] - phase['started'])}")
    return code == 0


def list_tests(run: Run, args: list[str]) -> list[str]:
    result = subprocess.run(["ctest", "--preset", run.preset, "-N", *args], cwd=common.ROOT,
                            capture_output=True, text=True, stdin=subprocess.DEVNULL)
    return [m[1] for m in map(parse.TEST_LISTED.match, result.stdout.splitlines()) if m]


def plan_tests(run: Run, args: list[str]) -> tuple[list[str], dict[str, float], int]:
    """The tests, their usual times (the main checkout's where this one has none) and the jobs.
    Puts the estimate on the waiting phase."""
    names = list_tests(run, args)
    usual = {**estimate.test_times(run.main / "build" / run.preset),
             **estimate.test_times(run.build)}
    jobs = test_jobs(common.ROOT / "CMakePresets.json", run.preset)
    with run.lock:
        run.phase("Tests").update(total=len(names),
                                  left=estimate.tests_left(names, {}, usual, jobs))
    return names, usual, jobs


def test(run: Run, report: Reporter, args: list[str]) -> bool:
    names, usual, jobs = plan_tests(run, args)
    output = parse.CTestOutput()
    since: dict[str, float] = {}

    def refresh() -> None:
        now = time.time()
        for name in output.running:
            since.setdefault(name, now)
        waiting = [n for n in names if n not in output.finished and n not in output.running]
        ran = {name: now - since[name] for name in output.running}
        phase.update(done=output.done, total=output.total or len(names),
                     left=estimate.tests_left(waiting, ran, usual, jobs))
        run.record["running"] = [
            {"name": name, "started": since[name], "usual": usual.get(name)}
            for name in output.running
        ]

    def feed(line: str) -> None:
        known = len(output.failures)
        output.feed(line)
        if len(output.failures) > known:
            run.record["failures"].append(output.failures[-1])
            report.failure(output.failures[-1])
        refresh()
        report.progress("Tests", phase)

    report.quarter = 0
    phase = run.begin("Tests", lambda: None)
    run.refresh = refresh
    code = run.execute(["ctest", "--preset", run.preset, *args], feed)
    if code and not output.failures:
        failure = {"name": "CTest", "reason": f"exit status {code}, see {Path(run.log.name).name}", "output": ""}
        run.record["failures"].append(failure)
        report.failure(failure)
    run.end(phase, code == 0)
    passed = output.done - len(output.failures)
    report.say("Tests", f"{passed}/{phase['total']} passed in "
                        f"{clock(phase['finished'] - phase['started'])}")
    return code == 0


def server_answers() -> bool:
    connection = http.client.HTTPConnection("127.0.0.1", common.port(), timeout=1)
    try:
        connection.request("GET", "/api/runs")
        return connection.getresponse().getheader(common.SERVER_HEADER) is not None
    except (OSError, http.client.HTTPException):
        return False
    finally:
        connection.close()


def ensure_server() -> bool:
    """Starts the page's server unless one answers. It outlives this run."""
    if server_answers():
        return True
    server = subprocess.Popen(
        [sys.executable, "-B", str(Path(__file__).with_name("server.py"))], cwd="/",
        stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
        start_new_session=True)
    for _ in range(30):
        time.sleep(0.1)
        if server_answers():
            return True
        if server.poll() is not None:  # the port is taken, perhaps by a server started just now
            return server_answers()
    return False


def stop(*_) -> None:
    raise Stopped


def main(argv: list[str], usage: str) -> int:
    extra: list[str] = []
    if "--" in argv:
        split = argv.index("--")
        argv, extra = argv[:split], argv[split + 1:]
    if argv in (["-h"], ["--help"]):
        print(usage.strip())
        return 0
    app_only = argv == ["--app"]
    if not app_only and argv not in ([], ["dev"], ["asan"]):
        print(f"check: unknown arguments {' '.join(argv)}; see --help", file=sys.stderr)
        return 2
    preset = argv[0] if argv and not app_only else "dev"

    for number in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
        signal.signal(number, stop)
    report = Reporter(quiet=app_only)
    new = not (common.ROOT / "build" / preset / "build.ninja").exists()
    phases = ["Configure", "Build", "Tests"]
    if app_only:
        phases = ["Configure", "Build"] if new else ["Build"]
    label = APP_ONLY if app_only else preset + (" (some tests)" if extra else "")
    run = Run(preset, label, phases)
    status = "stopped"
    try:
        if ensure_server():
            report.say("Page", f"http://localhost:{common.port()}")
        else:
            report.say("Page", f"not available: port {common.port()} is taken")
        if app_only:
            with run.only_build(report):
                ok = (not new or configure(run, report)) and build(run, report, "panbooru")
        else:
            with run.only_build(report):
                ok = configure(run, report)
                if ok:
                    names, _, _ = plan_tests(run, extra)
                    report.say("Plan", f"build, then {len(names)} tests "
                                       f"({about(run.phase('Tests')['left'])})")
                    ok = build(run, report, None)
            ok = ok and test(run, report, extra)
        status = "passed" if ok else "failed"
    except Stopped:
        print("check: stopped", file=sys.stderr)
    finally:
        for number in (signal.SIGTERM, signal.SIGINT, signal.SIGHUP):
            signal.signal(number, signal.SIG_IGN)
        run.finish(status)

    if not app_only:
        for failure in run.record["failures"]:
            print(f"\n=== {failure['name']}: {failure['reason']}\n{failure['output'].rstrip()}")
        took = clock(run.record["finished"] - run.record["started"])
        report.say("Done", f"{status} in {took}, full output in build/{preset}/check.log")
    return {"passed": 0, "failed": 1}.get(status, 130)
