"""Unit tests for the RTL differential harness."""
import copy
import unittest
import tempfile
from pathlib import Path

from differential_rtl import (
    check_pipeline_metadata, cpp_value_expr, edge_inputs, exhaustive_inputs, generate_verilator_harness,
    parse_stream_results, rtl_port_names, write_data_guards,
)


def port(name, width, dims=(), symbols=None, direction='Output'):
    return {'name': name, 'direction': direction,
            'type': {'width': width, 'array_dims': list(dims)},
            'element_symbols': symbols or [name]}


class WriteDataGuardsTest(unittest.TestCase):
    def test_normalized_integer_output_uses_original_cpp_type(self):
        normalized = {'name': 'Int<32>', 'width': 32, 'hw_kind': 'Int'}
        self.assertNotIn('.template to', cpp_value_expr('result', normalized, 'uint32_t'))
        self.assertIn('.template to', cpp_value_expr('result', normalized, 'Int<32>'))

    def test_builtin_array_retains_element_type(self):
        normalized = {"name": "Int<32>", "width": 32}
        source_type = "std::array<std::array<uint32_t, 3>, 2>"
        self.assertNotIn(".template to", cpp_value_expr("a[0][1]", normalized, source_type))
        self.assertIn(".template to", cpp_value_expr("a[0]", normalized, "std::array<Int<32>, 2>"))

    def test_scalar_and_array_pairs(self):
        program = {'ports': [port('wdata_r', 32), port('wen_r', 1),
                             port('wdata_a', 8, (2, 2), ['d0', 'd1', 'd2', 'd3']),
                             port('wen_a', 1, (2, 2), ['e0', 'e1', 'e2', 'e3']),
                             port('resetvalue_r', 32)]}
        self.assertEqual(write_data_guards(program),
                         {'wdata_r': 'wen_r', **{f'd{i}': f'e{i}' for i in range(4)}})

    def test_only_exact_output_pairs(self):
        base = {'ports': [port('wdata_r', 32, (2,), ['d0', 'd1']),
                          port('wen_r', 1, (2,), ['e0', 'e1'])]}
        for field, value in [('direction', 'Input'), ('width', 2),
                             ('array_dims', [1, 2]), ('element_symbols', ['e0'])]:
            program = copy.deepcopy(base)
            target = program['ports'][1]
            (target['type'] if field in ('width', 'array_dims') else target)[field] = value
            with self.subTest(field=field):
                self.assertEqual(write_data_guards(program), {})

    def test_other_observers_remain_unconditional(self):
        program = {'ports': [port('wdata_r', 32), port('wen_r', 1),
                             port('query', 32, symbols=['wdata_r'])]}
        self.assertEqual(write_data_guards(program), {})


