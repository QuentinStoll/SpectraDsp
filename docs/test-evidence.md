# Tech 5 QA evidence

This log supports the [testing policy](testing-strategy.md) and the evidence requested in the Tech 5 mentor guide, printed pages 9–11. The [QA-01 ticket](https://github.com/QuentinStoll/SpectraDsp/issues/197) defines the testing policy. Related tickets track its implementation and the remaining evidence.

## Coverage

### Full runner on 2 January 2027

Windows x64 Debug, OpenCppCoverage 0.9.9.0, local changes based on `761c04c`. All 135 registered CTest cases passed. The instrumented `ProfilerTests --quiet` run passed 89,451 checks across 175 cases. The global result includes headers and 27 of the 81 production C++ files. All eight critical files were measured. Five met the 90% per-file target.

| Scope | Covered lines | Measured lines | Coverage |
| --- | ---: | ---: | ---: |
| Global | 10,947 | 12,965 | 84.43% |
| Critical files combined | 4,797 | 5,908 | 81.19% |
| PluginProcessor.cpp | 2,016 | 2,788 | 72.31% |
| SpectraAmp.cpp | 272 | 336 | 80.95% |
| FxRack.cpp | 528 | 555 | 95.14% |
| AmpCapture.cpp | 289 | 339 | 85.25% |
| ProfileManager.cpp | 380 | 410 | 92.68% |
| PresetManager.cpp | 515 | 542 | 95.02% |
| MarketplaceClient.cpp | 629 | 758 | 82.98% |
| SpectraEngine.cpp | 168 | 180 | 93.33% |

The global result passed the 70% gate. Reproduce with `install.bat test --coverage` and inspect `coverage.xml` or `html/index.html` under the build's coverage directory. The local build used embedded MSVC debug information (`/Z7`). The earlier December CI report preceded full-runner instrumentation and used a different revision.

To isolate the effect of the new tests, two targeted runs used the same Debug binary before the last three cases were added. The ten existing Marketplace and engine cases covered 48 of 180 engine lines and 447 of 758 client lines. Adding the runtime, IR capture, unavailable engine, session recovery, amp training and training credits cases raised those counts to 168 and 560 respectively. The full run above also includes the invalid-response, profile recovery and preset lifecycle cases.

### Earlier CI runs

The [Coverage job on PR #229](https://github.com/QuentinStoll/SpectraDsp/actions/runs/47529797101/job/145704297091) on 5 December 2026 confirmed **72.34% line coverage (6,039 of 8,347 measured lines)** at commit `64bf999`, 2.34 percentage points above the 70% floor. The job passed the threshold and reported 76 CTest cases and 95 full-runner cases with zero failures. The [coverage artifact from that run](https://github.com/QuentinStoll/SpectraDsp/actions/runs/47529797101/artifacts/15937008896) contains the file breakdown. The January measurement above includes the critical file breakdown requested by [QA-08](https://github.com/QuentinStoll/SpectraDsp/issues/204).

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

Packaged-build checks with a DAW, a real audio device, and a live Marketplace account still need results in the release checklist. The automated checks above support [QA-07](https://github.com/QuentinStoll/SpectraDsp/issues/203).

### QA-12 resilience scenarios

The [QA-12 checks](https://github.com/QuentinStoll/SpectraDsp/issues/208) reuse the cases above. The malformed profile contains only `{`. The missing-file test checks that both the amp and IR stay unloaded after rejection.

`AmpCapture.UnavailableDevice` starts standalone capture before JUCE supplies a sample rate. The request failed with a 48 kHz hint and left the session idle. After preparation at 48 kHz, the first block advanced capture and stopping released the session. This simulates startup without an audio callback. A physical disconnect during capture requires a separate hardware check.

On 2 January 2027, Windows x64 Release, **all 9 selected cases passed** on `323416e` with the QA-12 test added. Build `ProfilerTests` in a configured build directory and run the selection above with the additional device case.

```powershell
cmake --build build/qa12-build --config Release --target ProfilerTests
$qaCases = 'Preset\.RestoreChain|ProfileProcessorIntegration\.AppliedProfileAffectsAudio|ProfileManager\.RejectInvalidProfileJson|AudioProcessor\.RejectMissingAssetFiles|AmpCapture\.SilentReturn|AmpCapture\.StandaloneLoopback|AmpCapture\.UnavailableDevice|Marketplace\.Login|Marketplace\.Library'
ctest --test-dir build/qa12-build -C Release --output-on-failure -R "^ProfilerTests\.($qaCases)$"
```

The full CTest run passed 120 of 124 cases. `Logging.ConfigAndFileOutput`, `UiSettings.Persistence`, `UiSettings.InvalidJson` and `Diagnostics.LogFollowsSettings` also failed when rerun serially. All four passed separately on the [QA-13 branch](https://github.com/QuentinStoll/SpectraDsp/pull/276) at `3ee9f5b`.

The [QA-11 branch](https://github.com/QuentinStoll/SpectraDsp/pull/264) at `32ecc77` passed four additional checks on the same platform. `ProfileProcessorIntegration.TracksProfileAssetPaths` verified that recalling a corrupt model clears the old amp and reports the failed path. `AudioProcessor.InvalidModelReplacement` verified that direct replacement preserves the active amp. `Preset.MissingCaptures` reported the missing capture title and `Marketplace.Library` passed its session recovery checks.

### Critical component checks on 2 January 2027

Windows x64 Release, local changes based on `761c04c`. All 135 registered CTest cases passed. The full runner passed 90,076 checks across 175 cases in 22 suites. The four settings and logging failures above passed after isolating test settings under the build directory and checking the actual file open result.

| CTest case | Failure reproduced before the fix | Verified after the fix |
| --- | --- | --- |
| `ProfilerTests.SpectraEngine.Unavailable` | Unavailable engine calls left earlier model, IR and sweep outputs in memory. | Failed calls leave empty buffers and zero recording frames. |
| `ProfilerTests.Marketplace.SessionRecovery` | A failed refresh reported an expired session even for a network outage, HTTP 503 or malformed response. A service error could echo a token. A retry after token rotation and HTTP 503 reloaded the old credentials. | The client distinguishes service failures from rejection, uses local error messages and persists the renewed session for the next request. |
| `ProfilerTests.Marketplace.AmpTraining` | An incomplete ready response, missing key or incorrect JSON field type could report success. | The client rejects these responses. The capture panel treats an unexpected response as a terminal error. |

The `SpectraEngine.Runtime` and `SpectraEngine.IrCapture` tests load explicit test modules with a compatible or incompatible ABI. The fixture copies test bytes to exercise loading, buffer ownership and failure handling. The real runtime and an authorized account are required for live asset checks. Marketplace tests use scripted HTTP responses.

The `ProfileManager.ImportRecovery` test checks that malformed imports preserve the selected profile and that a legacy profile still loads. `Preset.Lifecycle` checks identity across duplication, rename, restart and deletion. `Marketplace.InvalidResponses` checks invalid login, library and capture responses and failed downloads.

Run the Release checks from the repository root with a configured Windows build at `build`.

```powershell
cmake --build build --config Release --target ProfilerTests
ctest --test-dir build -C Release --output-on-failure
.\build\Tests\Release\ProfilerTests.exe --quiet
```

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
| Static analysis and technical debt | The CI workflow defines `clang-format` and a Linux `clang-tidy` step. [Code quality checks](code-quality.md) records the configuration and rule choices for [QA-04](https://github.com/QuentinStoll/SpectraDsp/issues/200). The [QA-05 initial baseline](code-quality-baseline.md) documents three successful analyses on 18 December 2026: before merging Main at `5a0aaad` (42,014 warnings, 80 translation units), after merging at `dd98876` (49,368 warnings, 87 translation units), and after critical fixes at `0d75c22` (49,360 warnings, 87 translation units). All three reported 0 errors. The fixes removed 12 targeted warning occurrences, with a net reduction of eight warnings. The [technical debt register](technical-debt.md) records priorities, estimates and deferrals for [QA-15](https://github.com/QuentinStoll/SpectraDsp/issues/211) and links to the final comparison under [QA-16](https://github.com/QuentinStoll/SpectraDsp/issues/212). |
| Review history and compliance dossier | The [QA-14 review record](code-review-evidence.md#tech-5-assessment-period) links the three November reviews, their merge times and the historical correction on PR #121. Confirm reviewer identities and collect the remaining in-period evidence for [QA-14](https://github.com/QuentinStoll/SpectraDsp/issues/210) and [QA-17](https://github.com/QuentinStoll/SpectraDsp/issues/213). |
