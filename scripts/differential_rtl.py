#!/usr/bin/env python3
"""Differentially test generated SystemVerilog RTL against the original C++.

The script:
  1. runs predicate-expand to produce pipelinev2 port metadata and RTL
     (from the native emitter or the optional CIRCT backend),
  2. builds a tiny C++ oracle harness that includes and calls the source top,
  3. builds a Verilator C++ testbench around the generated RTL,
  4. compares RTL outputs against the C++ oracle for random inputs.

With --lint-only, check port metadata and lint the RTL without building simulators.
With --latency N, insert N internal register boundaries and send all cases in a
single continuous simulation. Model external input-register Q updates after
edges and output-register D captures before edges; compare transaction k at
external cycle k+N+1, skip initial filling, and drain the final N+1 cycles.
With --exhaustive, stream the Cartesian product of the input ranges. The
specified case count must match the complete domain. Otherwise combinational
tests run one independent process per case.
"""

from __future__ import annotations

import argparse
from collections import Counter
import itertools
import json
import math
import re
import random
import signal
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Any


ROOT = Path(__file__).resolve().parents[1]


def run(cmd: list[str], cwd: Path | None = None) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        cmd,
        cwd=cwd,
        check=True,
        text=True,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )


def default_cxx() -> str:
    return shutil.which("clang++") or shutil.which("g++") or "c++"


def find_exe(build_dir: Path) -> Path:
    candidates = [
        build_dir / "predicate-expand",
        build_dir / "Debug" / "predicate-expand",
        build_dir / "Release" / "predicate-expand",
        build_dir / "RelWithDebInfo" / "predicate-expand",
        build_dir / "MinSizeRel" / "predicate-expand",
    ]
    for candidate in candidates:
        if candidate.exists():
            return candidate
    raise FileNotFoundError(f"predicate-expand executable not found under {build_dir}")


def type_width(t: dict[str, Any]) -> int:
    width = int(t.get("width", 0))
    if width <= 0:
        raise ValueError(f"port type has no positive width: {t}")
    return width


def mask(width: int) -> int:
    return (1 << width) - 1 if width > 0 else 0


def write_data_guards(program: dict[str, Any]) -> dict[str, str]:
    """Match the backend's exact wen/wdata output contract, element by element."""
    ports = program["ports"]
    uses = Counter(symbol for port in ports for symbol in port["element_symbols"])
    outputs = {port["name"]: port for port in ports if port["direction"] == "Output"}
    guards = {}
    for name, data in outputs.items():
        if not name.startswith("wdata_"):
            continue
        enable = outputs.get("wen_" + name[len("wdata_"):])
        if (enable is None or type_width(enable["type"]) != 1 or
                enable["type"].get("array_dims", []) != data["type"].get("array_dims", []) or
                len(enable["element_symbols"]) != len(data["element_symbols"])):
            continue
        for value, valid in zip(data["element_symbols"], enable["element_symbols"]):
            if value != valid and uses[value] == 1:
                guards[value] = valid
    return guards


def split_top_level_commas(text: str) -> list[str]:
    parts: list[str] = []
    start = 0
    angle = paren = bracket = brace = 0
    for i, ch in enumerate(text):
        if ch == "<":
            angle += 1
        elif ch == ">" and angle:
            angle -= 1
        elif ch == "(":
            paren += 1
        elif ch == ")" and paren:
            paren -= 1
        elif ch == "[":
            bracket += 1
        elif ch == "]" and bracket:
            bracket -= 1
        elif ch == "{":
            brace += 1
        elif ch == "}" and brace:
            brace -= 1
        elif ch == "," and not (angle or paren or bracket or brace):
            parts.append(text[start:i].strip())
            start = i + 1
    tail = text[start:].strip()
    if tail:
        parts.append(tail)
    return parts


def strip_cxx_comments(text: str) -> str:
    text = re.sub(r"//.*", "", text)
    return re.sub(r"/\*.*?\*/", "", text, flags=re.S)


def sanitize_cxx_value_type(text: str) -> str:
    text = text.strip()
    text = re.sub(r"\bconst\b", "", text)
    text = text.replace("&&", " ").replace("&", " ").replace("*", " ")
    text = re.sub(r"\s+", " ", text).strip()
    return text


def source_param_types(source: Path, top: str) -> dict[str, str]:
    text = strip_cxx_comments(source.read_text())
    match = re.search(r"\b" + re.escape(top) + r"\s*\(", text)
    if not match:
        return {}
    open_paren = text.find("(", match.start())
    depth = 0
    close_paren = -1
    for i in range(open_paren, len(text)):
        if text[i] == "(":
            depth += 1
        elif text[i] == ")":
            depth -= 1
            if depth == 0:
                close_paren = i
                break
    if close_paren < 0:
        return {}
    params = text[open_paren + 1:close_paren]
    out: dict[str, str] = {}
    for param in split_top_level_commas(params):
        param = param.split("=", 1)[0].strip()
        m = re.search(r"([A-Za-z_][A-Za-z_0-9]*)\s*(?:\[[^\]]*\]\s*)*$", param)
        if not m:
            continue
        name = m.group(1)
        type_part = param[:m.start(1)].strip()
        value_type = sanitize_cxx_value_type(type_part)
        if value_type:
            out[name] = value_type
    return out


