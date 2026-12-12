#!/usr/bin/env python3
"""Create comparison plots from CARO and Static OMNeT++ CSV outputs."""
import argparse
import csv
import os
import matplotlib.pyplot as plt


def load(path):
    with open(path, newline="", encoding="utf-8") as f:
        return list(csv.DictReader(f))


def series(rows, key):
    return [float(r[key]) for r in rows]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--caro", default="results/caro_metrics.csv")
    ap.add_argument("--static", default="results/static_metrics.csv")
    ap.add_argument("--out", default="results/graphs")
    args = ap.parse_args()
    a, b = load(args.caro), load(args.static)
    os.makedirs(args.out, exist_ok=True)
    for key, ylabel, title, filename in [
        ("acceptance_ratio", "Admission ratio", "Service admission ratio", "admission_ratio.png"),
        ("avg_latency_ms", "Mean latency (ms)", "Mean service latency", "latency.png"),
        ("throughput_mbps", "Cumulative throughput proxy (Mbps)", "Throughput comparison", "throughput.png"),
        ("energy_proxy", "Normalized active-MEC energy proxy", "Energy proxy comparison", "energy_proxy.png"),
    ]:
        plt.figure()
        plt.plot(series(a, "time_s"), series(a, key), label="CARO")
        plt.plot(series(b, "time_s"), series(b, key), label="Static baseline")
        plt.xlabel("Simulation time (s)")
        plt.ylabel(ylabel)
        plt.title(title)
        plt.grid(True)
        plt.legend()
        plt.tight_layout()
        plt.savefig(os.path.join(args.out, filename), dpi=160)
        plt.close()

    # Dynamic slice priorities (CARO only).
    plt.figure()
    for key, label in [("urlcc_weight", "URLLC"), ("embb_weight", "eMBB"), ("mmtc_weight", "mMTC")]:
        plt.plot(series(a, "time_s"), series(a, key), label=label)
    plt.xlabel("Simulation time (s)")
    plt.ylabel("Slice priority weight")
    plt.title("CARO dynamic slice weights")
    plt.grid(True)
    plt.legend()
    plt.tight_layout()
    plt.savefig(os.path.join(args.out, "slice_weights.png"), dpi=160)
    plt.close()
    print("Graphs saved to", args.out)


if __name__ == "__main__":
    main()
