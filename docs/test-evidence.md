# Tech 5 QA evidence

This log supports the [testing policy](testing-strategy.md) and the evidence requested in the Tech 5 mentor guide, printed pages 9–11. The [QA-01 ticket](https://github.com/QuentinStoll/SpectraDsp/issues/197) defines the testing policy. Related tickets track its implementation and the remaining evidence.

## Coverage

The local [QA-08](https://github.com/QuentinStoll/SpectraDsp/issues/204) run on 29 December 2026 used Windows x64 Debug, OpenCppCoverage 0.9.9.0 and the changes based on `857571e` from [PR #258](https://github.com/QuentinStoll/SpectraDsp/pull/258). The instrumented run passed 186 CTest entries, including the full suite with 89,487 checks. It skipped `NamCloneQuality` because the model was missing. [PR #260](https://github.com/QuentinStoll/SpectraDsp/pull/260) supplies a replacement fixture.

The global result passed the 70% gate. The report measured 25 of 78 production `.cpp` files and included headers in the global count. All eight critical files were measured. Two met the [90% per-file target](testing-strategy.md#coverage-targets).

| Scope | Covered lines | Measured lines | Coverage |
| --- | ---: | ---: | ---: |
| Global | 10,483 | 12,738 | 82.29% |
| Critical files combined | 4,469 | 5,892 | 75.84% |
| PluginProcessor.cpp | 2,017 | 2,784 | 72.44% |
| SpectraAmp.cpp | 285 | 336 | 84.82% |
| FxRack.cpp | 528 | 555 | 95.13% |
| AmpCapture.cpp | 317 | 339 | 93.51% |
| ProfileManager.cpp | 328 | 410 | 80.00% |
| PresetManager.cpp | 468 | 542 | 86.34% |
| MarketplaceClient.cpp | 480 | 750 | 64.00% |
| SpectraEngine.cpp | 46 | 176 | 26.13% |

The [Coverage job on PR #229](https://github.com/QuentinStoll/SpectraDsp/actions/runs/47529797101/job/145704297091) on 5 December 2026 confirmed **72.34% line coverage (6,039 of 8,347 measured lines)** at commit `64bf999`, 2.34 percentage points above the 70% floor. The job passed the threshold and reported 76 CTest cases and 95 full-runner cases with zero failures. The [coverage artifact from that run](https://github.com/QuentinStoll/SpectraDsp/actions/runs/47529797101/artifacts/15937008896) contains the file breakdown. The per-file counts and combined coverage for the critical files listed in the [policy](testing-strategy.md#coverage-targets) still need to be recorded for [QA-08](https://github.com/QuentinStoll/SpectraDsp/issues/204).

The [Main run on 5 December 2026](https://github.com/QuentinStoll/SpectraDsp/actions/runs/47530084997) also published a [coverage artifact](https://github.com/QuentinStoll/SpectraDsp/actions/runs/47530084997/artifacts/15937985403). Its [Coverage job](https://github.com/QuentinStoll/SpectraDsp/actions/runs/47530084997/job/145705351042) failed at `ProfilerTests.AudioContract.StagesStayRealtime` while running instrumented tests, before CMake evaluated the line threshold.

## Integration and resilience

Verified on 11 December 2026 using Windows x64, Release, at commit `52b25b4`. The `ProfilerTests` target built and all **8 selected CTest cases passed**. These cases use controlled inputs and a fake Marketplace transport.

| CTest case(s), with the `ProfilerTests.` prefix omitted | Outcome verified |
| --- | --- |
| `Preset.RestoreChain` | Saving a changed chain writes a preset. After changing it again, recall restores the saved level, slot positions, and absent cabinet. |
| `ProfileProcessorIntegration.AppliedProfileAffectsAudio` | Applying a profile through the processor changes the rendered signal. |
| `ProfileManager.RejectInvalidProfileJson`, `AudioProcessor.RejectMissingAssetFiles` | A malformed profile is rejected with a JSON diagnostic and missing amp and IR files are rejected. |
| `AmpCapture.SilentReturn`, `AmpCapture.StandaloneLoopback` | Silence produces no detection. A simulated standalone capture rejects 44.1 kHz, completes at 48 kHz, measures the injected delay, and releases a stopped capture. |
| `Marketplace.Login`, `Marketplace.Library` | Offline and HTTP 503 are reported as transport and availability errors. When Library receives HTTP 401, the client refreshes the session and retries successfully. |

Reproduce the check from the repository root with a configured Windows build at `build` and the `ProfilerTests` target built in Release. The recorded run used the same target in `build/os04-verify`.

```powershell
$qaCases = 'Preset\.RestoreChain|ProfileProcessorIntegration\.AppliedProfileAffectsAudio|ProfileManager\.RejectInvalidProfileJson|AudioProcessor\.RejectMissingAssetFiles|AmpCapture\.SilentReturn|AmpCapture\.StandaloneLoopback|Marketplace\.Login|Marketplace\.Library'
ctest --test-dir build -C Release --output-on-failure -R "^ProfilerTests\.($qaCases)$"
```

Packaged-build checks with a DAW, a real audio device, and a live Marketplace account still need results in the release checklist. The automated checks above support [QA-07](https://github.com/QuentinStoll/SpectraDsp/issues/203) and [QA-12](https://github.com/QuentinStoll/SpectraDsp/issues/208).

## Regression evidence

The guide asks for three regressions caught by tests. For each, save the date, symptoms, failing test and run, and the passing run after the fix. The historical fixes below have targeted regression tests. Collect a failing pre-fix run or reproduce the failure on the old behavior before counting them as observed detections for [QA-09](https://github.com/QuentinStoll/SpectraDsp/issues/205).

| Date and symptom | Regression test | Trace |
| --- | --- | --- |
| 26 September 2026. An expired session broke Library loading. | `ProfilerTests.Marketplace.Library` checks refresh and retry. | [Fix PR #136](https://github.com/QuentinStoll/SpectraDsp/pull/136) |
| 4 October 2026. AIDA-X lost the residual signal and live bypass lagged. | `ProfilerTests.AudioProcessor.AmpModelResidualAndBypass` | [Issue #148](https://github.com/QuentinStoll/SpectraDsp/issues/148), [fix PR #149](https://github.com/QuentinStoll/SpectraDsp/pull/149), [passing run](https://github.com/QuentinStoll/SpectraDsp/actions/runs/37192955518) |
| 22 October 2026. A loaded cabinet IR could be missing from the rendered signal. | `ProfilerTests.AudioProcessor.CabinetIrReachesSignal` | [Fix and test commit](https://github.com/QuentinStoll/SpectraDsp/commit/8d74d35d9e4b7844cd9ba96f672f49f118cdefc3), [passing run](https://github.com/QuentinStoll/SpectraDsp/actions/runs/40118974510) |

All three tests passed on the current Windows x64 Release build on 11 December 2026. This confirms the fixed behavior on that build.

On 5 November 2026, `ProfilerTests.AudioProcessor.ParameterDefaults` detected a mismatch between the processor parameter count and the test expectation in PR #158. The test expectation was updated for the new parameters. This is a demonstrated contract-test failure before merge. [Failed test job](https://github.com/QuentinStoll/SpectraDsp/actions/runs/42009571419/job/127184944634), [passing run](https://github.com/QuentinStoll/SpectraDsp/actions/runs/42011885369).

## CI, review, and code quality

| Guide evidence | Available and outstanding |
| --- | --- |
| CI history and a defective change prevented from merging | The [Actions history](https://github.com/QuentinStoll/SpectraDsp/actions) includes failures before merge. On 24 October 2026, PR #155 corrected a [CMake configuration failure on macOS](https://github.com/QuentinStoll/SpectraDsp/actions/runs/40118351684/job/120944369148) and [passed CI](https://github.com/QuentinStoll/SpectraDsp/actions/runs/40118974510) before merging. The public [Main ruleset](https://github.com/QuentinStoll/SpectraDsp/rules/10912410) requires a PR, an approval, and resolved review threads. It lists no required CI checks. The public [branch metadata](https://api.github.com/repos/QuentinStoll/SpectraDsp/branches/Main) also reports status-check enforcement off. Configure required checks and capture proof of automatic merge blocking under [QA-03](https://github.com/QuentinStoll/SpectraDsp/issues/199). |
| Static analysis and technical debt | The CI workflow defines `clang-format` and a Linux `clang-tidy` step. [Code quality checks](code-quality.md) records the configuration and rule choices for [QA-04](https://github.com/QuentinStoll/SpectraDsp/issues/200). The [QA-05 initial baseline](code-quality-baseline.md) documents three successful analyses on 18 December 2026: before merging Main at `5a0aaad` (42,014 warnings, 80 translation units), after merging at `dd98876` (49,368 warnings, 87 translation units), and after critical fixes at `0d75c22` (49,360 warnings, 87 translation units). All three reported 0 errors. The fixes removed 12 targeted warning occurrences, with a net reduction of eight warnings. Track remediation under [QA-15](https://github.com/QuentinStoll/SpectraDsp/issues/211) and compare the final metrics under [QA-16](https://github.com/QuentinStoll/SpectraDsp/issues/212). |
| Review history and compliance dossier | Three November reviews contain substantive comments from the same reviewer. They cover [pedal capture and formatting in #219](https://github.com/QuentinStoll/SpectraDsp/pull/219#pullrequestreview-6072746770), the [upload token in #220](https://github.com/QuentinStoll/SpectraDsp/pull/220#pullrequestreview-6073986621), and the [signed download token in #221](https://github.com/QuentinStoll/SpectraDsp/pull/221#pullrequestreview-6075881526). Collect at least two more reviews, show participation across team members, and link a review that led to a patch within the assessment period under [QA-14](https://github.com/QuentinStoll/SpectraDsp/issues/210). An earlier [review request and follow-up commit in #110](https://github.com/QuentinStoll/SpectraDsp/pull/110#discussion_r3563924503) show the expected trace. Use this log for [QA-17](https://github.com/QuentinStoll/SpectraDsp/issues/213). |
