#!/usr/bin/env python3
"""Summarize BrickDJP perf.log (Phase 0 measurement).

Usage: python3 tools/analyze_perf.py [perf.log ...]
Groups PERF lines by (mt, rate, src) and reports render_pct
(cost of one second of audio as a share of real time; budget 35%),
ring minimum, warm render time, and underruns.
"""
import re
import statistics
import sys
from collections import defaultdict

LINE = re.compile(r"PERF\s+(.*)")
FIELD = re.compile(r"(\w+)=([-\d.]+)")


def parse(path):
    rows = []
    with open(path, encoding="utf-8", errors="ignore") as handle:
        for line in handle:
            match = LINE.search(line)
            if not match:
                continue
            row = {k: float(v) for k, v in FIELD.findall(match.group(1))}
            if "render_pct" in row:
                rows.append(row)
    return rows


def main(argv):
    paths = argv[1:] or ["perf.log"]
    rows = []
    for path in paths:
        rows.extend(parse(path))
    if not rows:
        print("no PERF lines found")
        return 1
    groups = defaultdict(list)
    for row in rows:
        key = (int(row.get("mt", 0)), row.get("rate", 1.0),
               int(row.get("src", 0)))
        groups[key].append(row)
    print(f"{'mt':>2} {'rate':>7} {'src':>6} {'n':>4} "
          f"{'render% med':>11} {'max':>7} {'ring_min':>8} "
          f"{'warm_ms avg':>11} {'underruns':>9}  verdict")
    for key in sorted(groups):
        group = groups[key]
        render = [r["render_pct"] for r in group]
        ring_min = min(r.get("ring_min", 0) for r in group)
        warm = [r["warm_ms"] / r["warm"] for r in group if r.get("warm")]
        underruns = int(sum(r.get("underruns", 0) for r in group))
        median = statistics.median(render)
        verdict = "OK" if median <= 35 else "OVER BUDGET"
        if underruns:
            verdict += " +UNDERRUNS"
        print(f"{key[0]:>2} {key[1]:>7.4f} {key[2]:>6} {len(group):>4} "
              f"{median:>11.1f} {max(render):>7.1f} {int(ring_min):>8} "
              f"{(statistics.mean(warm) if warm else 0):>11.0f} "
              f"{underruns:>9}  {verdict}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
