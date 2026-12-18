# Initial code quality baseline (QA-05)

The current measurement at `dd98876` (18 December 2026, after the Main merge) records **49,368 warnings, 0 errors and 87 analyzed translation units**. The first measurement at `5a0aaad` is retained to make the evolution of the metrics traceable.

## Initial measurement on 18 December 2026 (before Main merge)

The initial measurement for [QA-05](https://github.com/QuentinStoll/SpectraDsp/issues/201) is the first available complete clang-tidy report from the project's configured CI pipeline. It was generated on the `chore/testing-and-code-quality` branch at commit `5a0aaada25b44a1ee3599c1c4ec4a44e93fbb17f`, before the subsequent merge of Main (`dd98876`). The baseline is fixed to that earlier revision for comparison with future measurements.

| Measurement metadata | Value |
| --- | --- |
| Analysis time (UTC) | 2026-12-18, 10:07:38–10:30:48 |
| Environment | GitHub Actions, Ubuntu 24.04 x64, C++20 |
| Analysis tool | clang-tidy 18.1.3 (Ubuntu package `1:18.1.3-1ubuntu1`), using the repository `.clang-tidy` configuration |
| Scope | 80 unique C++ translation units (65 in `Source/`, 15 in `Tests/`), covering all tracked `.cpp` files at the measured revision |
| CI analysis step | Passed |
| Full diagnostics | [clang-tidy-report artifact](https://github.com/QuentinStoll/SpectraDsp/actions/runs/50271811035/artifacts/17215804972) |
| CI job | [Build (linux-x64)](https://github.com/QuentinStoll/SpectraDsp/actions/runs/50271811035/job/155056399408) |

The analyzer configuration validation and project build also passed. The report was downloaded and counted on 18 December 2026. SHA-256 of the extracted `clang-tidy.log`: `b61771565442a9c4fbaf5b3520f79265d43f1d1e42ccfe0e3069c0ecff300125`. The CI artifact expires on 1 January 2027. A local copy was saved under `build/qa05-analysis/ci-report/clang-tidy.log`.

## Results

| Metric | Initial value |
| --- | ---: |
| Warnings (CI counting method) | 42,014 |
| Errors, including fatal errors | 0 |
| Distinct warning lines | 11,360 |
| Warnings located in `Source/` or `Tests/` | 42,010 |
| Distinct warning lines in `Source/` or `Tests/` | 11,357 |
| Warnings located in JUCE headers | 4 |

The primary metrics count every displayed `: warning: ` or `: error: ` diagnostic, including repetitions across translation units, consistently with the CI workflow. Distinct warning lines use exact equality of the full diagnostic line, including file, position, message and check name. The compiler's aggregate `warnings generated` messages also include suppressed warnings and are excluded from these metrics. All five core analyzer warning occurrences are included in the warning count and require triage.

### Warning distribution

| Rule family | Occurrences |
| --- | ---: |
| `readability-*` | 30,540 |
| `modernize-*` | 10,220 |
| `google-*` | 529 |
| `performance-*` | 398 |
| `bugprone-*` | 313 |
| `clang-analyzer-*` | 14 |
| **Total** | **42,014** |

For diagnostics listing multiple checks, the first check determines the rule family. The five most frequent individual checks are identifier naming (16,643), trailing return types (7,901), literal suffix capitalization (7,521), magic numbers (4,026), and missing `[[nodiscard]]` (1,864).

## Major quality issues

Priorities below are based on the potential impact of the reported diagnostics. File positions refer to the measured revision. Static analyzer findings require confirmation through code review and targeted tests before being treated as proven runtime defects.

| Priority | Finding | Evidence and follow-up |
| --- | --- | --- |
| High | Possible null dereference or out-of-bounds access (5 core analyzer occurrences, 4 distinct lines) | `Tests/PresetCatalogTests.cpp:69` dereferences a parameter after a non-fatal `expect(master != nullptr)`. Guard the dereference. The other diagnostics point into JUCE's `juce_AudioSampleBuffer.h` and `juce_AudioBlock.h`. Inspect the associated project call paths and audio buffer invariants. |
| High | Integer arithmetic and conversion risks | 66 `bugprone-misplaced-widening-cast`, 19 narrowing conversion and 6 implicit widening-of-multiplication diagnostics. Review size and offset arithmetic, especially `AmpCapture.cpp:54`, `FxRack.cpp:98`, and `PluginProcessor.cpp:1018`, where multiplication occurs before widening. |
| High | Swallowed exceptions | `PluginProcessor.cpp:199` has an empty `catch (...)` around background work. Verify how failed work is propagated so downstream consumers can detect unsuccessful processing. |
| Medium | Easily swapped parameters | 217 occurrences (80 distinct lines). Review adjacent same-type index and range parameters, particularly those in `SignalChainLayout.h:487` and `:504`, and consider targeted tests for ordering and boundaries. |
| Medium | High cognitive complexity | 31 functions or lambdas exceed the threshold of 25, including `PluginProcessor.cpp:580` (`processBlock`, 38), `FxRack.cpp:219` (`process`, 43), and `AmpCapture.cpp:84` (`analyse`, 40). Prioritize focused decomposition and regression coverage for audio processing and capture. |
| Medium | Virtual calls during construction | 8 occurrences, including `PluginEditor.cpp:435` and `CustomTabs.cpp:46`; verify whether the layout initialization requires virtual dispatch. |
| Low | Style and maintainability debt | Naming, trailing return types, literal suffixes and magic numbers account for 36,091 warning occurrences. Address repetitive conventions incrementally. Review the 6 `performance-unnecessary-value-param` findings separately where copies might affect performance. |

The findings provide the starting inventory for the technical debt and remediation work. QA-05 establishes the measurement before fixes, and subsequent tickets can use it to record improvements.

## Updated measurement on 18 December 2026 (after Main merge)

Workflow #317 was manually triggered on `chore/testing-and-code-quality` at commit `dd9887668c1d86819f0ff40488d9c2a1c2f574c0`. The Linux build, clang-tidy configuration validation, analysis and artifact upload all passed. Both runs used clang-tidy 18.1.3 with the same `.clang-tidy` configuration and CI analysis command.

| Measurement metadata | Value |
| --- | --- |
| Analysis time (UTC) | 2026-12-18, 14:53:09–15:36:12 |
| Environment | GitHub Actions, Ubuntu 24.04 x64, C++20 |
| Analysis tool | clang-tidy 18.1.3 (Ubuntu package `1:18.1.3-1ubuntu1`) |
| Scope | 87 unique C++ translation units (71 in `Source/`, 16 in `Tests/`), covering all tracked `.cpp` files at `dd98876` |
| CI analysis step | Passed |
| Full diagnostics | [clang-tidy-report artifact](https://github.com/QuentinStoll/SpectraDsp/actions/runs/50318824213/artifacts/17240966388) |
| CI job | [Build (linux-x64)](https://github.com/QuentinStoll/SpectraDsp/actions/runs/50318824213/job/155216471833) |

The report was downloaded and counted on 18 December 2026. SHA-256 of the extracted `clang-tidy.log`: `d237c21b90ac3c4e74f292d8008e96280a1066373875e5cf35ba969208b4045d`. The CI artifact expires on 1 January 2027. A local copy was saved under `build/qa05-analysis/post-merge/ci-report/clang-tidy.log`.

### Comparison with the initial measurement

| Metric | Before merge (`5a0aaad`) | After merge (`dd98876`) | Change |
| --- | ---: | ---: | ---: |
| Translation units | 80 | 87 | +7 |
| Warnings (CI counting method) | 42,014 | 49,368 | +7,354 (+17.5%) |
| Errors, including fatal errors | 0 | 0 | 0 |
| Distinct warning lines | 11,360 | 12,230 | +870 (+7.7%) |
| Warnings located in `Source/` or `Tests/` | 42,010 | 49,364 | +7,354 |
| Distinct warning lines in `Source/` or `Tests/` | 11,357 | 12,227 | +870 |
| Warnings located in JUCE headers | 4 | 4 | 0 |

| Rule family | Before merge | After merge | Change |
| --- | ---: | ---: | ---: |
| `readability-*` | 30,540 | 35,387 | +4,847 |
| `modernize-*` | 10,220 | 12,590 | +2,370 |
| `google-*` | 529 | 532 | +3 |
| `performance-*` | 398 | 494 | +96 |
| `bugprone-*` | 313 | 351 | +38 |
| `clang-analyzer-*` | 14 | 14 | 0 |
| **Total** | **42,014** | **49,368** | **+7,354** |

The merge added seven translation units and changed existing source and test files. The warning increase includes new code and repeated header diagnostics from the larger analysis scope. Distinct warning lines also increased. The unchanged analyzer rules and error count make the two measurements comparable, while changes in code size and line positions must be considered when interpreting warning counts.

### Updated major findings

| Priority | Finding | Before merge | After merge | Current evidence |
| --- | --- | ---: | ---: | --- |
| High | Possible null dereference or out-of-bounds access | 5 | 5 | The test finding remains at `Tests/PresetCatalogTests.cpp:251`. Four occurrences still point into JUCE audio-buffer headers. |
| High | Integer arithmetic and conversion risks | 91 | 111 | Misplaced widening casts increased from 66 to 81, narrowing conversions from 19 to 20, and implicit widening-of-multiplication diagnostics from 6 to 10. |
| High | Swallowed exceptions | 1 | 1 | The empty `catch (...)` remains at `PluginProcessor.cpp:200`. |
| Medium | Easily swapped parameters | 217 | 234 | 87 distinct diagnostic lines now require review, up from 80. |
| Medium | High cognitive complexity | 31 | 41 | `PluginProcessor.cpp:3237` (`loadCatalogProfile`, 46), `AmpCapture.cpp:191` (`analyse`, 42) and `ChainBlocks.cpp:323` (`noteSlotReplaced`, 35) exceed the threshold of 25. |
| Medium | Virtual calls during construction | 8 | 8 | The same eight calls remain, including `PluginEditor.cpp:186` and `CustomTabs.cpp:46`. |
| Low | Style and maintainability debt | 36,091 | 42,857 | Naming (20,250), trailing return types (10,008), literal suffix capitalization (8,223) and magic numbers (4,376) remain the largest groups. Unnecessary value-parameter warnings increased from 6 to 9. |

The updated findings remain candidates for confirmation and remediation under QA-15. Use the after-merge measurement as the current starting point for subsequent work, with the original measurement available for historical comparison.

## Reproduce and compare

Use the Linux CI job and the procedure in [Code quality checks](code-quality.md) with clang-tidy 18, the same rule configuration, the CMake compilation database and the same project scope. Record the commit, tool version, platform, analysis completion status and diagnostic counts in each subsequent report. Changes in enabled rules or the platform should be documented when interpreting count differences.

To count the diagnostics from an extracted `clang-tidy.log` on Windows, run the following PowerShell commands from its directory. They use the same severity patterns as CI.

```powershell
$warnings = @(Select-String -Path clang-tidy.log -Pattern ': warning: ')
$errors = @(Select-String -Path clang-tidy.log -Pattern ': (fatal )?error: ')
"Warnings: $($warnings.Count)"
"Errors: $($errors.Count)"
```

The local Windows attempt with clang-tidy 18.1.8 and the installed MSVC 2026 headers encountered compilation diagnostics during a single-file trial. Both successful Linux CI runs supply the comparable measurements above.

Use the same primary metrics for [QA-16, the final code quality report](https://github.com/QuentinStoll/SpectraDsp/issues/212), alongside the status of the identified issues and the number of translation units analyzed.
