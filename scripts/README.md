# RTLzz regression

Run **lite after each development change** and **full before every version
commit**. Run the [script](../regression.sh) from the RTLzz directory.

| Command | Coverage |
| --- | --- |
| `bash regression.sh` | Default development checks across all designs |
| `bash regression.sh full` | All smoke paths, stage tests and long simulations |
| `bash regression.sh --help` | Options without building |

The script also accepts `lite`, `--lite` and `--full`. You can use
`source regression.sh full` in Bash. The script runs in a subshell.

Use CMake 3.20 or newer, LLVM and Clang 18 development packages, a C++20
compiler, Python 3.10 or newer and Verilator 5 with timing support. Put
`circt-opt` on `PATH` for the CIRCT backend. If it is unavailable locally,
append `--no-circt` to either command. Before a version commit, run
`bash regression.sh full` with both backends.

## Lite

Lite discovers every complete `*.logic.cpp` design in
[`testv2/fixtures/`](../testv2/fixtures/). It builds `predicate-expand`
and the three pipeline API tests. Both RTL backends run the same checks.

| Path | Development checks |
| --- | --- |
| Combinational | Generate RTL with default optimizations and with `--beopt none` for every fixture |
| Pipeline | Generate RTL at depths 0, 2, 3 and 8. Depth 3 uses a custom clock name |
| Port metadata | Compare RTL port counts, bit widths and array dimensions against the metadata. Check pipeline depth, external latency and clock configuration |
| Pipeline API | Check scheduling, alignment, reset values, valid propagation, module-body bindings and invalid configurations. Lint all three generated testbenches with timing enabled |
| Compiler and harness | Check BEIR dependencies, the unrolled `pick` implementation, wildcard tops, language diagnostics and Python unit tests |

Five configurations per backend compare 32 inputs against C++:

- `collection_ports` and `int_misc` with default optimizations
- `coverage/expression_edges` with and without optimizations, including sign preservation when narrowing folded constants
- `pipeline_misc/arithmetic_mux_lookup` with two internal register boundaries

Lite also checks all 256 inputs of `coverage/capture_edges` and
`coverage/indexed_terminators` with default optimizations. In the capture
test at `x = 119`, the captured value `x + 9` reaches 128. Losing the carry
changes `values[7]` from 846 to 718. In the subscript test at `x = 1`,
reusing the first slot in all four iterations changes `fields[0]` from 1 to 15.

The other configurations use `--lint-only` to validate metadata and run
Verilator without compiling a simulator. Their logs start with `lint-`.
Sampled tests in both levels start with six directed inputs covering extrema,
the sign boundary and alternating low/high operands. The remaining inputs
use seed 1. Both emitters receive the same inputs.

## Full

Full builds the standalone test targets and runs the following checks.

| Group | Checks |
| --- | --- |
| Frontend and lowering | Clang 18 parsing, templates, lambdas, initializers, ports, syntax diagnostics, control flow, unrolling, inlining, flattening, SSA and predication |
| Backend | BEIR, Boolean and width optimizations, predicate sinking, structural checks, RTL emission and the Python harness tests |
| Combinational | Every complete fixture with default optimizations and `--beopt none`, 512 sampled inputs or the full input domain per backend and configuration |
| Pipeline | Every pipeline fixture with 0 through 8 internal boundaries, 512 inputs at each depth through 7 and 30,000 at depth 8. Depth 3 also tests a custom clock name |
| API simulations | Verilator runs the module-body, reset and valid testbenches for each backend. The valid test drives two 15,000-cycle sequences at depths 0, 1, 2, 4 and 8, with bubbles, bursts, a reset during traffic and a final drain |

The continuous driver compares input transaction `k` against the captured
output at cycle `k + N + 1` for `N` internal boundaries. It skips the fill
cycles and checks every trailing result. It checks output names, ordering and
transaction counts. Only write data paired with a disabled write enable is
ignored.

### Operator and language tests

The [coverage fixtures](../testv2/fixtures/coverage/) run on both backends,
with and without optimizations. Each entry below gives the input count for
one backend and one optimization setting.

