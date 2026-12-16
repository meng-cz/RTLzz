# RTLzz regression

Run **lite after each development change** and **full before every version
commit**. Run the [script](../regression.sh) from the RTLzz directory.

| Command | Coverage |
| --- | --- |
| `bash regression.sh` | Default lite smoke tests |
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

Lite builds `predicate-expand` and the pipeline valid test. It checks the
following paths with a fixed set of fixtures.

- Compile control flow, aggregate flattening and inlining to BEIR using a
  wildcard top and disabled optimizations. Inspect the unrolled `pick`
  dependency graphs and the folded 128-bit RTL constant.
- Compare the C++ and Verilator results for integer operations, wide values,
  array ports, constrained templates and packed keys. Check the arithmetic,
  mux and lookup pipeline at two internal register boundaries.
- Exercise the pipeline API with and without reset, valid propagation,
  module-body bindings and invalid configurations.

Each differential run uses 32 inputs. Sampled tests in both levels start with six
directed inputs covering extrema, the sign boundary and alternating low/high operands.
The remaining inputs use seed 1. Both emitters receive the same inputs.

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
| `template_paths` | All 2,048 | An 8-bit value, a lane index and an inversion flag. Constrained templates, default arguments, `if constexpr`, generic and nested lambdas, aggregate initialization, array copies, references and dynamic reads |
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

The runner builds in `build/` and uses up to six parallel jobs by default.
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
`testv2/fixtures/`. Full discovers `*.logic.cpp` recursively. Place designs
for the continuous latency sweep under `testv2/fixtures/pipeline_misc/`.
Keep the lite selection in [regression.py](regression.py) small.
