"""How long builds and tests usually take, from what Ninja and CTest record about earlier runs."""
from __future__ import annotations

import heapq
import statistics
from pathlib import Path


def test_times(build: Path) -> dict[str, float]:
    """CTest's average seconds per test ("name runs average", up to a line "---")."""
    times = {}
    try:
        lines = (build / "Testing/Temporary/CTestCostData.txt").read_text().splitlines()
    except OSError:
        return times
    for line in lines:
        if line == "---":
            break
        fields = line.rsplit(" ", 2)
        try:
            if len(fields) == 3 and int(fields[1]) > 0:
                times[fields[0]] = float(fields[2])
        except ValueError:
            continue
    return times


def tests_left(
    waiting: list[str], running: dict[str, float], usual: dict[str, float], jobs: int
) -> float | None:
    """Seconds until the last test ends: the waiting ones, longest first, go to the first free job.

    `running` maps a test to the seconds it has run. A test without history counts as a typical
    one; None when there is no history at all.
    """
    if not waiting and not running:
        return 0.0
    if not usual:
        return None
    typical = statistics.median(usual.values())
    slots = [max(0.0, usual.get(name, typical) - ran) for name, ran in running.items()]
    slots += [0.0] * (jobs - len(slots))
    heapq.heapify(slots)
    for seconds in sorted((usual.get(name, typical) for name in waiting), reverse=True):
        heapq.heappush(slots, heapq.heappop(slots) + seconds)
    return max(slots)


class BorrowedBuildTimes:
    """Time left of a full build in a new worktree, from the main checkout's Ninja log."""

    def __init__(self, log: Path, jobs: int):
        self.steps: dict[str, tuple] = {}
        self.jobs = jobs
        self.done = 0.0
        try:
            lines = log.read_text(errors="replace").splitlines()
        except OSError:
            lines = []
        for line in lines:
            fields = line.split("\t")
            if len(fields) == 5 and fields[0].isdigit() and fields[1].isdigit():
                start, end, _, output, command = fields
                # The outputs of one step share these three values.
                self.steps[output] = (int(start), int(end), command)
        self.total = sum((end - start) / 1000 for start, end, _ in set(self.steps.values()))

    def finished(self, description: str) -> None:
        for word in description.split():
            step = self.steps.get(word)
            if step:
                self.done += (step[1] - step[0]) / 1000
                return

    def left(self, elapsed: float) -> float | None:
        if not self.total:
            return None
        # Work done per second; the number of jobs until enough of the build has been seen.
        speed = self.done / elapsed if elapsed > 20 and self.done else self.jobs
        return max(0.0, self.total - self.done) / speed
