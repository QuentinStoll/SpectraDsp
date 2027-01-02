"""Select compilation database entries for run-clang-tidy."""

import re
import subprocess
import sys
from pathlib import Path


def select_files(base):
    root = re.escape(Path.cwd().as_posix())
    full = f"^{root}/(Source|Tests)/"
    if not base:
        return full

    # A new branch or a multi-commit push can lack the base in a shallow checkout.
    if subprocess.run(
        ["git", "cat-file", "-e", f"{base}^{{commit}}"], stderr=subprocess.DEVNULL, check=False
    ).returncode:
        return full

    diff = subprocess.check_output(["git", "diff", "--name-only", "--no-renames", "-z", base, "HEAD"])
    files = diff.decode().split("\0")
    sources = []
    for path in files:
        if path in {".clang-tidy", ".github/workflows/CI.yml", "scripts/clang_tidy_scope.py"}:
            return full
        if path.startswith("cmake/") or path.endswith(("CMakeLists.txt", ".cmake")):
            return full
        if path.startswith(("Source/", "Tests/")):
            if path.endswith((".h", ".hpp", ".hh", ".hxx", ".inl")):
                return full
            if path.endswith((".c", ".cpp", ".cc", ".cxx")) and Path(path).is_file():
                sources.append(re.escape(path))

    return f"^{root}/({'|'.join(sources)})$" if sources else ""


if __name__ == "__main__":
    print(select_files(sys.argv[1]))
