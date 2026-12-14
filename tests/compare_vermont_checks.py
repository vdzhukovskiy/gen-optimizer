"""Simulate QGIS and --check process results without a QGIS installation."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "experiments"))
import compare_vermont as compare


class ComparisonChecks(unittest.TestCase):
    def series(self, responses):
        def simulate(command, **kwargs):
            if "--check" not in command:
                return subprocess.CompletedProcess(command, 0, "", "")
            code, kind, evaluation = next(replies)
            folder = command[command.index("--check") - 1]
            folder.mkdir()
            data = dict(exit_code=code, failure_kind=kind, message="test")
            if evaluation is not None:
                data["evaluation"] = evaluation
            (folder / "report.json").write_text(json.dumps(data))
            return subprocess.CompletedProcess(command, code, "", "test")

        replies = iter(responses)
        with tempfile.TemporaryDirectory() as root, patch("subprocess.run", simulate):
            return compare.qgis_series(["publisher", "input"], Path(root) / "grid",
                                       range(len(responses)))

    def test_candidate_rejection_continues(self):
        result = self.series([(2, "candidate_rejected", None),
                              (3, "candidate_rejected", {"ratio_ok": False}),
                              (0, None, {"vertices": 42, "upper_m": 7})])
        self.assertEqual(result["runs"], 3)
        self.assertFalse(result["trials"][0]["accepted"])
        self.assertEqual(result["trials"][0]["failure_kind"], "candidate_rejected")
        self.assertEqual(result["selected"]["vertices"], 42)

    def test_partial_calculation_failure_stops(self):
        with tempfile.TemporaryDirectory() as root:
            folder = Path(root)
            data = dict(exit_code=3, failure_kind="candidate_rejected", calculation_errors=1)
            (folder / "report.json").write_text(json.dumps(data))
            with patch.object(compare, "timed", return_value=(1, "", 3)):
                with self.assertRaises(RuntimeError):
                    compare.run_report(["publisher"], folder)

    def test_fatal_or_ambiguous_stops(self):
        for code, kind in [(2, "invalid_input"), (2, None), (3, "internal_error"),
                           (4, "internal_error"), (0, "internal_error")]:
            with self.subTest(code=code, kind=kind), self.assertRaises(RuntimeError):
                self.series([(code, kind, None)])


if __name__ == "__main__":
    unittest.main()
