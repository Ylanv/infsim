#!/usr/bin/env python3
"""Runs the experiment sweeps behind docs/experiments.html.

Calls the simulator binary once per (configuration, policy, seed), reads the
summary it prints, and writes docs/data/experiments.json. Only the Python
standard library is used, so no setup is needed beyond building `inf`.

    python3 scripts/sweep.py [--bin build/inf] [--seeds 10]

All results come from one spec-derived, uncalibrated cost model (gtx1660_1b);
treat them as preliminary.
"""

import argparse
import csv
import json
import re
import statistics
import subprocess
import tempfile
from pathlib import Path

POLICIES = ["fcfs", "skip-ahead"]
RATES = [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14]
CAPACITY_RATE = 6  # below the ~8.3 req/s compute capacity
BLOCKS = [600, 700, 800, 1000, 1200, 1500, 2000, 3000, 5304]
TIMELINE_BLOCKS = 800
TIMELINE_SEED = 1
TIMELINE_POINTS = 600

SUMMARY_PATTERNS = {
    "tokens_per_s": r"throughput\s+([\d.]+) tokens/s",
    "requests_per_s": r"throughput\s+[\d.]+ tokens/s, ([\d.]+) requests/s",
    "preemptions": r"preemptions\s+(\d+)",
    "kv_utilization": r"KV utilization\s+([\d.]+) %",
    "mean_batch": r"mean batch\s+([\d.]+)",
    "window_s": r"window\s+([\d.]+) s",
}
LATENCY_NAMES = {"TTFT": "ttft", "E2E": "e2e", "TPOT": "tpot",
                 "queueing": "queueing"}
LATENCY_RE = re.compile(
    r"^\s+(TTFT|E2E|TPOT|queueing)\s+mean\s+([\d.]+)\s+p50\s+([\d.]+)"
    r"\s+p95\s+([\d.]+)\s+p99\s+([\d.]+)", re.M)


def run(binary, out_dir, **flags):
    cmd = [str(binary)]
    for key, value in flags.items():
        cmd += ["--" + key.replace("_", "-"), str(value)]
    cmd += ["--out", str(out_dir)]
    text = subprocess.run(cmd, check=True, capture_output=True,
                          text=True).stdout
    result = {}
    for key, pattern in SUMMARY_PATTERNS.items():
        match = re.search(pattern, text)
        if not match:
            raise RuntimeError(f"no '{key}' in output of {' '.join(cmd)}")
        result[key] = float(match.group(1))
    for name, mean, p50, p95, p99 in LATENCY_RE.findall(text):
        short = LATENCY_NAMES[name]
        result[f"{short}_mean_ms"] = float(mean)
        result[f"{short}_p50_ms"] = float(p50)
        result[f"{short}_p99_ms"] = float(p99)
    return result


def aggregate(runs):
    """Median and min/max across seeds for every metric."""
    out = {}
    for key in runs[0]:
        values = [r[key] for r in runs]
        out[key] = {"median": statistics.median(values),
                    "min": min(values), "max": max(values)}
    return out


def sweep(binary, tmp, seeds, configs):
    rows = []
    for config in configs:
        for policy in POLICIES:
            runs = [run(binary, tmp, admission=policy, seed=seed, **config)
                    for seed in seeds]
            rows.append({**config, "policy": policy, **aggregate(runs)})
            print(config, policy, "done")
    return rows


def timeline(binary, tmp, policy):
    """Requests in the system (arrived, not finished) and preemptions over
    time for one run, sampled at TIMELINE_POINTS evenly spaced times."""
    run(binary, tmp, admission=policy, seed=TIMELINE_SEED,
        rate=CAPACITY_RATE, num_blocks=TIMELINE_BLOCKS)
    with open(Path(tmp) / "requests.csv", newline="") as f:
        requests = list(csv.DictReader(f))
    with open(Path(tmp) / "steps.csv", newline="") as f:
        steps = list(csv.DictReader(f))
    arrivals = sorted(int(r["arrival_us"]) for r in requests)
    finishes = sorted(int(r["finish_us"]) for r in requests)
    end = finishes[-1]
    points, a, f_, s_ = [], 0, 0, 0
    for k in range(1, TIMELINE_POINTS + 1):
        t = end * k / TIMELINE_POINTS
        while a < len(arrivals) and arrivals[a] <= t:
            a += 1
        while f_ < len(finishes) and finishes[f_] <= t:
            f_ += 1
        preempted = 0
        while s_ < len(steps) and int(steps[s_]["start_us"]) <= t:
            preempted += int(steps[s_]["num_preempted"])
            s_ += 1
        points.append({"t_s": round(t / 1e6, 2), "in_system": a - f_,
                       "preempted": preempted})
    return points


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--bin", default="build/inf")
    parser.add_argument("--seeds", type=int, default=10)
    parser.add_argument("--out", default="docs/data/experiments.json")
    args = parser.parse_args()
    seeds = list(range(1, args.seeds + 1))
    with tempfile.TemporaryDirectory() as tmp:
        data = {
            "preset": "gtx1660_1b",
            "requests_per_run": 1000,
            "seeds": seeds,
            "rate_sweep": sweep(args.bin, tmp, seeds,
                                [{"rate": r} for r in RATES]),
            "blocks_sweep": sweep(args.bin, tmp, seeds,
                                  [{"rate": CAPACITY_RATE, "num_blocks": b}
                                   for b in BLOCKS]),
            "timeline": {
                "rate": CAPACITY_RATE, "num_blocks": TIMELINE_BLOCKS,
                "seed": TIMELINE_SEED,
                **{p: timeline(args.bin, tmp, p) for p in POLICIES},
            },
        }
    Path(args.out).parent.mkdir(parents=True, exist_ok=True)
    Path(args.out).write_text(json.dumps(data, indent=1))
    print("wrote", args.out)


if __name__ == "__main__":
    main()
