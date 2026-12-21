#!/usr/bin/env python3
"""Check live lowering paths and the compiler stage responsible for each rejection."""

from pathlib import Path
import subprocess
import tempfile
import unittest

from beir_cones import Cones

ROOT = Path(__file__).resolve().parents[1]
FIXTURES = ROOT / "testv2/fixtures/coverage"


class LanguagePaths(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.work = Path(temp.name)
        self.output = self.work / "program.beir"

    def compile_source(self, path):
        return subprocess.run([
            ROOT / "build/predicate-expand", path, "--top", "hls_main",
            "--vullib", ROOT / "third_party/vulsim/vullib",
            "--format", "beir", "--beopt", "none", "--unroll-limit", "8",
            "-o", self.output,
        ], cwd=self.work, text=True, capture_output=True)

    def cones(self, fixture):
        result = self.compile_source(FIXTURES / (fixture + ".logic.cpp"))
        self.assertEqual(result.returncode, 0, result.stderr)
        return Cones(self.output.read_text())

    def test_integer_paths(self):
        logic = self.cones("int_operators")
        # Check each comparison separately, including both mixed-sign orders.
        for i, op in enumerate(["==", "!="] + ["<", "<=", ">", ">="] * 4):
            ops = logic.operations(f"relations_{i}")
            self.assertIn("binary " + op, ops)
            if i >= 10:
                self.assertIn("sext", ops)
                self.assertIn("zext", ops)
        for prefix, operators in {
            "arithmetic": ["binary +", "binary -", "unary -", "binary *"],
            "bits": ["binary &", "binary |", "binary ^", "unary ~"],
            "flags": ["reduce_and", "reduce_or", "reduce_xor", "unary !", "ite", "ite"],
            "shifted": ["binary <<", "binary >>", "binary >>"],
            "widened": ["zext", "sext"],
            "narrow": ["trunc", "trunc"],
        }.items():
            for i, op in enumerate(operators):
                with self.subTest(output=prefix, index=i):
                    self.assertIn(op, logic.operations(f"{prefix}_{i}"))
        self.assertIn("add_carry", logic.operations("carry_sum"))
        self.assertLessEqual({"concat", "slice", "write_slice", "dynamic_bit_select",
                              "dynamic_slice", "dynamic_write_bit", "dynamic_write_slice"},
                             set(logic.operations("patched", "selected")))

    def test_word_boundaries(self):
        wide = self.cones("word_boundaries")
        self.assertIn("sext", wide.operations("sign_extended"))
        self.assertIn("dynamic_slice", wide.operations("window"))
        self.assertLessEqual({"concat", "dynamic_write_slice", "write_slice", "dynamic_write_bit"},
                             set(wide.operations("patched_word")))
        self.assertLessEqual({"reduce_or", "reduce_and", "reduce_xor"},
                             set(wide.operations("folded_bits")))

    def test_constant_division(self):
        logic = self.cones("builtin_operators")
        for i in range(5):
            quotient = logic.operations(f"quotients_{i}")
            remainder = logic.operations(f"remainders_{i}")
            self.assertFalse({"binary /", "binary %"} & set(quotient + remainder))
            if i < 2:
                self.assertNotIn("binary *", quotient + remainder)
            else:
                self.assertIn("binary *", quotient)
                self.assertIn("binary -", remainder)
        self.assertIn("slice", logic.operations("quotients_1"))
        self.assertNotIn("binary -", logic.operations("quotients_2"))
        self.assertIn("binary -", logic.operations("quotients_3"))

    def test_branch_and_aggregate_lowering(self):
        flow = self.cones("control_paths")
        self.assertLessEqual({"binary &&", "binary ||", "ite"}, set(flow.operations("decision", "effects_0")))
        table = self.cones("template_paths")
        self.assertLessEqual({"array_access", "aggregate", "repeat", "concat", "ite"},
                             set(table.operations("folded", "observed_2")))

    def test_invalid_programs(self):
        # Require an ordinary diagnostic from the intended stage. A crash or an
        # unrelated parse error must fail the test.
        cases = [
            ("unsigned *p = &x; out = *p;", "s0clang18", "Pointer types"),
            ("goto done; done: out = x;", "s0clang18", "GotoStmt"),
            ("static unsigned n = 1; out = n++;", "s2validate", "Static local declaration"),
            ("out = x; for (unsigned i=0; i<y; ++i) out += i;", "s5unroll", "Cannot statically analyze loop"),
            ("out = x; for (unsigned i=0; i<4;) out += y;", "s5unroll", "not updated on backedge"),
            ("out = x; for (unsigned i=0; i<9; ++i) out += y;", "s5unroll", "max_iterations_per_loop"),
            ("unsigned a[2] = {x,y}; out = a[2];", "s7flatten", "idx_2"),
            ("out = x / y;", "s8opnorm", "second operand is a constant"),
            ("out = x % y;", "s8opnorm", "second operand is a constant"),
            ("out = x / 0u;", "s8opnorm", "Division by zero"),
            ("out = x % 0u;", "s8opnorm", "Modulo by zero"),
            ("unsigned z; if (x) z = 9u; out = z;", "s9ssa", "Read before definition"),
            ("x = y; out = x;", "s9ssa", "Cannot assign to input-only port"),
        ]
        source = self.work / "invalid.logic.cpp"
        for stmt, stage, message in cases:
            with self.subTest(statement=stmt):
                source.write_text(f"""#pragma input_port x
unsigned x;
#pragma input_port y
unsigned y;
#pragma output_port out
unsigned out;
void hls_main() {{ {stmt} }}
""")
                result = self.compile_source(source)
                self.assertEqual(result.returncode, 1, result.stderr)
                self.assertIn(f"Error: {stage}:", result.stderr)
                self.assertIn(message, result.stderr)


if __name__ == "__main__":
    unittest.main(verbosity=2)
