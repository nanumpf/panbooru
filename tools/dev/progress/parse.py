"""Reads the output of Ninja and CTest line by line."""
from __future__ import annotations

import re

ANSI = re.compile(r"\x1b\[[0-9;]*[A-Za-z]")
# What the runner sets NINJA_STATUS to: "[done/total seconds-left] step".
NINJA_STEP = re.compile(r"^\[(\d+)/(\d+) (\S+)\] (.*)$")
NINJA_FAILED = re.compile(r"^FAILED: (?:\[code=\d+\] )?(.+?)\s*$")
TEST_START = re.compile(r"^\s*Start\s+\d+: (.+?)\s*$")
TEST_RESULT = re.compile(r"^\s*(\d+)/(\d+) Test\s+#\d+: (.+?) \.*\s*(\*\*\*)?(.+?)\s+([\d.]+) sec")
TEST_SUMMARY = re.compile(r"^\d+% tests passed")
TEST_LISTED = re.compile(r"^\s*Test\s+#\d+: (.+?)\s*$")
# A failure's output is cut to its end: that is where the reason is.
OUTPUT_LIMIT = 20_000


def add_output(failure: dict, line: str) -> None:
    failure["output"] = (failure["output"] + line + "\n")[-OUTPUT_LIMIT:]


class NinjaOutput:
    def __init__(self):
        self.done = 0
        self.total = 0
        self.left: float | None = None
        self.step = ""
        self.failures: list[dict] = []
        self._failure: dict | None = None
        self._skip_command = False

    def feed(self, line: str) -> bool:
        """True when the line reports a finished step."""
        step = NINJA_STEP.match(line)
        if step:
            self._failure = None
            self.done, self.total = int(step[1]), int(step[2])
            self.step = step[4]
            try:
                self.left = float(step[3])
            except ValueError:
                self.left = None  # Ninja prints "?" until it can tell
            return True
        failed = NINJA_FAILED.match(line)
        if failed:
            self._failure = {"name": failed[1], "reason": "did not build", "output": ""}
            self.failures.append(self._failure)
            self._skip_command = True  # the next line is the whole compiler command
        elif self._failure is not None:
            if self._skip_command:
                self._skip_command = False
            elif not line.startswith("ninja: "):
                add_output(self._failure, line)
        return False


class CTestOutput:
    def __init__(self):
        self.done = 0
        self.total = 0
        self.running: list[str] = []
        self.finished: set[str] = set()
        self.failures: list[dict] = []
        self._failure: dict | None = None

    def feed(self, line: str) -> None:
        started = TEST_START.match(line)
        if started:
            self._failure = None
            self.running.append(started[1])
            return
        result = TEST_RESULT.match(line)
        if result:
            self._failure = None
            self.done, self.total = int(result[1]), int(result[2])
            name, verdict = result[3], result[5]
            self.finished.add(name)
            if name in self.running:
                self.running.remove(name)
            if verdict != "Passed" and not verdict.startswith(("Skipped", "Not Run (Disabled)")):
                self._failure = {"name": name, "reason": verdict, "output": ""}
                self.failures.append(self._failure)
        elif TEST_SUMMARY.match(line):
            self._failure = None
        elif self._failure is not None:
            add_output(self._failure, line)