def source_global_port_types(source: Path) -> dict[str, str]:
    text = strip_cxx_comments(source.read_text())
    out: dict[str, str] = {}
    pattern = re.compile(
        r"^\s*#\s*pragma\s+(?:input_port|output_port)\s+"
        r"([A-Za-z_][A-Za-z0-9_]*)\s*$\s*"
        r"^([^;\n]+?)\s+\1\s*;\s*$",
        flags=re.M,
    )
    for match in pattern.finditer(text):
        out[match.group(1)] = sanitize_cxx_value_type(match.group(2))
    return out


def cxx_scalar_type(t: dict[str, Any], source_type: str | None = None) -> str:
    if source_type:
        # Port metadata normalizes builtin integers to Int<N>. Preserve the
        # actual C++ element type through every std::array dimension.
        while source_type.startswith(("std::array<", "array<")):
            source_type = split_top_level_commas(source_type.split("<", 1)[1][:-1])[0]
        return source_type
    name = str(t.get("name", ""))
    if name == "bool":
        return "bool"
    if name.startswith("Int<"):
        return name
    builtin = {
        "uint8_t", "uint16_t", "uint32_t", "uint64_t",
        "int8_t", "int16_t", "int32_t", "int64_t",
        "unsigned char", "unsigned short", "unsigned int", "unsigned long",
        "unsigned long long", "char", "short", "int", "long", "long long",
    }
    if name in builtin:
        return name
    hw_kind = str(t.get("hw_kind", ""))
    if hw_kind == "bool":
        return "bool"
    if hw_kind == "Int":
        return f"Int<{type_width(t)}>"
    raise ValueError(f"unsupported port scalar type for C++ harness: {t}")


def int_width_from_scalar(scalar: str) -> int | None:
    match = re.fullmatch(r"Int\s*<\s*(\d+)\s*>", scalar)
    if not match:
        return None
    return int(match.group(1))


def cxx_port_type(t: dict[str, Any], source_type: str | None = None) -> str:
    if source_type and ("std::array<" in source_type or "array<" in source_type):
        return source_type
    result = cxx_scalar_type(t, source_type)
    for dim in reversed(t.get("array_dims", [])):
        result = f"std::array<{result}, {int(dim)}>"
    return result


def access_indices(base: str, indices: list[int]) -> str:
    out = base
    for idx in indices:
        out += f"[{idx}]"
    return out


def element_indices(port: dict[str, Any], flat: int) -> list[int]:
    elements = port.get("elements", [])
    if flat < len(elements):
        return [int(v) for v in elements[flat].get("indices", [])]
    if port["type"].get("is_array"):
        return [flat]
    return []


def assign_from_argv(expr: str, t: dict[str, Any], argv_index: int,
                     source_type: str | None = None) -> str:
    scalar = cxx_scalar_type(t, source_type)
    if scalar == "bool":
        return f"{expr} = std::strtoull(argv[{argv_index}], nullptr, 0) != 0;"
    int_width = int_width_from_scalar(scalar)
    if int_width is not None and int_width > 64:
        return f"{expr} = int_from_decimal<{int_width}>(argv[{argv_index}]);"
    if int_width is not None:
        return f"{expr} = {scalar}(std::strtoull(argv[{argv_index}], nullptr, 0));"
    if scalar.startswith("int") or scalar in {"char", "short", "int", "long", "long long"}:
        return f"{expr} = static_cast<{scalar}>(std::strtoll(argv[{argv_index}], nullptr, 0));"
    return f"{expr} = static_cast<{scalar}>(std::strtoull(argv[{argv_index}], nullptr, 0));"


def cpp_value_expr(expr: str, t: dict[str, Any], source_type: str | None = None) -> str:
    scalar = cxx_scalar_type(t, source_type)
    if scalar == "bool":
        return f"({expr} ? 1ULL : 0ULL)"
    int_width = int_width_from_scalar(scalar)
    if int_width is not None and int_width > 64:
        return f"hex_from_int<{int_width}>({expr})"
    if int_width is not None:
        return f"static_cast<unsigned long long>({expr}.template to<unsigned long long>())"
    return f"static_cast<unsigned long long>({expr})"


def parse_input_range(text: str) -> tuple[str, tuple[int, int]]:
    match = re.fullmatch(r"([^=:\s]+)=([0-9]+):([0-9]+)", text)
    if not match:
        raise argparse.ArgumentTypeError(
            f"invalid input range {text!r}; expected NAME=MIN:MAX with non-negative integers"
        )
    name = match.group(1)
    minimum = int(match.group(2))
    maximum = int(match.group(3))
    if minimum > maximum:
        raise argparse.ArgumentTypeError(
            f"invalid input range {text!r}; MIN must not exceed MAX"
        )
    return name, (minimum, maximum)


