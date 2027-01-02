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

### Automated detections for [QA-09](https://github.com/QuentinStoll/SpectraDsp/issues/205)

[PR #258](https://github.com/QuentinStoll/SpectraDsp/pull/258) reports two defects found by new tests on 28 December 2026. The QA-09 assignee confirmed that an automated test also exposed the pedal capture defect during development. For the noise gate, feedback first flagged the unexpected behavior and automated tests confirmed the regression during development.

On 30 December 2026 (Windows x64, Release), each test ran against the earlier behavior and again at `857571e`. The [Windows CI job](https://github.com/QuentinStoll/SpectraDsp/actions/runs/52368557076/job/161978695221) also passed the three capture and resampling cases on 28 December. The before results come from local runs of `ProfilerTests --case` with the test code held fixed.

| Detection and affected functionality | CTest case | Before the fix | Implemented fix and passing result |
| --- | --- | --- | --- |
| 28 December 2026. A missing second calibration click left an invalid latency in the capture diagnostics. | `ProfilerTests.AmpCapture.MissingClick` | At `9d04c90`, the first click arrived at 300 samples. Check 3 expected `-1` for the absent click and received `-1001`. 3 of 4 checks passed. | [`cd39507`](https://github.com/QuentinStoll/SpectraDsp/commit/cd395078fa4fcb0c41956feb08fcf6dd4d19cd58) maps every negative onset to `-1`. All 4 checks passed, including rejection of the incomplete capture. |
| 28 December 2026. Resampling between the host and the model could leave the output short and change the impulse response with block size. | `ProfilerTests.RateAdapter.Impulse` | At `9d04c90`, a 32 kHz host and a 48 kHz model produced 35 underruns with one-sample blocks. The test expected zero and identical output for blocks of 1 and 128 samples. 28 of 40 checks passed across five rates. | [`cd39507`](https://github.com/QuentinStoll/SpectraDsp/commit/cd395078fa4fcb0c41956feb08fcf6dd4d19cd58) replaced the warm-up loop with an initial buffer of silence sized for both filters and fractional rounding. All 40 checks passed. |
| Detected by 15 December 2026. [PR #245](https://github.com/QuentinStoll/SpectraDsp/pull/245) documented that pedal hiss masked the calibration clicks, preventing latency measurement. The exact date of the first failing run is unknown. | `ProfilerTests.AmpCapture.NoisyPedal` | At `36b96d5`, detection failed and both clicks returned `-1001` instead of 777 samples within a tolerance of 8. Only the hiss-only rejection passed (1 of 4 checks). | [`c4b17bb`](https://github.com/QuentinStoll/SpectraDsp/commit/c4b17bbac3f6a63069f2bf0a293a693353577c5e) added a 1 ms energy check when peak detection fails. All 4 checks passed, including both click positions and rejection of hiss alone. |
| [PR #223](https://github.com/QuentinStoll/SpectraDsp/pull/223) addressed excessive noise gate attenuation on 27 November 2026. The fixed gate shortened sustained notes and softened the pick attack. The exact date of the initial test confirmation is unknown. | `ProfilerTests.AudioProcessor.NoiseGateDepthAndDecay` | In the 30 December replay, restoring the fixed settings from `36181fd` in `857571e` produced 0.000000 RMS for a quiet 440 Hz tone at both 2:1 and 10:1. Checks 127 and 128 failed because the shallow setting should pass some signal and the deep setting should attenuate it further. 253 of 255 checks passed. | [`b7576e7`](https://github.com/QuentinStoll/SpectraDsp/commit/b7576e7f27126af6559ebecfc9c0215c6e48b65c) made depth and decay adjustable, with defaults of 3:1 and 250 ms, and reduced attack from 5 to 1 ms. The [27 November Windows job](https://github.com/QuentinStoll/SpectraDsp/actions/runs/46016232813/job/140564081060) passed the case. All 255 checks passed locally. |

To reproduce the failures, use a temporary copy of `857571e` and rebuild `ProfilerTests` in Release after each substitution. Keep the tests from `857571e`.

- For `MissingClick` and `Impulse`, use `Source/Src/AmpCapture.cpp` and `Source/Include/SpectraRateAdapter.h` from `9d04c90`.
- For `NoisyPedal`, restore the rate adapter from `857571e` and use `Source/Src/AmpCapture.cpp` from `36b96d5`.
- For `NoiseGateDepthAndDecay`, start from `857571e`. In `Source/Src/PluginProcessor.cpp`, restore the gate settings from `36181fd` in `prepareToPlay` (5 ms attack, 100 ms release and 10:1 ratio). Remove the two per-block updates to release and ratio in `processMain`. Keep the parameter definitions so the test can exercise both settings.
- For the passing run, restore the changed files from `857571e`. Run the relevant cases after each build.

```powershell
ctest --test-dir build -C Release --output-on-failure -R '^ProfilerTests\.(AmpCapture\.(MissingClick|NoisyPedal)|RateAdapter\.Impulse|AudioProcessor\.NoiseGateDepthAndDecay)$'
```

### Other historical fixes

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
