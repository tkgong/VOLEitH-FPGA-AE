# VOLE-ocity

Artifact of the ASPLOS '27 paper *VOLE-ocity: Speeding Up VOLE-in-the-Head Zero-Knowledge Proofs through HW-SW
Co-design*: an FPGA prover and verifier for VOLE-in-the-Head proofs on an AMD Alveo U280, with the CPU baseline, the
circuits and one script per experiment.

## Requirements

- AMD Alveo U280 with XRT 2.16 (2023.2), Ubuntu 20.04
- Rust (rustup), g++, Python 3
- password-less `sudo` (cpufreq governor, RAPL energy counters)
- Vitis 2023.2, only to rebuild the bitstream or to rerun the RTL co-simulation

## Run

```
./kick_the_tires.sh
./run_all.sh
```

`kick_the_tires.sh` takes 5 to 10 minutes, `run_all.sh` 45 minutes. Each script prints the measured values next to
the reference values and writes to `results/`. `reference_results/` holds the output of our own run.

| Result | Script | Time |
|---|---|---|
| Figure 7, runtime | `experiments/E1_runtime/run.sh` | 6 min |
| Table 5, energy | `experiments/E2_energy/run.sh` | 35 min |
| Figure 8, live-wire sweep | `experiments/E3_livewire/run.sh all` | 3 min |
| Section 6.7, cross-proof isolation | `experiments/E4_isolation/run.sh` | 1 min |
| Figure 9, runtime breakdown | `experiments/E5_breakdown/run.sh` | 1 min |
| Table 4, utilization | `python3 fpga/reports/table4.py` | |
| Bitstream rebuild (optional, no board) | `fpga/build/build_bitstream.sh` | 5 h |
| Without a board: estimated time per proof and per verification | `python3 experiments/noboard/estimate.py` | seconds |
| Without a board: RTL co-simulation of one kernel on one circuit | `experiments/noboard/cosim.sh <prover\|verifier> <commit\|ge> <circuit>` | 7 to 64 min |

## Layout

| Folder | Content |
|---|---|
| `fpga/` | bitstream, kernel sources (HLS C++), hosts, circuit compiler, build flow, reports |
| `baseline/` | CPU baseline (swanky, schmivitz) |
| `circuits/` | circuits, test vectors, generators |
| `experiments/` | one folder per experiment |
| `reference_results/` | output of our own run |

## License

MIT (`LICENSE`). Third-party parts are listed in `THIRD_PARTY_NOTICES.md`.