def manifest_input_ranges(config: Path | None, source: Path) -> dict[str, tuple[int, int]]:
    if config is None:
        return {}
    data = json.loads(config.read_text())
    fixtures = data.get("fixtures", {})
    if not isinstance(fixtures, dict):
        raise ValueError(f"'fixtures' must be an object in {config}")
    fixture_root = (config.parent / "fixtures").resolve()
    try:
        relative = source.resolve().relative_to(fixture_root).as_posix()
    except ValueError as exc:
        raise ValueError(
            f"source {source} is not below manifest fixture root {fixture_root}"
        ) from exc
    entry = fixtures.get(relative, {})
    if not isinstance(entry, dict):
        raise ValueError(f"fixture entry {relative!r} must be an object in {config}")
    encoded = entry.get("input_ranges", {})
    if not isinstance(encoded, dict):
        raise ValueError(f"input_ranges for {relative!r} must be an object in {config}")
    ranges: dict[str, tuple[int, int]] = {}
    for name, limits in encoded.items():
        if (not isinstance(name, str) or not isinstance(limits, list) or
                len(limits) != 2 or
                not all(isinstance(value, int) and not isinstance(value, bool)
                        for value in limits)):
            raise ValueError(
                f"input range for {relative}:{name} must be [MIN, MAX] integers"
            )
        minimum, maximum = limits
        if minimum < 0 or minimum > maximum:
            raise ValueError(
                f"input range for {relative}:{name} must satisfy 0 <= MIN <= MAX"
            )
        ranges[name] = (minimum, maximum)
    return ranges


def validate_input_ranges(program: dict[str, Any],
                          ranges: dict[str, tuple[int, int]]) -> None:
    input_widths: dict[str, int] = {}
    for port in program["ports"]:
        if port["direction"] != "Input":
            continue
        width = type_width(port["type"])
        for element in port["element_symbols"]:
            input_widths[element] = width
    for name, (minimum, maximum) in ranges.items():
        if name not in input_widths:
            raise ValueError(f"input range names no input element: {name!r}")
        representable_max = mask(input_widths[name])
        if minimum < 0 or maximum > representable_max:
            raise ValueError(
                f"input range for {name!r} [{minimum}, {maximum}] exceeds its "
                f"{input_widths[name]}-bit raw input domain [0, {representable_max}]"
            )


def random_inputs(program: dict[str, Any], rng: random.Random,
                  ranges: dict[str, tuple[int, int]] | None = None) -> dict[str, int]:
    ranges = ranges or {}
    values: dict[str, int] = {}
    for port in program["ports"]:
        if port["direction"] != "Input":
            continue
        width = type_width(port["type"])
        max_value = mask(width)
        for element in port["element_symbols"]:
            minimum, maximum = ranges.get(element, (0, max_value))
            values[element] = rng.randrange(minimum, maximum + 1)
    return values


def exhaustive_inputs(program: dict[str, Any], ranges: dict[str, tuple[int, int]],
                      cases: int) -> list[dict[str, int]]:
    """Check cardinality before materializing any potentially wide input domain."""
    domains = {}
    count = 1
    for port in program["ports"]:
        if port["direction"] != "Input":
            continue
        for name in port["element_symbols"]:
            lo, hi = ranges.get(name, (0, mask(type_width(port["type"]))))
            count *= hi - lo + 1
            domains[name] = range(lo, hi + 1)
    if count != cases:
        raise ValueError(f"--exhaustive requires --cases {count} for these input ranges")
    return [dict(zip(domains, values)) for values in itertools.product(*domains.values())]


def edge_inputs(program: dict[str, Any],
                ranges: dict[str, tuple[int, int]]) -> list[dict[str, int]]:
    """Exercise extrema, the sign boundary and asymmetric operands."""
    rows = [{} for _ in range(6)]
    index = 0
    for port in program["ports"]:
        if port["direction"] != "Input":
            continue
        width = type_width(port["type"])
        sign = 1 << (width - 1)
        for name in port["element_symbols"]:
            lo, hi = ranges.get(name, (0, mask(width)))
            pair = (hi, lo) if index % 2 else (lo, hi)
            for row, value in zip(rows, (lo, hi, sign - 1, sign, *pair)):
                row[name] = min(hi, max(lo, value))
            index += 1
    return rows


