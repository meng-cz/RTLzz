# Pipeline regression fixtures

Each `*.logic.cpp` is a complete synthesizable function with top `hls_main` and
explicit global input/output port pragmas. Use filenames that describe the
logic or coverage rather than a generic pipeline name.

`arithmetic_mux_lookup.logic.cpp` retains short paths, signed multiplication,
dynamic lookup, multidimensional array copies and constant outputs, and adds:

- Four serial 32-bit mixing rounds with add/subtract, variable logical shifts,
  multiplication, rotations and data-dependent muxes. Every round consumes the
  preceding result, keeping the optimized graph deep enough for the 1–8 sweep.
- Late merges of that result with fresh inputs, earlier arithmetic/lookup values
  and array reads, plus arithmetic right shift and signed/unsigned comparisons.
- Static slicing, bounded dynamic slice reads/writes, concatenation, repetition,
  logical operators, and power-of-two division/modulo lowering.
- OR/AND reductions over four-bit slices to exercise both outcomes under random
  inputs, and parity over the entire 32-bit result.

With the default cost model, the enriched case's longest-stage estimate is 36
at N=1 and 8 at N=8; all nine computation stages at N=8 carry logic. These are
relative scheduling costs, not physical timing measurements.

`bash regression.sh` checks this fixture at N=2. `bash regression.sh full`
discovers all pipeline fixtures recursively and runs each with both native
and CIRCT emitters at N=0 through N=8. At N=8 it sends 30,000 consecutive
transactions. The Verilator driver launches one input per cycle and compares
each result with C++ at N+1 external cycles. It skips the initial fill and
drains the pipeline to check the last transaction.

From `rtlzz/`, reproduce the longest CIRCT run with

```bash
python3 scripts/differential_rtl.py \
  testv2/fixtures/pipeline_misc/arithmetic_mux_lookup.logic.cpp \
  --top hls_main --cases 30000 --edge-cases --latency 8 --circt
```

The [regression guide](../../../scripts/README.md) also describes the
module-body, reset and valid simulations.
