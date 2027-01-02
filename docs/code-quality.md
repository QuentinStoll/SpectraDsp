# C++ code quality

The [CI workflow](../.github/workflows/CI.yml) checks formatting in `Source/` and `Tests/` and builds the application and tests with C++20. After formatting, the Linux clang-tidy 18 job runs in parallel with the builds and tests. It generates the CMake compilation database and JUCE headers for analysis. The release job can publish once its own prerequisites pass, while analysis continues.

On pull requests and working branch pushes, [file selection](../scripts/clang_tidy_scope.py) compares the checked-out revision with the PR base or the previous push revision. It analyzes changed C++ source files and skips analysis for documentation-only changes. Header or build configuration changes trigger a full scan because they can affect multiple translation units. Pushes to `Main`, manual runs and unavailable comparison bases also trigger a full scan.

## Rules

The [clang-format configuration](../.clang-format) uses Google style with four-space indentation, spaces in place of tabs, sorted and regrouped includes, and namespace closing comments. The column limit is disabled to keep formatting from wrapping long expressions and strings solely by length. Formatting violations fail CI.

| clang-tidy rules | Purpose |
| --- | --- |
| `clang-analyzer-*` | Analyze execution paths for defects such as null dereferences, invalid memory access, and uninitialized reads. |
| `bugprone-*` | Flag suspicious language constructs and common C++ errors. |
| `performance-*` | Flag avoidable copies and similar overhead in C++ code. |
| `google-*`, `readability-*` | Check established style and readability conventions. The [clang-tidy configuration](../.clang-tidy) specifies `CamelCase` for classes, structs and functions, `camelBack` for variables, and a trailing underscore for private members. |
| `modernize-*` | Suggest clearer C++ idioms and standard library features. |

`-*` resets the default check list so the project opts into the families in the table. Platform- and framework-specific families such as `android-*`, `mpi-*` and `abseil-*` target APIs outside the build. Style suites such as `llvm-*` and `fuchsia-*` would add separate conventions alongside the project's Google style. Suites such as `cert-*`, `cppcoreguidelines-*`, and `hicpp-*` overlap with the selected rules and introduce separate standards. List the exact enabled checks with `clang-tidy-18 --config-file=.clang-tidy --list-checks`. See the [LLVM check list](https://releases.llvm.org/18.1.8/tools/clang/tools/extra/docs/clang-tidy/checks/list.html) for individual rules.

The analysis job prints diagnostic counts and uploads `clang-tidy-report` for triage under [QA-05](https://github.com/QuentinStoll/SpectraDsp/issues/201). Compare only full scans with the baseline. Counts include repeated diagnostics from headers shared by translation units. Header diagnostics are limited to `Source/Include/` and `Tests/`. `WarningsAsErrors` is empty so existing warnings can be reviewed and addressed incrementally. An analyzer failure or a C++ compilation error fails the job. C++ type checking comes from the compiler during application and test builds and from Clang when parsing the selected translation units.

The [initial code quality baseline](code-quality-baseline.md), measured on 18 December 2026, records 42,014 warnings before merging Main (`5a0aaad`), 49,368 after the merge (`dd98876`), and 49,360 after critical fixes (`0d75c22`). All three analyses reported 0 errors. The report includes each revision, scope and prioritized findings for future comparisons.

## Run locally

Check formatting from the repository root in PowerShell with clang-format 18 on `PATH`, the same major version used by CI on Ubuntu 24.04.

```powershell
$files = git ls-files -- Source Tests | Where-Object { $_ -match '\.(c|cpp|h|hpp)$' }
clang-format --version
clang-format --dry-run --Werror @files
```

On Ubuntu 24.04, install `clang-tidy-18` and the [Linux build prerequisites](../README.md#prerequisites). From the repository root, use a Makefiles or Ninja build to generate `build/compile_commands.json` and build the plugin to generate its JUCE headers. See the [CMake compilation database reference](https://cmake.org/cmake/help/latest/variable/CMAKE_EXPORT_COMPILE_COMMANDS.html) for supported generators.

```sh
./install.sh build
clang-tidy-18 --config-file=.clang-tidy --verify-config
run-clang-tidy-18 -clang-tidy-binary clang-tidy-18 -config-file .clang-tidy \
  -p build -j 2 -quiet "^${PWD}/(Source|Tests)/"
```
