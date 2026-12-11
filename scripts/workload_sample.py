#!/usr/bin/env python3
"""Exports one generated workload for the workload figure on the Project page.

Runs the simulator with the default workload (seed 42, 1,000 requests, 2
requests/s) and keeps what the generator produced: arrival times, prompt
lengths and true output lengths (a request finishes exactly at its true
length, so requests.csv holds it). Writes docs/data/workload.json.

    python3 scripts/workload_sample.py [--bin build/inf]
"""

import argparse
import csv
import json
import subprocess
import tempfile
from pathlib import Path

SEED, REQUESTS, RATE = 42, 1000, 2


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--bin", default="build/inf")
    parser.add_argument("--out", default="docs/data/workload.json")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run([args.bin, "--seed", str(SEED), "--requests", str(REQUESTS),
                        "--rate", str(RATE), "--out", tmp],
                       check=True, capture_output=True)
        with open(Path(tmp) / "requests.csv", newline="") as f:
            rows = sorted(csv.DictReader(f), key=lambda r: int(r["id"]))
    data = {
        "seed": SEED, "rate": RATE,
        "arrival_s": [round(int(r["arrival_us"]) / 1e6, 4) for r in rows],
        "prompt": [int(r["prompt_tokens"]) for r in rows],
        "output": [int(r["output_tokens"]) for r in rows],
    }
    Path(args.out).write_text(json.dumps(data, separators=(",", ":")))
    print("wrote", args.out)


if __name__ == "__main__":
    main()