def generate_harness(source: Path, top: str, program: dict[str, Any], path: Path,
                     stream: bool = False) -> list[str]:
    input_order: list[str] = []
    source_types = source_global_port_types(source)
    lines = [
        "#include <array>",
        "#include <cstdint>",
        "#include <cstdlib>",
        "#include <iomanip>",
        "#include <iostream>",
        "#include <sstream>",
        "#include <vector>",
        f'#include "{source}"',
        "#include <fixint.hpp>",
        "",
        "static std::vector<uint64_t> parse_words64(const char* text, int width) {",
        "  int nwords = (width + 63) / 64;",
        "  std::vector<uint64_t> words(nwords, 0);",
        "  for (const char* p = text; *p; ++p) {",
        "    if (*p < '0' || *p > '9') continue;",
        "    unsigned __int128 carry = static_cast<unsigned __int128>(*p - '0');",
        "    for (int i = 0; i < nwords; ++i) {",
        "      unsigned __int128 next = static_cast<unsigned __int128>(words[i]) * 10 + carry;",
        "      words[i] = static_cast<uint64_t>(next);",
        "      carry = next >> 64;",
        "    }",
        "  }",
        "  int top_bits = width % 64;",
        "  if (top_bits != 0 && nwords > 0) words[nwords - 1] &= ((uint64_t{1} << top_bits) - 1ULL);",
        "  return words;",
        "}",
        "",
        "template <uint32_t Width, uint32_t Lo>",
        "static void assign_int_words(Int<Width>& value, const std::vector<uint64_t>& words) {",
        "  if constexpr (Lo < Width) {",
        "    constexpr uint32_t chunk = (Width - Lo >= 64) ? 64 : (Width - Lo);",
        "    value.template at<Lo + chunk - 1, Lo>() = Int<chunk>(words[Lo / 64]);",
        "    assign_int_words<Width, Lo + 64>(value, words);",
        "  }",
        "}",
        "",
        "template <uint32_t Width>",
        "static Int<Width> int_from_decimal(const char* text) {",
        "  Int<Width> value(0);",
        "  auto words = parse_words64(text, Width);",
        "  assign_int_words<Width, 0>(value, words);",
        "  return value;",
        "}",
        "",
        "template <uint32_t Width, uint32_t Lo>",
        "static void collect_int_words(const Int<Width>& value, std::vector<uint64_t>& words) {",
        "  if constexpr (Lo < Width) {",
        "    constexpr uint32_t chunk = (Width - Lo >= 64) ? 64 : (Width - Lo);",
        "    auto part = Int<chunk>(value.template at<Lo + chunk - 1, Lo>());",
        "    words.push_back(part.template to<uint64_t>());",
        "    collect_int_words<Width, Lo + 64>(value, words);",
        "  }",
        "}",
        "",
        "template <uint32_t Width>",
        "static std::string hex_from_int(const Int<Width>& value) {",
        "  std::vector<uint64_t> words;",
        "  collect_int_words<Width, 0>(value, words);",
        "  int top = static_cast<int>(words.size()) - 1;",
        "  while (top > 0 && words[top] == 0) --top;",
        "  std::ostringstream os;",
        "  os << \"0x\" << std::hex << words[top];",
        "  for (int i = top - 1; i >= 0; --i) {",
        "    os << std::setw(16) << std::setfill('0') << words[i];",
        "  }",
        "  return os.str();",
        "}",
        "",
        "static int evaluate(int argc, const char* const* argv) {" if stream else
        "int main(int argc, char** argv) {",
    ]

    arg_index = 1
    argc_check_index = len(lines)
    for port in program["ports"]:
        var = port["name"]
        source_type = source_types.get(port["name"])
        if port["direction"] != "Input":
            continue
        for flat, element in enumerate(port["element_symbols"]):
            input_order.append(element)
            expr = access_indices(var, element_indices(port, flat))
            lines.append("  " + assign_from_argv(expr, port["type"], arg_index, source_type))
            arg_index += 1

    lines.insert(argc_check_index, f"  if (argc != {arg_index}) return 97;")
    if stream:
        # Match the fresh process used for a standalone combinational case.
        for port in program["ports"]:
            if port["direction"] == "Output":
                for flat, _ in enumerate(port["element_symbols"]):
                    expr = access_indices(port["name"], element_indices(port, flat))
                    lines.append(f"  {expr} = {{}};")
    lines.append(f"  {top}();")

    for port in program["ports"]:
        if port["direction"] != "Output":
            continue
        var = port["name"]
        source_type = source_types.get(port["name"])
        for flat, element in enumerate(port["element_symbols"]):
            expr = access_indices(var, element_indices(port, flat))
            lines.append(
                f'  std::cout << "{element}=" << {cpp_value_expr(expr, port["type"], source_type)} << "\\n";'
            )

    lines += [
        "  return 0;",
        "}",
    ]
    if stream:
        lines += [
            "int main() {",
            "  std::string line;",
            "  std::size_t index = 0;",
            "  while (std::getline(std::cin, line)) {",
            "    std::istringstream in(line); std::string token;",
            '    std::vector<std::string> row{"oracle"};',
            "    while (in >> token) row.push_back(token);",
            "    std::vector<const char*> args;",
            "    for (const auto& value : row) args.push_back(value.c_str());",
            '    std::cout << "case=" << index++ << "\\n";',
            "    if (evaluate(args.size(), args.data())) return 97;",
            "  }",
            "  return 0;",
            "}",
        ]
    path.write_text("\n".join(lines) + "\n")
    return input_order


