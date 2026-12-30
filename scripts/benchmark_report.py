"""Write the wiki page that compares Spectra's audio benchmarks between versions.

The CI measures every push on Main and keeps the results on the gh-pages branch
(dev/bench/data.js). This script turns that history into one Markdown page.
"""

from __future__ import annotations

import argparse
import json
import subprocess
from pathlib import Path

SUITE = "Profiler audio"
CHART_VERSIONS = 15
# Realtime ratios come from shared CI machines: the same code has measured from half to twice as fast.
NOISE = 2.0


def load_runs(data_js: str) -> list[dict]:
    """Runs of the audio suite, oldest first, one per commit (the last one wins)."""
    data = json.loads(data_js[data_js.index("{"):].rstrip().rstrip(";"))
    by_commit: dict[str, dict] = {}
    for run in data["entries"].get(SUITE, []):
        by_commit.pop(run["commit"]["id"], None)
        by_commit[run["commit"]["id"]] = run
    return sorted(by_commit.values(), key=lambda run: run["date"])


def parse_tags(listing: str) -> dict[str, str]:
    """Commit id to release tag, from `git tag --format` with both object names."""
    tags = {}
    for line in listing.splitlines():
        direct, peeled, name = line.split("|")
        tags[peeled or direct] = name
    return tags


def versions(runs: list[dict], tags: dict[str, str]) -> list[dict]:
    """Released runs, plus the newest run of Main when it is not released yet."""
    found = []
    for index, run in enumerate(runs):
        commit = run["commit"]["id"]
        if commit in tags or index == len(runs) - 1:
            found.append({
                "label": tags.get(commit, f"Main ({commit[:7]})"),
                "url": run["commit"]["url"],
                "values": {bench["name"]: bench for bench in run["benches"]},
            })
    return found


def is_time(bench: dict) -> bool:
    return "realtime" in bench["unit"]


def show(bench: dict | None) -> str:
    if bench is None:
        return "–"
    return f"{bench['value'] * 100:.2f} %" if is_time(bench) else f"{bench['value']:g}"


def change(before: dict | None, after: dict | None) -> str:
    if before is None or after is None:
        return "new" if before is None else "removed"
    if before["value"] == after["value"]:
        return "same"
    if before["value"] == 0:
        return "changed"
    ratio = after["value"] / before["value"] - 1.0
    text = f"{ratio:+.0%}"
    if is_time(after) and 1.0 / NOISE < after["value"] / before["value"] < NOISE:
        return f"{text} (within noise)"
    return f"{text} {'slower' if ratio > 0 else 'faster'}" if is_time(after) else text


def chart(name: str, rows: list[dict]) -> list[str]:
    shown = [row for row in rows if name in row["values"]][-CHART_VERSIONS:]
    if len(shown) < 2:
        return []
    labels = ", ".join(f'"{row["label"].rsplit("-", 1)[-1]}"' for row in shown)
    values = ", ".join(f"{row['values'][name]['value'] * 100:.3f}" for row in shown)
    return [
        "```mermaid", "xychart-beta", f'    title "{name}"', f"    x-axis [{labels}]",
        '    y-axis "% of real time"', f"    line [{values}]", "```", "",
    ]


def render(runs: list[dict], tags: dict[str, str]) -> str:
    rows = versions(runs, tags)
    lines = [
        "# Benchmarks", "",
        "Audio measurements of every Spectra version, taken by the CI at 48 kHz. Lower is better everywhere.", "",
        "- **Latency** and **lookahead** are in samples. They are exact: any change is a real one.",
        "- **Realtime ratio** is the share of real time one effect needs. 1 % means one second of sound takes 10 ms to compute.",
        "  It is measured on shared CI machines of uneven speed, so only a change of two times or more between versions counts.", "",
        "_This page is written by the CI. Changes made by hand are replaced._", "",
    ]
    if not rows:
        return "\n".join(lines + ["No measurement yet.", ""])

    # Newest version first in the order of its own benchmarks, then the retired ones.
    names: list[str] = []
    for row in reversed(rows):
        names += [name for name in row["values"] if name not in names]

    if len(rows) > 1:
        before, after = rows[-2], rows[-1]
        lines += [f"## {after['label']} compared with {before['label']}", "",
                  f"| Benchmark | {before['label']} | {after['label']} | Change |", "| --- | ---: | ---: | --- |"]
        for name in names:
            old, new = before["values"].get(name), after["values"].get(name)
            if old or new:
                lines.append(f"| {name} | {show(old)} | {show(new)} | {change(old, new)} |")
        lines.append("")

    lines += ["## All versions", "", "| Version | " + " | ".join(names) + " |", "| --- |" + " ---: |" * len(names)]
    for row in reversed(rows):
        lines.append(f"| [{row['label']}]({row['url']}) | " + " | ".join(show(row["values"].get(name)) for name in names) + " |")
    lines.append("")

    timed = [name for name in names if any(name in row["values"] and is_time(row["values"][name]) for row in rows)]
    charts = [line for name in timed for line in chart(name, rows)]
    if charts:
        lines += ["## Trends", "", f"Last {CHART_VERSIONS} versions, named by the last number of their tag.", "", *charts]
    return "\n".join(lines)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", type=Path, required=True, help="data.js from the gh-pages branch")
    parser.add_argument("--output", type=Path, required=True, help="Markdown page to write")
    arguments = parser.parse_args()

    listing = subprocess.run(
        ["git", "tag", "--list", "v*", "--format=%(objectname)|%(*objectname)|%(refname:short)"],
        check=True, capture_output=True, text=True).stdout
    page = render(load_runs(arguments.data.read_text(encoding="utf-8")), parse_tags(listing))
    arguments.output.write_text(page, encoding="utf-8", newline="\n")


if __name__ == "__main__":
    main()
