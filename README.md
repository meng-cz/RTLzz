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

## Arithmetic decomposition in the C++ API

Set `CompileOptions::decomp = true` with `register_stages > 0` to let the
scheduler split wide products and carry chains. The default is off. Both
emitters consume the same scheduled BEIR. External capture still takes
`register_stages + 1` cycles and `port_stages` remain fixed.

The search considers up to 16 high-cost operations on the live DAG. It
tries rectangular partial products up to 4 by 4, balanced reduction trees,
and up to eight equal or unequal carry segments for addition, subtraction
and one-bit carry-in addition. It evaluates joint plans first, then varies
one operation at a time. The original DAG remains a candidate.

A C++ caller can set coefficients for individual operations, for example

```cpp
auto& mul = options.delay_model[rtlzz::PipelineOperation::Multiply];
mul.minimum = 1;
mul.per_root_product = 0.075;
mul.per_compressor_level = 0.125;
```

A scalar in `operation_delay_weights` takes priority over an entry in
`delay_model`. Each coefficient rule replaces the entire built-in rule.
Both intact and split graphs use the same overrides. The VUL frontend
loads these rules from XML. Standalone rtlzz needs no configuration file.

For operations without overrides, with decomposition enabled, a multiply with effective
input widths A and B costs `max(1, 3 * sqrt(A * B) / 32)`. An addition or
subtraction of result width W costs `max(0.25, W / 64)`. Static extracts,
concatenation and extensions are wiring. Explicit operation weights take
precedence. Compare `PipelineReport::intact_delay` with `final_delay` under
this model. `decompositions` lists selected tiles or segment widths from
low to high. These estimates guide a bounded search. Use synthesis and
static timing analysis to check the target device.

## Test

Run **lite after each development change** and **full before every version
commit**. From the RTLzz directory, use either command below.

```bash
bash regression.sh          # lite (default)
bash regression.sh full
```

Both levels generate native and CIRCT RTL for every complete fixture.
Lite checks port metadata, lints RTL and runs short C++ versus Verilator
comparisons on selected designs. Full simulates every configuration, runs
all stage tests, exhausts small input domains for
[operator and language tests](scripts/README.md#operator-and-language-tests)
and checks long pipeline sequences with reset and valid signals.

Use `--no-circt` for a local native-only check. Run the full suite with both
backends before committing a version. See the [regression guide](scripts/README.md)
for dependencies, coverage, logs and commands to reproduce individual cases.

## Output and optimization

Use `--release` (or `-r`) with RTL output to suppress all debug sidecar files,
including error snapshots. It takes precedence over `--rtl-debug-file`, regardless
of argument order, and requires `--format rtl` (the default). Diagnostics still
appear on stderr. Without this option, debug output behavior is unchanged.

### Signal origins

The RTL debug report includes an `origins` list of original C++ locations for
each mapped signal. Inline frames, folded assignments and merged definitions
survive dead-node compaction. Arithmetic decomposition and pipeline registers
inherit the original computation. The resolver stops at surviving inputs and
includes the original driver of an output binding. The list has no fixed
location count limit. The short `primary` and `related` diagnostic lists keep
their existing bounds.

Library users can select `RtlDebugMode::Structured` or
`RtlDebugMode::TextAndStructured` and inspect `RtlSignalDebugInfo::origin_locs`,
`rtl_port_name` and `rtl_aliases`. The latter records CIRCT names when exported
MLIR locations are available. Mode `None` skips source graph capture.
VUL's `vulrtlgen` combines this information with its generated C++ line maps
to support `vul-signal-tracer`.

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

### Writing BEIR optimization passes

Passes in `src/backend/beopt_*.hpp` receive a `beir::MutableProgram`.
Use `program()` for read-only inspection and keep node IDs across insertions.
The graph owns driver changes, debug metadata, use edges and analysis caches.

- Use `editDriver(id, callback)` for an in-place change without insertion.
  Return true exactly when the operation changed. Use `setAssign` or set
  `op.debug.reason` to describe the rewrite.
- Use `editWithTemps` when the callback needs `appendTemp`. The operation is
  detached during the edit. Insertion may invalidate every borrowed signal or
  driver reference. Copy required operands before insertion and look up other
  nodes again by ID. Finish the edit before requesting a new analysis.
- Use `replaceDriver` for a complete replacement, `mergeDuplicates` for CSE
  and `replaceAliases` for assignment chains. `removeDeadNodes` compacts IDs,
  remaps port and debug references and preserves original source identities.
  Discard all live IDs and snapshots after compaction.
- `topologicalOrder()` returns a cached traversal. Edits leave the current
  traversal intact until another request rebuilds it. Call `ensureValueFacts()`
  before reading fresh facts. `liveNodes()` and `useCounts()` return snapshots.
  Counts include one use per observable signal. `uses(id)` lists actual
  consumer slots, including repeated operands, and is valid until mutation.

The full regression discovers `testv2/beir_dag_test.cpp` automatically.