def sanitize_identifier(text: str) -> str:
    out = "".join(ch if (ch.isalnum() or ch == "_") else "_" for ch in text)
    if not out or out[0].isdigit():
        out = "_" + out
    keywords = {
        "module", "endmodule", "input", "output", "inout", "logic", "wire",
        "assign", "always", "if", "else", "case", "endcase", "function",
        "endfunction", "signed", "unsigned", "localparam", "bit", "byte",
        "shortint", "int", "longint", "reg", "integer", "time", "local",
    }
    if out in keywords:
        out += "_"
    return out


def verilator_class_name(top: str) -> str:
    return "V" + sanitize_identifier(top)


def verilator_member_name(name: str) -> str:
    # Verilator escapes double underscores in public C++ member names.
    return sanitize_identifier(name).replace("__", "___05F")


def rtl_cpp_value_expr(expr: str, t: dict[str, Any]) -> str:
    width = type_width(t)
    if width <= 64:
        return f"static_cast<unsigned long long>({expr})"
    return f"hex_from_words({expr}, {width})"


def rtl_cpp_assign_from_argv(expr: str, t: dict[str, Any], argv_index: int,
                             argv_name: str = "argv") -> str:
    width = type_width(t)
    if width <= 64:
        return f"{expr} = std::strtoull({argv_name}[{argv_index}], nullptr, 0);"
    words = (width + 31) // 32
    return (
        f"auto words_{argv_index} = parse_words({argv_name}[{argv_index}], {width}); "
        f"for (int i = 0; i < {words}; ++i) {expr}[i] = words_{argv_index}[i];"
    )


def rtl_port_names(top: str, program: dict[str, Any], rtl_text: str) -> dict[str, str]:
    """Resolve actual ANSI port names, including backend keyword renaming.

    Both emitters retain metadata order within each direction, even when CIRCT
    groups inputs before outputs or combines adjacent declarations of one type.
    Keep C++ oracle names and element labels unchanged.
    """
    text = strip_cxx_comments(rtl_text)
    header = re.search(r"\bmodule\s+" + re.escape(sanitize_identifier(top)) +
                       r"\s*\((.*?)\);", text, re.S)
    if not header:
        raise RuntimeError(f"cannot find RTL port header for {top}")
    # The emitters use literal ranges. Packed dimensions precede the name,
    # unpacked dimensions follow it. CIRCT can share a packed type across names.
    def dimensions(text: str) -> list[int]:
        return [abs(int(a) - int(b)) + 1 for a, b in
                re.findall(r"\[\s*(\d+)\s*:\s*(\d+)\s*\]", text)]

    actual: dict[str, list[str]] = {"Input": [], "Output": []}
    shapes = {}
    direction = None
    width = 1
    for declaration in header.group(1).split(","):
        explicit = re.match(r"\s*(input|output)\b", declaration)
        if explicit:
            direction = "Input" if explicit.group(1) == "input" else "Output"
        name = re.search(r"([A-Za-z_][A-Za-z0-9_$]*)\s*(?:\[[^]]+\]\s*)*$", declaration)
        if direction is None or not name:
            raise RuntimeError(f"unrecognized RTL port declaration: {declaration.strip()}")
        if explicit:
            width = math.prod(dimensions(declaration[:name.start(1)]))
        shapes[name.group(1)] = (width, dimensions(declaration[name.end(1):]))
        actual[direction].append(name.group(1))
    names: dict[str, str] = {}
    for direction in actual:
        expected = [p["name"] for p in program["ports"] if p["direction"] == direction]
        if direction == "Input" and program.get("pipeline", {}).get("register_stages", 0):
            expected.append(program["pipeline"]["clock_name"])
        if len(expected) != len(actual[direction]):
            raise RuntimeError(f"RTL {direction} port count mismatch: expected {len(expected)}, got {len(actual[direction])}")
        names.update(zip(expected, actual[direction]))
    for port in program["ports"]:
        t = port["type"]
        expected_shape = (type_width(t), t.get("array_dims", []))
        actual_shape = shapes[names[port["name"]]]
        if expected_shape != actual_shape:
            raise RuntimeError(f"RTL port shape mismatch for {port['name']}: "
                               f"expected {expected_shape}, got {actual_shape}")
    return names


