# FaTA-G — Milestone 1: ISCAS `.bench` Parser & Circuit Graph

Standalone combinational netlist parser, `E01`–`E10` diagnostics, circuit graph builder, fanout/line counter, levelizer (Kahn's algorithm), and iterative cycle detector (`E07`).

## Build & Test

```bash
make          # build ./fata-g
make test     # run all 35 parser tests
make test-asan # run tests with ASan + UBSan (requires sanitizer runtimes)
./fata-g benchmarks/iscas85/c17.bench
```
