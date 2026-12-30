# QA-16 final code quality report

Assessment date: December 30, 2026. [Issue #212](https://github.com/QuentinStoll/SpectraDsp/issues/212).

The latest QA candidate checked here is commit `85f7759a19a796ec8d5ea4587b9e259e7276c835` on `chore/qa11-error-handling`. It includes changes beyond `Main`. The pull request pipeline ran before this evidence was collected. The Linux analysis and report upload both succeeded.

| Evidence | Detail |
|---|---|
| Cloud run | [GitHub Actions run 52785864417](https://github.com/QuentinStoll/SpectraDsp/actions/runs/52785864417), triggered by a pull request |
| Analysis job | [Build (linux-x64)](https://github.com/QuentinStoll/SpectraDsp/actions/runs/52785864417/job/163386681442#step:10:1), December 30, 2026, 16:04:59–16:53:32 UTC |
| Method | The [workflow at the candidate commit](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/.github/workflows/CI.yml) verifies the repository configuration and runs `run-clang-tidy-18` against the build's compilation database for `Source/` and `Tests/`. |
| Output | [clang-tidy-report ZIP](https://github.com/QuentinStoll/SpectraDsp/actions/runs/52785864417/artifacts/18259881119), 2,104,433 bytes. GitHub lists expiration on January 13, 2027 at 16:53 UTC. |
| ZIP SHA-256 from GitHub metadata | `b14f5a9dc3406c14950ba67364cef3f61c4b205c1057e7f37543634b734c4f14` |
| Diagnostic totals | **73,948 warning occurrences, 0 errors** across **101 translation units** (78 in `Source/`, 23 in `Tests/`). The log contains 18,452 distinct warning lines. |
| Archived log | [clang-tidy-85f7759.log.gz](clang-tidy-85f7759.log.gz). SHA-256 of the decompressed log: `bd0afde3f353d8f01247dd01d6cf66a32e5bbe3ddd347d5758747c61d0862607`. |
| Baseline | [December 18 baseline](https://github.com/QuentinStoll/SpectraDsp/blob/f4f9e2a/docs/code-quality-baseline.md) reports 42,014 warning occurrences and zero errors across 80 translation units. |

## Comparison with the baseline

| Measurement | Translation units | Warning occurrences | Errors |
|---|---:|---:|---:|
| December 18 baseline, `5a0aaad` | 80 | 42,014 | 0 |
| December 18 after targeted fixes, `0d75c22` | 87 | 49,360 | 0 |
| December 30 QA candidate, `85f7759` | 101 | 73,948 | 0 |

The QA candidate reports 31,934 more warning occurrences than the initial baseline (+76.0%), with 21 additional translation units. Both runs reported zero errors. The counts include repeated diagnostics across translation units, and the revisions and scope differ. A like-for-like comparison would require measuring the same file set with the same configuration. The largest warning families in the latest log are readability (54,478) and modernization (16,952).

## Resolved findings verified on `85f7759`

The [December 18 baseline report](https://github.com/QuentinStoll/SpectraDsp/blob/f4f9e2a/docs/code-quality-baseline.md#remediation-results-and-remaining-findings) records the original remediation. The [rebased fix commit `68f28e3`](https://github.com/QuentinStoll/SpectraDsp/commit/68f28e36d921c05da4ed9514109a9b2f37285bdf) is an ancestor of `85f7759`. The table checks the current implementation and the December 30 log.

| Baseline finding | Fix verified at the candidate commit | December 30 diagnostic |
|---|---|---|
| Preset recall test could dereference the master parameter after a non-fatal assertion. | The test checks the pointer and returns before using it when null. [Preset recall guard](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/Tests/PresetCatalogTests.cpp#L410-L416) | Zero `clang-analyzer-core.CallAndMessage` occurrences. Two separate preset test paths remain below. |
| The mono gain path raised an undefined binary operator result diagnostic. | The mono branch applies the smoothed gain to each sample in the single channel. [Mono gain processing](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/Source/Src/PluginProcessor.cpp#L1527-L1533) | Zero `clang-analyzer-core.UndefinedBinaryOperatorResult` occurrences. |
| The parallel audio worker swallowed exceptions in an empty catch. | The worker records failure, and the caller clears both channels of the failed branch. [Worker failure flag](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/Source/Src/PluginProcessor.cpp#L205-L212) and [branch fallback](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/Source/Src/PluginProcessor.cpp#L2250-L2262). | Zero `bugprone-empty-catch` occurrences. |

## Remaining findings on `85f7759`

Counts below refer to the archived December 30 log. Occurrences can repeat across translation units, especially for headers. The priorities are recommendations based on the code path and potential impact.

| Priority | Finding and evidence | Follow-up |
|---|---|---|
| High | Two `clang-analyzer-core.NonNullParamChecker` findings in preset tests. The test dereferences `imported` after a non-fatal check at [line 276](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/Tests/PresetCatalogTests.cpp#L271-L279) and `taken` after a similar check at [line 333](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/Tests/PresetCatalogTests.cpp#L329-L334). | Add early returns after the failed checks so the test reports the original failure without dereferencing a null pointer. |
| High for audio paths | Widening casts (90 occurrences, 24 distinct lines), implicit widening of multiplication results (66 occurrences, 17 distinct lines) and narrowing conversions (23 occurrences, 23 distinct lines). Examples include [capture buffer offsets](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/Source/Src/AmpCapture.cpp#L385) and [FX buffer size calculations](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/Source/Src/Fx/FxRack.cpp#L220-L227). | Check accepted input bounds, put the calculation in the intended type where needed and add boundary tests. Prioritize buffer offsets and sizes. |
| Investigate | Four `clang-analyzer-core.NullDereference` occurrences across three locations in JUCE headers, including audio buffer and IIR filter code. These diagnostics identify analyzer paths that still need review on this revision. | Inspect the analyzer traces and confirm caller invariants before classifying each warning or proposing a fix. |
| Medium | 62 functions exceed the cognitive complexity threshold of 25. Examples include [`readBlockPrograms`](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/Source/Src/ChainBlocks.cpp#L917) at 55, [`loadCatalogProfile`](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/Source/Src/PluginProcessor.cpp#L3830) at 47, and [`analyse`](https://github.com/QuentinStoll/SpectraDsp/blob/85f7759a19a796ec8d5ea4587b9e259e7276c835/Source/Src/AmpCapture.cpp#L198) at 44. | Prioritize the preset, model loading and capture paths when touching them. Retain the current integration and regression cases as checks. |

[Issue #211](https://github.com/QuentinStoll/SpectraDsp/issues/211) tracks follow-up on these findings. This report covers the QA candidate identified above. If the assessment uses a different revision, record the change or rerun the analysis on that revision.

The archived log comes from the extracted file supplied by the team. Its timestamp and command are consistent with the Linux analysis shown above. The GitHub metadata provides the ZIP checksum. The checksum for the decompressed log is recorded separately. The archive included here is a lossless gzip copy of the supplied log. The December 18 raw log remains a separate artifact.