def generate_verilator_harness(top: str, program: dict[str, Any], path: Path,
                               stream: bool = False,
                               port_names: dict[str, str] | None = None) -> list[str]:
    class_name = verilator_class_name(top)
    port_names = port_names or {}

    def member(name: str) -> str:
        return verilator_member_name(port_names.get(name, name))

    input_order: list[str] = []
    lines = [
        "#include <cstdlib>",
        "#include <cstdint>",
        "#include <iomanip>",
        "#include <iostream>",
        "#include <memory>",
        "#include <sstream>",
        "#include <string>",
        "#include <vector>",
        "#include <verilated.h>",
        f'#include "{class_name}.h"',
        "",
        "static std::vector<uint32_t> parse_words(const char* text, int width) {",
        "  int nwords = (width + 31) / 32;",
        "  std::vector<uint32_t> words(nwords, 0);",
        "  for (const char* p = text; *p; ++p) {",
        "    if (*p < '0' || *p > '9') continue;",
        "    uint64_t carry = static_cast<uint64_t>(*p - '0');",
        "    for (int i = 0; i < nwords; ++i) {",
        "      uint64_t next = static_cast<uint64_t>(words[i]) * 10ULL + carry;",
        "      words[i] = static_cast<uint32_t>(next & 0xffffffffULL);",
        "      carry = next >> 32;",
        "    }",
        "  }",
        "  int top_bits = width % 32;",
        "  if (top_bits != 0 && nwords > 0) words[nwords - 1] &= ((uint32_t{1} << top_bits) - 1U);",
        "  return words;",
        "}",
        "",
        "static std::string hex_from_words(const uint32_t* words, int width) {",
        "  int nwords = (width + 31) / 32;",
        "  std::vector<uint32_t> copy(words, words + nwords);",
        "  int top_bits = width % 32;",
        "  if (top_bits != 0 && nwords > 0) copy[nwords - 1] &= ((uint32_t{1} << top_bits) - 1U);",
        "  int top = nwords - 1;",
        "  while (top > 0 && copy[top] == 0) --top;",
        "  std::ostringstream os;",
        "  os << \"0x\" << std::hex << copy[top];",
        "  for (int i = top - 1; i >= 0; --i) {",
        "    os << std::setw(8) << std::setfill('0') << copy[i];",
        "  }",
        "  return os.str();",
        "}",
        "",
        "int main(int argc, char** argv) {",
        f"  auto top = std::make_unique<{class_name}>();",
    ]

    arg_index = 1
    argc_check_index = len(lines)
    stream_input_assignments: list[str] = []
    for port in program["ports"]:
        if port["direction"] != "Input":
            continue
        is_array = bool(port["type"].get("is_array"))
        for flat, element in enumerate(port["element_symbols"]):
            input_order.append(element)
            if is_array:
                expr = access_indices(
                    f"top->{member(port['name'])}",
                    element_indices(port, flat),
                )
            else:
                expr = f"top->{member(port['name'])}"
            lines.append("  " + rtl_cpp_assign_from_argv(expr, port["type"], arg_index))
            stream_input_assignments.append("  " + rtl_cpp_assign_from_argv(
                expr, port["type"], arg_index, argv_name="row_args.data()"))
            arg_index += 1

    lines.insert(argc_check_index, f"  if (argc != {arg_index}) return 97;")
    lines.append("  top->eval();")
    output_start = len(lines)

    for port in program["ports"]:
        if port["direction"] != "Output":
            continue
        is_array = bool(port["type"].get("is_array"))
        for flat, element in enumerate(port["element_symbols"]):
            if is_array:
                expr = access_indices(
                    f"top->{member(port['name'])}",
                    element_indices(port, flat),
                )
            else:
                expr = f"top->{member(port['name'])}"
            lines.append(
                f'  std::cout << "{element}=" << {rtl_cpp_value_expr(expr, port["type"])} << "\\n";'
            )

    if stream or program.get("pipeline"):
        outputs = lines[output_start:]
        n = program.get("pipeline", {}).get("register_stages", 0)
        clock = member(program.get("pipeline", {}).get("clock_name", "clk"))
        lines = lines[:argc_check_index]
        lines += [
            "  if (argc != 1) return 97;",
            "  std::vector<std::vector<std::string>> rows;",
            "  std::string line;",
            "  while (std::getline(std::cin, line)) {",
            "    std::istringstream in(line); std::string token;",
            '    std::vector<std::string> row{"rtl_tb"};',
            "    while (in >> token) row.push_back(token);",
            f"    if (row.size() != {arg_index}) return 97;",
            "    rows.push_back(std::move(row));",
            "  }",
        ]
        if n:
            lines += [f"  top->{clock} = 0;"]
        lines += [
            "  top->eval();",
            f"  for (std::size_t cycle = 0; cycle <= rows.size() + {n}; ++cycle) {{",
        ]
        if n:
            lines += [f"    top->{clock} = 0; top->eval();"]
        lines += [
            # Capture external output D BEFORE the edge changes internal Q.
            # These values are the explicitly modeled external output register.
            f"    if (cycle >= {n + 1} && cycle - {n + 1} < rows.size()) {{",
            f'      std::cout << "case=" << (cycle - {n + 1}) << "\\n";',
        ]
        lines += ["    " + line for line in outputs]
        lines += ["    }"]
        if n:
            lines += [f"    top->{clock} = 1; top->eval();"]
        lines += [
            # Drive external input Q AFTER the edge so input and internal
            # registers sample their old D values simultaneously.
            "    if (cycle < rows.size()) {",
            "      std::vector<const char*> row_args;",
            "      for (const auto& value : rows[cycle]) row_args.push_back(value.c_str());",
        ]
        lines += ["    " + line for line in stream_input_assignments]
        lines += ["    }", "    top->eval();", "  }"]

    lines += [
        "  top->final();",
        "  return 0;",
        "}",
    ]
    path.write_text("\n".join(lines) + "\n")
    return input_order


def parse_key_values(stdout: str) -> dict[str, int]:
    values: dict[str, int] = {}
    for line in stdout.splitlines():
        if not line.strip():
            continue
        name, value = line.split("=", 1)
        values[name] = int(value, 0)
    return values


