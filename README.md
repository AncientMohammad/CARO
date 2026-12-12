# CARO-inspired OMNeT++ project (three slices + MEC + SDN-style routing)

## What this project is

This is a self-contained OMNeT++ discrete-event implementation of the **orchestration layer** of CARO. It includes C++ implementations corresponding to the paper's Algorithms 1, 2 and 3, three slices (URLLC/eMBB/mMTC), four MEC hosts, dynamic resource accounting, slice-aware route selection, a static baseline, CSV output and plotting scripts.

**Important scope boundary:** this project is runnable with OMNeT++ alone. It is not yet a full Simu5G NR PHY/MAC integration and does not claim packet-level 5G radio fidelity. It models service requests, MEC resources and abstract candidate transport paths at the CARO control/orchestration layer. A true Simu5G integration requires binding these controller decisions to Simu5G UE/gNB/UPF modules and their traffic applications, and depends on the exact Simu5G/OMNeT++/INET versions installed.

## Paper-derived behavior

- Algorithm 1: the three-stage sequence (slice assignment, MEC selection, path selection), with resource-profile filtering and notifications to MEC/SDN logic.
- Algorithm 2: condition-based priority scaling, lower-bounded weights and proportional allocation: `R_s = w_s / sum(w) * R_total`.
- Algorithm 3: MEC feasibility filtering; cost based on normalized latency, residual bandwidth, residual compute/memory, reliability and an overload penalty; minimum-cost host selected; failed requests counted; resources released after task completion.
- Routing objectives: URLLC minimizes path latency; eMBB maximizes path bottleneck bandwidth; mMTC maximizes path reliability/PDR.

## Assumptions added for an executable prototype

The paper gives the topology counts and radio/MEC headline settings, but not every workload and per-link value required to instantiate a complete project. Therefore this prototype declares these assumptions explicitly:

1. Four MECs are represented with CPU/memory/bandwidth capacities in abstract units; four RAN nodes and six UEs are represented at the workload/topology scale rather than as full Simu5G protocol-stack modules.
2. Three candidate transport paths per MEC use deterministic latency, bandwidth and PDR values so that the three slice routing objectives can be tested reproducibly.
3. Service requests arrive in a randomized 1–3 request burst each control interval; service durations are 2–8 s.
4. Slice profiles (latency/bandwidth/reliability and resource demands) are illustrative SLA parameters. The paper's Table 7 simulation settings should be used when constructing a later calibrated Simu5G radio scenario.
5. The reported `energy_proxy` is a normalized active-MEC utilization indicator, **not Joules or measured power**. Do not describe it as physical energy consumption.
6. The code uses a simplified orchestration-level model. The paper's OMNeT++ packet-level PHY/MAC queueing, fading and interference model is not recreated here.

## Requirements

- OMNeT++ 6.x (or a compatible OMNeT++ installation with C++17 support)
- Python 3.9+
- `matplotlib` for plots (`python -m pip install matplotlib`)

## Build and run

From this directory, in an OMNeT++ shell:

```bash
opp_makemake -f --deep -O out -o caro_sim
make
mkdir -p results
./caro_sim -u Cmdenv -c CARO omnetpp.ini
./caro_sim -u Cmdenv -c Static omnetpp.ini
```

Then create graphs:

```bash
python scripts/plot_results.py
```

CSV files are written to `results/caro_metrics.csv` and `results/static_metrics.csv`. Graphs are written to `results/graphs/`.

If your OMNeT++ version uses a different compiler standard, add the appropriate `-std=c++17` flag to the generated makefile or project build settings.

## Main source

- `src/CARO.ned`: OMNeT++ network and module parameters.
- `src/CAROSim.cc`: event-driven model, Algorithms 1–3, MEC resource management and SDN-inspired route selection.
- `omnetpp.ini`: CARO and static-baseline configurations.
- `scripts/plot_results.py`: comparison plots.

## Next step for a real Simu5G integration

To turn this into a packet-level Simu5G experiment, connect the controller's decisions to the installed Simu5G version's actual UE, gNB, UPF and MEC/host modules. The required NED paths and parameters vary by release. Before generating that adapter, record the exact versions of OMNeT++, INET and Simu5G and the Simu5G example scenario you want to extend.
