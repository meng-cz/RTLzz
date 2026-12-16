# RTLzz

Restricted VUL-style C++ to synthesizable SystemVerilog through the V2 pipeline.

## Directories

- `src/`: V2 compiler stages, shared debug support, and BEIR/SystemVerilog backend.
- `main/`: `predicate-expand` command line entry point.
- `testv2/`: stage unit/integration tests.
- `testv2/unit_fixtures/`: stage-specific positive/negative fixtures, excluded from RTL differential regression.
- `testv2/fixtures/`: combinational regression sources; `pipeline_misc/` holds named pipeline coverage cases.
- `scripts/`: V2 differential RTL test harness.
- `third_party/vulsim/vullib/`: bundled VUL headers used by parsing and tests.

## Build

```bash
cmake -S . -B build
cmake --build build --target predicate-expand -j2
```

`CMakeLists.txt` also discovers direct `testv2/*.cpp` and
`testv2/clang18/*.cpp` files and builds each one as an executable under `build/testv2/`.

## Run

```bash
build/predicate-expand testv2/fixtures/int_misc.logic.cpp \
  --top hls_main \
  --vullib third_party/vulsim/vullib \
  --clang-arg -std=c++20 \
  --format rtl \
  -o /tmp/int_misc.sv
```

Supported output formats are:

- `rtl`: SystemVerilog emitted from V2 BEIR.
- `beir`: textual backend IR after V2 lowering and BEIR optimization.
- `portmeta`: JSON port metadata used by RTL differential testing.

## Test

Run **lite after each development change** and **full before every version
commit**. From the RTLzz directory, use either command below.

```bash
bash regression.sh          # lite (default)
bash regression.sh full
```

Both levels build the required tools and check native and CIRCT output against
C++ with Verilator. Lite exercises representative combinational and pipelined
designs. Full adds all stage tests, optimized and unoptimized combinational
RTL, and long pipeline simulations with reset and valid signals. It also
exhausts small input domains for [operator and language tests](scripts/README.md#operator-and-language-tests)
and checks which compiler stage rejects each invalid program.

Use `--no-circt` for a local native-only check. Run the full suite with both
backends before committing a version. See the [regression guide](scripts/README.md)
for dependencies, coverage, logs and commands to reproduce individual cases.

## Output and optimization

Use `--release` (or `-r`) with RTL output to suppress all debug sidecar files,
including error snapshots. It takes precedence over `--rtl-debug-file`, regardless
of argument order, and requires `--format rtl` (the default). Diagnostics still
appear on stderr. Without this option, debug output behavior is unchanged.

Backend structural optimization is enabled by default. `--beopt no-mux` disables
proven-exclusive mux parallelization; `--beopt no-balance` disables associative
tree balancing; `--beopt no-bit-updates` disables static bit-range update
coalescing; `--beopt no-boolean` disables Boolean control normalization.
`--beopt none` disables them along with the existing passes.
Mux rewriting retains the default branch and requires pairwise proven exclusive
conditions (at most 8 branches). It emits one ordered BEIR `Case` node whose
operands alternate condition and value, followed by the default value; RTL uses
an `always_comb case (1'b1)` block. Tree balancing only expands single-user,
equal-width unsigned AND/OR/XOR or modular-add nodes, and only rewrites when the
estimated arrival depth improves. Predicate sinking and scalar cleanup iterate
up to 4 rounds by default; the C++ `beir::opt::Options` exposes these bounds.
Static `WriteSlice` chains are combined into one flat composition when their
intermediate values have a single live user. Overlapping writes preserve
last-write-wins behavior, uncovered ranges come from the original value, and
the pass is bounded to 32 updates and 64 composed pieces by default.
Boolean control normalization lowers single-bit Boolean logic, including
one-bit muxes with Boolean inputs, to AND gates and inversions. The optimizer
preserves the mux truth table and treats wide data operations as separate
inputs to the Boolean network.
