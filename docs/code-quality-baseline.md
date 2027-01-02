# Initial code quality baseline (QA-05)

The December measurement at `0d75c22` (18 December 2026, after critical fixes) records **49,360 warnings, 0 errors and 87 analyzed translation units**. The initial measurement at `5a0aaad` and the post-merge measurement at `dd98876` provide the historical and remediation baselines. See the [January Windows comparison](#windows-analysis-on-2-january-2027) for the later local run.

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

The post-merge measurement provides the starting point for the critical fixes below and subsequent remediation under QA-15.

## Measurement after critical fixes on 18 December 2026

Workflow #318 analyzed commit `0d75c2219f354b1066848495f8a689ced7bad729` on `chore/testing-and-code-quality`, which includes the critical fixes in `631982b`. The same 87 translation units, clang-tidy 18.1.3, configuration and CI analysis command were used.

| Measurement metadata | Value |
| --- | --- |
| Analysis time (UTC) | 2026-12-18, 16:54:46–17:25:18 |
| Environment | GitHub Actions, Ubuntu 24.04 x64, C++20 |
| Analysis tool | clang-tidy 18.1.3 (Ubuntu package `1:18.1.3-1ubuntu1`) |
| Scope | 87 unique C++ translation units (71 in `Source/`, 16 in `Tests/`), covering all tracked `.cpp` files |
| CI analysis step | Passed |
| Full diagnostics | [clang-tidy-report artifact](https://github.com/QuentinStoll/SpectraDsp/actions/runs/50342643630/artifacts/17249942097) |
| CI job | [Build (linux-x64)](https://github.com/QuentinStoll/SpectraDsp/actions/runs/50342643630/job/155299235590) |

The extracted `clang-tidy.log` has SHA-256 `76b1f02766231b13afcccdc7b869fd78bfd9dfa802c9014b545c304e794366a2`. The CI artifact expires on 1 January 2027. A local copy was saved under `build/qa05-analysis/post-fix/ci-report/clang-tidy.log`.

### Comparison with the post-merge measurement

| Metric | Before fixes (`dd98876`) | After fixes (`0d75c22`) | Change |
| --- | ---: | ---: | ---: |
| Translation units | 87 | 87 | 0 |
| Warnings (CI counting method) | 49,368 | 49,360 | -8 |
| Errors, including fatal errors | 0 | 0 | 0 |
| Distinct warning lines | 12,230 | 12,222 | -8 |
| Warnings located in `Source/` or `Tests/` | 49,364 | 49,357 | -7 |
| Distinct warning lines in `Source/` or `Tests/` | 12,227 | 12,220 | -7 |
| Warnings located in JUCE headers | 4 | 3 | -1 |

| Rule family | Before fixes | After fixes | Change |
| --- | ---: | ---: | ---: |
| `readability-*` | 35,387 | 35,388 | +1 |
| `modernize-*` | 12,590 | 12,591 | +1 |
| `google-*` | 532 | 532 | 0 |
| `performance-*` | 494 | 494 | 0 |
| `bugprone-*` | 351 | 343 | -8 |
| `clang-analyzer-*` | 14 | 12 | -2 |
| **Total** | **49,368** | **49,360** | **-8** |

### Remediation results and remaining findings

| Targeted check | Before fixes | After fixes | Outcome |
| --- | ---: | ---: | --- |
| `clang-analyzer-core.CallAndMessage` | 1 | 0 | Added the null guard in `PresetCatalogTests.cpp` after the non-fatal assertion. |
| `clang-analyzer-core.UndefinedBinaryOperatorResult` | 1 | 0 | Applied the smoothed gain directly to the single channel in `PluginProcessor.cpp`, preserving the existing mono gain behaviour. |
| `clang-analyzer-core.NullDereference` | 3 | 3 | Remaining diagnostic occurrences point to JUCE's `juce_AudioSampleBuffer.h`. The reported paths were reviewed and attributed to analyzer false positives in successfully constructed test buffers. |
| `bugprone-empty-catch` | 1 | 0 | The parallel audio worker now reports failure and the caller clears the failed branch output. |
| `bugprone-misplaced-widening-cast` | 81 | 72 | Removed seven capture-buffer indexing warnings and two occurrences of the same rate-adapter capacity warning. |
| `bugprone-implicit-widening-of-multiplication-result` | 10 | 12 | Two occurrences of a new warning point to the fixed, bounded `kRadius * 4` term in `SpectraRateAdapter.h:168`. The variable-sized multiplication now takes place in `std::size_t`. |
| `bugprone-narrowing-conversions` | 20 | 20 | Remaining findings require individual review. |

Twelve occurrences from the targeted checks disappeared. Four new occurrences were reported, comprising the two bounded multiplication diagnostics above and one each for trailing return type and magic numbers. The net reduction is eight warnings. The critical fixes also validate resampling rates and representable buffer capacities, clamp frame counts before integer conversion and disable neural instances when reconfiguration fails.

The 87 local CTest cases passed in Windows x64 Release before publication, including the new assertions for excessive block sizes and invalid sample rates. The complete CI workflow also passed formatting, tests on all three platforms, coverage and all four build jobs. The analysis retains the remaining checked diagnostics for subsequent remediation.

## Windows analysis on 2 January 2027

The local working tree was based on `761c04c` with the uncommitted QA changes, including the test engine fixture. The analysis used clang-tidy 23.1.8, the repository's `.clang-tidy` configuration, MSVC 19.51 and a Windows x64 Release C++20 compilation database generated with CMake and NMake. The configuration check passed. The Windows headers require compiler features unavailable in clang-tidy 18. The Linux CI baseline used clang-tidy 18.1.3.

| Measurement | C++ files | Warning occurrences | Distinct warning lines | Errors |
| --- | ---: | ---: | ---: | ---: |
| Initial Linux CI, `5a0aaad` | 80 | 42,014 | 11,360 | 0 |
| Windows before remediation | 105 | 79,458 | 21,205 | 0 |
| Windows after remediation | 105 | 79,428 | 21,176 | 0 |

The Windows run covered all 81 production and 24 test C++ files, with 133 compilation entries including shared sources built for multiple targets. The initial report covered 65 production and 15 test files. The January count exceeds the initial count by 37,414 occurrences. The tool version, platform, source set and repeated header diagnostics all affect that difference. The two Windows measurements use the same compilation database and show a net reduction of 30 occurrences and 29 distinct lines.

The first pass covered all 105 files. The second pass rechecked the 15 affected files, including both users of `SpectraRateAdapter.h`. The combined report retains the original results for the other 90 files. Local logs are under `build/qa-tidy/` in `before.log` and `combined.log`. Counts use the CI severity patterns above.

| Check | Before | After | Finding |
| --- | ---: | ---: | --- |
| `clang-analyzer-core.NullDereference` | 5 | 4 | The developer crash button now calls `std::abort()`. The installed handlers already support SIGABRT. |
| `clang-analyzer-security.ArrayBound` | 1 | 0 | The pedal now bounds the model index at the trim lookup. The new test compares both out-of-range inputs with the corresponding boundary models. |
| `bugprone-exception-escape` | 3 | 1 | FX lookups use views of static catalog IDs. The preset sharing callback takes ownership of the annotated preset. The remaining warning points to stream output in the test runner. |
| `bugprone-implicit-widening-of-multiplication-result` | 18 | 2 | Audio buffers, resampling, file limits and transfer sizes use the destination width before multiplication. The remaining expressions are bounded by a 16-word block and a fixed 3 MiB limit. |
| `bugprone-misplaced-widening-cast` | 89 | 84 | The DSP and looper now widen indices before offset arithmetic. |
| `bugprone-narrowing-conversions` | 23 | 22 | The effect panel checks the module and parameter pointers and uses the rack's 0.5 threshold. |

The four remaining null-pointer diagnostics originate in JUCE. Three paths start in tests that construct two-channel buffers. JUCE's constructor calls `allocateData()` before use. The fourth path starts in the pedal test, where the IIR filter constructor calls `reset()` to allocate its state. The analyzer traces stop at the null member initializers. These paths appear to be false positives. The dependency headers were left intact.

Windows x64 Release passed all 136 CTest cases and the full runner passed 90,078 checks across 176 cases. The changed UI translation units compiled separately. The diagnostic tests covered report paths and issue URLs. The developer crash button was checked by inspecting the signal handlers without deliberately terminating the application.

The [QA-15 technical debt register](technical-debt.md) records the remaining risks, effort estimates and reasons for deferral.

## Reproduce and compare

Use the Linux CI job and the procedure in [Code quality checks](code-quality.md) with clang-tidy 18, the same rule configuration, the CMake compilation database and the same project scope. Record the commit, tool version, platform, analysis completion status and diagnostic counts in each subsequent report. Changes in enabled rules or the platform should be documented when interpreting count differences.

To count the diagnostics from an extracted `clang-tidy.log` on Windows, run the following PowerShell commands from its directory. They use the same severity patterns as CI.

```powershell
$warnings = @(Select-String -Path clang-tidy.log -Pattern ': warning: ')
$errors = @(Select-String -Path clang-tidy.log -Pattern ': (fatal )?error: ')
"Warnings: $($warnings.Count)"
"Errors: $($errors.Count)"
```

The local Windows attempt with clang-tidy 18.1.8 and the installed MSVC 2026 headers encountered compilation diagnostics during a single-file trial. The three successful Linux CI runs supply the comparable measurements above.

Use the same primary metrics for [QA-16, the final code quality report](https://github.com/QuentinStoll/SpectraDsp/issues/212), alongside the status of the identified issues and the number of translation units analyzed.