class PipelineHarnessTest(unittest.TestCase):
    def test_boundaries_respect_widths_and_input_ranges(self):
        program = {"ports": [port("a", 96, direction="Input"),
                             port("b", 8, direction="Input"), port("result", 1)]}
        rows = edge_inputs(program, {"b": (3, 140)})
        high = (1 << 96) - 1
        self.assertEqual([row["a"] for row in rows], [0, high, high >> 1, 1 << 95, 0, high])
        self.assertEqual([row["b"] for row in rows], [3, 140, 127, 128, 140, 3])
        self.assertTrue(all("result" not in row for row in rows))

    def test_exhaustive_cartesian_product(self):
        program = {"ports": [port("data", 2, (2,), ["x", "y"], direction="Input"),
                             port("enable", 1, direction="Input"), port("result", 8)]}
        rows = exhaustive_inputs(program, {"x": (1, 2)}, 16)
        self.assertEqual(len(rows), 16)
        self.assertEqual({(row["x"], row["y"], row["enable"]) for row in rows},
                         {(x, y, en) for x in (1, 2) for y in range(4) for en in (0, 1)})
        with self.assertRaisesRegex(ValueError, "--cases 32"):
            exhaustive_inputs(program, {}, 16)
        with self.assertRaises(ValueError):
            exhaustive_inputs({"ports": [port("wide", 129, direction="Input")]}, {}, 512)

    def test_timing_checked_against_request(self):
        check_pipeline_metadata({}, 0, "clk")
        with self.assertRaises(RuntimeError):
            check_pipeline_metadata({}, 2, "clk")
        meta = {"register_stages": 2, "external_capture_cycles": 3, "clock_name": "clk"}
        check_pipeline_metadata({"pipeline": meta}, 2, "clk")
        for key, wrong in (("register_stages", 1), ("external_capture_cycles", 2),
                           ("clock_name", "other")):
            with self.subTest(key=key), self.assertRaises(RuntimeError):
                check_pipeline_metadata({"pipeline": {**meta, key: wrong}}, 2, "clk")

    def test_backend_port_renaming_keeps_oracle_labels(self):
        program = {"ports": [port("input", 32, direction="Input"),
                             port("bias", 32, direction="Input"), port("result", 32)]}
        rtl = "module top(input [31:0] input_0, bias, output [31:0] result); endmodule"
        names = rtl_port_names("top", program, rtl)
        self.assertEqual(names, {"input": "input_0", "bias": "bias", "result": "result"})
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "harness.cpp"
            order = generate_verilator_harness("top", program, path, port_names=names)
            generated = path.read_text()
        self.assertEqual(order, ["input", "bias"])
        self.assertIn("top->input_0 =", generated)
        self.assertNotIn("top->input_ =", generated)

    def test_array_and_pipeline_clock_port_names(self):
        program = {"ports": [port("result", 8),
                             port("values", 8, (2, 2), ["v0", "v1", "v2", "v3"], direction="Input")],
                   "pipeline": {"register_stages": 2, "clock_name": "clk"}}
        rtl = "module top(output logic [7:0] result, input logic [7:0] values [0:1][0:1], input logic clk); endmodule"
        self.assertEqual(rtl_port_names("top", program, rtl),
                         {"values": "values", "result": "result", "clk": "clk"})
        with self.assertRaises(RuntimeError):
            rtl_port_names("top", program, "module top(input only_one); endmodule")

    def test_port_shape_drift_is_rejected_before_simulation(self):
        program = {"ports": [port("a", 8, direction="Input"),
                             port("b", 8, direction="Input"), port("out", 8, (2, 3))]}
        rtl = "module top(input [7:0] a, b, output logic [7:0] out [0:1][0:2]); endmodule"
        rtl_port_names("top", program, rtl)
        for broken in (rtl.replace("[7:0]", "[6:0]", 1),
                       rtl.replace("[0:1][0:2]", "[0:2][0:1]"),
                       rtl.replace("[0:1][0:2]", "[0:5]")):
            with self.subTest(rtl=broken), self.assertRaisesRegex(RuntimeError, "shape mismatch"):
                rtl_port_names("top", program, broken)

    def test_stream_markers_do_not_split_output_names(self):
        self.assertEqual(parse_stream_results("case=0\nshowcase=7\ncase=1\nshowcase=11\n", 2),
                         [{"showcase": 7}, {"showcase": 11}])
        with self.assertRaises(RuntimeError):
            parse_stream_results("case=1\nshowcase=7\n", 1)
        with self.assertRaises(RuntimeError):
            parse_stream_results("case=0\nshowcase=7\n", 2)

    def test_streaming_preserves_array_port_named_argv(self):
        inputs = port("argv", 8, (2,), ["a0", "a1"], direction="Input")
        inputs["type"]["is_array"] = True
        program = {"ports": [inputs, port("result", 8)],
                   "pipeline": {"register_stages": 2, "clock_name": "clk"}}
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "harness.cpp"
            order = generate_verilator_harness("top", program, path)
            generated = path.read_text()
        self.assertEqual(order, ["a0", "a1"])
        self.assertIn("top->argv[0] = std::strtoull(row_args.data()[1]", generated)
        self.assertIn("top->argv[1] = std::strtoull(row_args.data()[2]", generated)
        self.assertIn("cycle >= 3", generated)
        self.assertLess(generated.index('std::cout << "result="'),
                        generated.index("top->clk = 1; top->eval();"))


if __name__ == '__main__':
    unittest.main()
