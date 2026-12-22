# Code review process and evidence (QA-14)

Evidence for [QA-14](https://github.com/QuentinStoll/SpectraDsp/issues/210), verified on 22 December 2026. The review procedure is documented in [CONTRIBUTING.md](../CONTRIBUTING.md#review-and-merge).

## Mandatory peer review

The active [Protect main ruleset](https://github.com/QuentinStoll/SpectraDsp/rules/10912410) targets `Main`, the default branch. GitHub requires a pull request before merging, at least one approval, approval of the most recent reviewable push by someone other than its author, and resolution of review conversations before merging.

## Meaningful pull request reviews

The following historical reviews contain specific feedback on the proposed changes. Each entry links to the original GitHub review or discussion. The ticket requires five meaningful reviews across the team, and these seven distinct pull requests provide evidence of that practice on the project's development and main branches.

| Pull request | Reviewer | Feedback | Date (UTC) |
| --- | --- | --- | --- |
| [#26 — Amp capture and UI](https://github.com/QuentinStoll/SpectraDsp/pull/26#discussion_r2598261646) | LaurntZhang | Requested a consistent underscore convention for class member variables. | 2025-12-08 |
| [#76 — Contribution guidelines](https://github.com/QuentinStoll/SpectraDsp/pull/76#pullrequestreview-4081026672) | LaurntZhang | Identified spelling errors in contributor instructions and requested corrections. | 2026-04-09 |
| [#93 — Documentation and architecture](https://github.com/QuentinStoll/SpectraDsp/pull/93#pullrequestreview-4153954018) | RychlewL | Requested corrections to the location and naming of the commit-lint configuration. | 2026-04-22 |
| [#94 — Plugin UI](https://github.com/QuentinStoll/SpectraDsp/pull/94#issuecomment-4352862554) | QuentinStoll | Reported stereo EQ, profile selection, and mute/reset issues found during testing. | 2026-04-30 |
| [#98 — Neural-network inference](https://github.com/QuentinStoll/SpectraDsp/pull/98#pullrequestreview-4631414725) | LaurntZhang | Requested changes for possible null dereferences, an incomplete function, control regressions, and an audio-thread data race. | 2026-07-05 |
| [#111 — Audio meter](https://github.com/QuentinStoll/SpectraDsp/pull/111#pullrequestreview-4677387839) | LaurntZhang | Requested formatting corrections to `CustomLevelMeter.h`, followed by approval. | 2026-07-11 |
| [#121 — Dev to Main](https://github.com/QuentinStoll/SpectraDsp/pull/121#discussion_r3586346839) | RychlewL | Identified a duplicate assignment in `CloneView.cpp`. | 2026-07-15 |

These reviews demonstrate participation by LaurntZhang, RychlewL, and QuentinStoll, with each reviewing another contributor's changes. GitHub retains the review submissions, line-level feedback, replies, and resolution history. For example, [PR #26](https://github.com/QuentinStoll/SpectraDsp/pull/26#discussion_r2598261646) retains both the request and the author's [confirmation](https://github.com/QuentinStoll/SpectraDsp/pull/26#discussion_r2608689602) in a resolved discussion.

## Change resulting from a review

On 15 July 2026, RychlewL [identified a duplicate assignment](https://github.com/QuentinStoll/SpectraDsp/pull/121#discussion_r3586346839) in `Source/Src/Views/CloneView.cpp` during PR #121. `ampSlot.successMessage = "Amp loaded";` was present twice in the same function.

QuentinStoll removed the second assignment in [commit `023a4d1` — fix(gui): duplicate func call](https://github.com/QuentinStoll/SpectraDsp/commit/023a4d12371a5e41bf52e3d27f5a8582a94c59e0). The review thread was resolved, RychlewL [approved the revised PR](https://github.com/QuentinStoll/SpectraDsp/pull/121#pullrequestreview-4704193970), and the corrective commit is included in [merge commit `c52a51f`](https://github.com/QuentinStoll/SpectraDsp/commit/c52a51f).