def parse_stream_results(stdout: str, cases: int) -> list[dict[str, int]]:
    results: list[dict[str, int]] = []
    for line in stdout.splitlines():
        if line.startswith("case="):
            if int(line[len("case="):]) != len(results):
                raise RuntimeError("streamed case ordering mismatch")
            results.append({})
        elif line.strip():
            if not results:
                raise RuntimeError("streamed output before first case")
            results[-1].update(parse_key_values(line))
    if len(results) != cases:
        raise RuntimeError(f"stream returned {len(results)} cases, expected {cases}")
    return results


def check_pipeline_metadata(program: dict[str, Any], latency: int | None, clock: str) -> None:
    """Verify the requested timing independently of the generated testbench."""
    pipeline = program.get("pipeline", {})
    depth = latency or 0
    if pipeline.get("register_stages", 0) != depth:
        raise RuntimeError(f"expected {depth} pipeline stages, got {pipeline}")
    if depth and (pipeline.get("external_capture_cycles") != depth + 1 or
                  pipeline.get("clock_name") != clock):
        raise RuntimeError(f"expected {depth + 1} external cycles on {clock}, got {pipeline}")


def build_verilator(verilator: str, top: str, rtl: Path, harness: Path, work: Path) -> Path:
    mdir = work / "obj_dir"
    cmd = [
        verilator,
        "--cc",
        "--exe",
        "--build",
        "--sv",
        "--top-module",
        sanitize_identifier(top),
        "--Mdir",
        str(mdir),
        str(rtl),
        str(harness),
        "-CFLAGS",
        "-std=c++20",
    ]
    run(cmd, cwd=ROOT)
    exe = mdir / verilator_class_name(top)
    if not exe.exists():
        raise FileNotFoundError(f"Verilator executable not found: {exe}")
    return exe


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("source", type=Path)
    ap.add_argument("--top", required=True, help="Top function name or '*' wildcard pattern")
    ap.add_argument("--build-dir", type=Path, default=ROOT / "build")
    ap.add_argument("--cases", type=int, default=100)
    ap.add_argument(
        "--latency", type=int, default=None, metavar="N",
        help="insert N internal register boundaries and verify continuous inputs at N+1 external cycles; 0 tests combinational boundary timing",
    )
    ap.add_argument("--clock-name", default="clk")
    inputs = ap.add_mutually_exclusive_group()
    inputs.add_argument("--edge-cases", action="store_true",
                        help="use the first six cases for boundary inputs")
    inputs.add_argument("--exhaustive", action="store_true",
                        help="enumerate all input combinations, requiring the exact --cases count")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--cxx", default=default_cxx())
    ap.add_argument("--verilator", default=shutil.which("verilator") or "verilator")
    ap.add_argument("--beopt", action="append", default=[],
                    help="BEIR optimization option to pass to predicate-expand, e.g. none")
    ap.add_argument("--circt", action="store_true",
                    help="emit RTL through the CIRCT backend instead of the native emitter")
    ap.add_argument(
        "--input-config", type=Path,
        help="JSON fixture manifest containing optional per-input ranges",
    )
    ap.add_argument(
        "--input-range", action="append", default=[], type=parse_input_range,
        metavar="NAME=MIN:MAX",
        help="constrain a raw input element; may be repeated and overrides the manifest",
    )
    ap.add_argument("--lint-only", action="store_true",
                    help="validate port metadata and run Verilator lint without simulation")
    ap.add_argument("--keep", action="store_true")
    args = ap.parse_args()
    if args.latency is not None and args.latency < 0:
        ap.error("--latency must be non-negative")
    if args.cases <= 0:
        ap.error("--cases must be positive")

    source = args.source.resolve()
    build_dir = args.build_dir.resolve()
    predicate = find_exe(build_dir)
    work = Path(tempfile.mkdtemp(prefix="rtlzz_rtl_diff_", dir="/tmp"))
    try:
        portmeta = work / "program.portmeta.json"
        rtl = work / "program.sv"
        common_args = [
            str(predicate), str(source), "--top", args.top,
            "--unroll-limit", "4096",
            "--vullib", str(ROOT / "third_party/vulsim/vullib"),
            "--clang-arg", f"-I{ROOT}",
        ]
        if args.latency is not None:
            common_args += ["--latency", str(args.latency), "--clock-name", args.clock_name]
        for opt in args.beopt:
            common_args += ["--beopt", opt]
        run(common_args + ["--format", "portmeta", "-o", str(portmeta)], cwd=ROOT)
        rtl_args = common_args + ["--format", "rtl", "-o", str(rtl)]
        if args.circt:
            rtl_args.append("--circt")
        run(rtl_args, cwd=ROOT)
        program = json.loads(portmeta.read_text())
        check_pipeline_metadata(program, args.latency, args.clock_name)
        write_guards = write_data_guards(program)
        resolved_top = program.get("function", args.top)
        port_names = rtl_port_names(resolved_top, program, rtl.read_text())
        if args.lint_only:
            run([args.verilator, "--lint-only", "--sv", "--top-module",
                 sanitize_identifier(resolved_top), str(rtl)], cwd=work)
            print(f"PASS port metadata and RTL lint for {source}")
            return 0
        try:
            input_config = args.input_config.resolve() if args.input_config else None
            input_ranges = manifest_input_ranges(input_config, source)
            for name, limits in args.input_range:
                input_ranges[name] = limits
            validate_input_ranges(program, input_ranges)
            if args.exhaustive:
                input_cases = exhaustive_inputs(program, input_ranges, args.cases)
            else:
                rng = random.Random(args.seed)
                input_cases = edge_inputs(program, input_ranges)[:args.cases] if args.edge_cases else []
                input_cases.extend(random_inputs(program, rng, input_ranges)
                                   for _ in range(args.cases - len(input_cases)))
        except (OSError, json.JSONDecodeError, ValueError) as exc:
            ap.error(str(exc))

        stream = args.latency is not None or args.exhaustive
        oracle_cpp = work / "oracle.cpp"
        oracle_input_order = generate_harness(
            source, resolved_top, program, oracle_cpp, stream=stream)
        oracle_exe = work / "oracle"
        run([
            args.cxx, "-std=c++20", str(oracle_cpp),
            f"-I{ROOT}", f"-I{ROOT / 'third_party/vulsim/vullib'}",
            "-o", str(oracle_exe),
        ], cwd=ROOT)

        rtl_tb_cpp = work / "rtl_tb.cpp"
        rtl_input_order = generate_verilator_harness(
            resolved_top, program, rtl_tb_cpp, stream=stream,
            port_names=port_names)
        if rtl_input_order != oracle_input_order:
            raise RuntimeError(
                f"input order mismatch: rtl={rtl_input_order} oracle={oracle_input_order}"
            )
        rtl_exe = build_verilator(args.verilator, resolved_top, rtl, rtl_tb_cpp, work)

        output_masks = {name: mask(type_width(port["type"])) for port in program["ports"]
                        if port["direction"] == "Output" for name in port["element_symbols"]}
        if not output_masks:
            raise RuntimeError("no outputs to compare")
        if stream:
            batch = "".join(" ".join(str(values[name]) for name in rtl_input_order) + "\n"
                            for values in input_cases)

            def simulate(exe: Path) -> list[dict[str, int]]:
                result = subprocess.run([str(exe)], input=batch, text=True,
                                        capture_output=True, cwd=ROOT, check=True)
                return parse_stream_results(result.stdout, args.cases)

            oracle_rows = simulate(oracle_exe)
            rtl_rows = simulate(rtl_exe)
        for case, inputs in enumerate(input_cases):
            if stream:
                expected, actual = oracle_rows[case], rtl_rows[case]
            else:
                argv = [str(inputs[name]) for name in rtl_input_order]
                try:
                    expected = parse_key_values(run([str(oracle_exe)] + argv, cwd=ROOT).stdout)
                except subprocess.CalledProcessError as exc:
                    cause = signal.strsignal(-exc.returncode) if exc.returncode < 0 else f"exit code {exc.returncode}"
                    print(f"C++ oracle failed before RTL comparison: case={case} cause={cause}",
                          file=sys.stderr)
                    print(f"inputs={inputs}", file=sys.stderr)
                    raise
                actual = parse_key_values(run([str(rtl_exe)] + argv, cwd=ROOT).stdout)
            if expected.keys() != output_masks.keys() or actual.keys() != output_masks.keys():
                raise RuntimeError(f"incomplete or unexpected outputs in case {case}")
            for name, exp in expected.items():
                # Disabled write data is unobservable. Enable outputs themselves
                # and all resetvalue outputs are still compared unconditionally.
                if name in write_guards and expected[write_guards[name]] == 0:
                    continue
                got = actual.get(name)
                exp &= output_masks[name]
                if got != exp:
                    print(f"Mismatch case={case} output={name}: rtl={got} cpp={exp}", file=sys.stderr)
                    print(f"inputs={inputs}", file=sys.stderr)
                    if args.keep:
                        print(f"workdir={work}", file=sys.stderr)
                    else:
                        print("rerun with --keep to inspect temporary artifacts", file=sys.stderr)
                    return 1
        backend = "CIRCT" if args.circt else "native"
        timing = f", {args.latency} internal stages / {args.latency + 1} external cycles" if args.latency is not None else ""
        mode = "exhaustive " if args.exhaustive else ""
        print(f"PASS {args.cases} {mode}RTL cases for {source} ({backend} backend{timing})")
        return 0
    except subprocess.CalledProcessError as exc:
        print(f"command failed ({exc.returncode}): {exc.cmd}", file=sys.stderr)
        if exc.stdout:
            print(exc.stdout[-2000:], file=sys.stderr)
        if exc.stderr:
            print(exc.stderr, file=sys.stderr)
        return 1
    finally:
        if args.keep:
            print(f"kept {work}")
        else:
            shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
