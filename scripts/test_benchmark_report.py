import json
import unittest

import benchmark_report as report


def run(commit, date, **benches):
    return {
        "commit": {"id": commit * 40, "url": f"https://example.com/{commit}"},
        "date": date,
        "benches": [{"name": name.replace("_", " "), "value": value, "unit": unit} for name, (value, unit) in benches.items()],
    }


def data_js(*runs):
    return "window.BENCHMARK_DATA = " + json.dumps({"entries": {report.SUITE: list(runs)}}) + "\n"


SAMPLES = "samples"
REALTIME = "x realtime"


class BenchmarkReportTests(unittest.TestCase):
    def test_compares_releases_and_skips_other_commits(self):
        runs = report.load_runs(data_js(
            run("a", 1, Latency=(3, SAMPLES), Ratio=(0.01, REALTIME)),
            run("b", 2, Latency=(9, SAMPLES), Ratio=(0.09, REALTIME)),
            run("c", 3, Latency=(6, SAMPLES), Ratio=(0.02, REALTIME))))
        page = report.render(runs, {"a" * 40: "v1-1", "c" * 40: "v1-2"})
        self.assertIn("## v1-2 compared with v1-1", page)
        self.assertIn("| Latency | 3 | 6 | +100% |", page)
        self.assertIn("| Ratio | 1.00 % | 2.00 % | +100% slower |", page)
        self.assertNotIn("9.00 %", page)
        self.assertIn('x-axis ["1", "2"]', page)

    def test_names_an_unreleased_main(self):
        runs = report.load_runs(data_js(run("a", 1, Latency=(3, SAMPLES)), run("b", 2, Latency=(3, SAMPLES), New=(1, SAMPLES))))
        page = report.render(runs, {"a" * 40: "v1-1"})
        self.assertIn("## Main (bbbbbbb) compared with v1-1", page)
        self.assertIn("| Latency | 3 | 3 | same |", page)
        self.assertIn("| New | – | 1 | new |", page)

    def test_small_moves_are_noise(self):
        self.assertEqual(report.change({"value": 0.10, "unit": REALTIME}, {"value": 0.11, "unit": REALTIME}), "+10% (within noise)")

    def test_last_run_of_a_commit_wins(self):
        runs = report.load_runs(data_js(run("a", 1, Latency=(3, SAMPLES)), run("a", 2, Latency=(4, SAMPLES))))
        self.assertEqual([r["benches"][0]["value"] for r in runs], [4])

    def test_empty_history_and_annotated_tags(self):
        self.assertIn("No measurement yet.", report.render([], {}))
        self.assertEqual(report.parse_tags("aaa||v1\nbbb|ccc|v2"), {"aaa": "v1", "ccc": "v2"})


if __name__ == "__main__":
    unittest.main()