| Fixture | Inputs | What the outputs check |
| --- | --- | --- |
| `int_operators` | All 2,048 | Two 4-bit operands and a 3-bit shift amount. Arithmetic, carry, four signedness combinations for products and ordering, equality, logic, reductions, oversized shifts, casts and overlapping bit updates |
| `control_paths` | All 512 | An 8-bit control word and an enable. Bounded `while`, `do-while` and descending `for` loops, `break`, `continue`, early returns, switch fallthrough, name shadowing and side effects of short-circuit and conditional expressions |
| `template_paths` | All 2,048 | An 8-bit value, a lane index and an inversion flag. Constrained templates, default arguments, `if constexpr`, generic and nested lambdas, aggregate initialization, array copies, overloaded helpers and nested calls with mutable and const references |
| `loop_edges` | All 512 | Signed and reversed bounds, zero and single trips, non-unit steps, narrow counters with integer promotion and wraparound, crossing bit 63, nested exits and a guarded switch |
| `rob_early_exit` | 512 | First matching slot and busy flag for a 16-slot ROB with separate issue, completion and operation fields, a wrapping head and an early exit |
| `expression_edges` | All 256 | Single evaluation of indexed assignments, right-before-left sequencing, reference binding, same-width signed and unsigned overloads, integer promotions, Boolean conversions, unary operators, signed comparisons and arithmetic shifts |
| `capture_edges` | All 256 | Capture time for scalars, structs and arrays, mixed capture modes, shadowing, mutable closure state, nested calls and a fresh capture per iteration |
| `aggregate_edges` | All 256 | Partial array and designated initialization, default members, multidimensional writes, aggregate copies, indexed branch conditions in unrolled loops, temporary reads, signed enums, a switch without a default and a constant lookup table |
| `indexed_terminators` | All 256 | Per-iteration array reads in branches, a descending switch loop and early returns, including multidimensional, indirect and iteration-local runtime indices |
| `builtin_operators` | 512 | Builtin unsigned arithmetic, all ten compound assignments, prefix and postfix updates, narrowing and widening casts, constant division and remainder |
| `word_boundaries` | 512 | 65-bit operands, a 129-bit signed extension, arithmetic and logical shifts, and static and dynamic updates across word boundaries in a 130-bit result |

The C++ and RTL drivers stream the same exhaustive input sequence. The
harness checks the requested count against the product of all input ranges
before enumeration. When adding a small exhaustive fixture, register its
expected count in `EXHAUSTIVE` in [regression.py](regression.py).

[check_language_paths.py](check_language_paths.py) follows dependencies from
named outputs in unoptimized BEIR. For example, the division checks distinguish
a power-of-two slice, a multiply-high quotient and a quotient that needs an
additional correction. The script also checks 13 invalid programs for their
exit status, compiler stage and diagnostic. These include unsupported syntax,
invalid loop bounds, out-of-range indexing, variable or zero divisors,
uninitialized reads and writes to input ports.

To run the structural and diagnostic checks and reproduce one exhaustive run
after building, use

```bash
python3 scripts/check_language_paths.py
python3 scripts/differential_rtl.py testv2/fixtures/coverage/int_operators.logic.cpp --top hls_main --exhaustive --cases 2048
```

## Logs and reproduction

The runner builds in `build/`. By default it uses up to eight parallel jobs
for lite and six for full, limited by the detected CPU count.
Set `RTLZZ_JOBS=2` to reduce parallelism. Each test writes its commands and
output to `build/regression/<level>/<name>.log`. The summary lists failed
logs. A build or test failure returns a nonzero status. Invalid options return 2.

To reproduce a differential failure, copy the command from its log and add
`--keep` to retain the generated files. For example, after building, run

```bash
python3 scripts/differential_rtl.py testv2/fixtures/int_misc.logic.cpp \
  --top hls_main --cases 512 --edge-cases --beopt none --circt --keep
```

To run only a stage test or the structural check, use

```bash
build/testv2/s11beir-test
python3 scripts/check_unrolled_pick.py --structure-only
```

## Adding coverage

Full discovers standalone C++ tests directly in `testv2/` and
`testv2/clang18/`, and Python tests matching `scripts/*_test.py`. Keep
stage-specific inputs and expected errors in `testv2/unit_fixtures/`.

Put complete `hls_main` designs with explicit port pragmas under
`testv2/fixtures/`. Both levels discover `*.logic.cpp` recursively. Place designs
for the continuous latency sweep under `testv2/fixtures/pipeline_misc/`.
Add a design to `SMOKE` in [regression.py](regression.py) only when a
short differential run covers behavior that lint cannot check.
