"""Keep fast checks on the same compiler paths as full simulations."""
from pathlib import Path
import unittest

from regression import BENCHES, FIXTURES, PIPELINE, SMOKE, cases


class RegressionPlanTest(unittest.TestCase):
    def test_lite_covers_all_designs_and_emitters(self):
        plan = list(cases(False, True))
        self.assertEqual(len(plan), len(dict(plan)))
        designs = {str(p) for p in FIXTURES.rglob("*.logic.cpp")}
        self.assertTrue(designs)
        for backend in ("native", "circt"):
            commands = [cmds[0] for name, cmds in plan
                        if name.endswith("-" + backend) and "scripts/differential_rtl.py" in cmds[0]]
            self.assertEqual({cmd[2] for cmd in commands}, designs)
            simulated = {Path(cmd[2]) for cmd in commands if "--lint-only" not in cmd}
            self.assertEqual(simulated, set(SMOKE))
            for source, suffixes in SMOKE.items():
                self.assertEqual(sum(cmd[2] == str(source) and "--lint-only" not in cmd
                                     for cmd in commands), len(suffixes))
            for src in designs:
                variants = [cmd for cmd in commands if cmd[2] == src]
                if PIPELINE in Path(src).parents:
                    self.assertEqual({cmd[cmd.index("--latency") + 1] for cmd in variants},
                                     {"0", "2", "3", "8"})
                else:
                    self.assertEqual({"--beopt" in cmd for cmd in variants}, {True, False})
            for bench in BENCHES:
                self.assertIn("--lint-only", dict(plan)[bench + "-" + backend][1])

    def test_full_simulates_and_native_only_avoids_circt(self):
        for full in (False, True):
            for name, cmds in cases(full, False):
                for cmd in cmds:
                    self.assertNotIn("--circt", cmd, name)
                    if full:
                        self.assertNotIn("--lint-only", cmd, name)
                if name in ("pipeline-test-native", "beir-case-test"):
                    self.assertIn("--no-circt", cmds[0])
