# Code review process and evidence (QA-14)

Evidence for [QA-14](https://github.com/QuentinStoll/SpectraDsp/issues/210). The review procedure is documented in [CONTRIBUTING.md](../CONTRIBUTING.md#review-and-merge).

## Mandatory peer review

The active [Protect main ruleset](https://github.com/QuentinStoll/SpectraDsp/rules/10912410) targets `Main`, the default branch. GitHub requires a pull request before merging, at least one approval, approval of the most recent reviewable push by someone other than its author, and resolution of review conversations before merging.

## Tech 5 assessment period

The GitHub review submissions, inline discussions and PR comments checked for October–December 2026 and early January 2027 yielded three distinct PRs with specific feedback. All three reviews came from `QuentinStl` on 26 November 2026. GitHub lists `QuentinStoll` as the PR author. The times below are UTC.

| Pull request and review | Behavior checked | Review time | Merge time |
| --- | --- | --- | --- |
| [#219 — Pedal capture](https://github.com/QuentinStoll/SpectraDsp/pull/219#pullrequestreview-6072746770) | The clone loads in the pedal slot and the formatting issue is resolved. | 10:46:59 | 11:01:29 |
| [#220 — Capture upload](https://github.com/QuentinStoll/SpectraDsp/pull/220#pullrequestreview-6073986621) | Upload preserves the signed storage token. | 12:17:26 | 12:17:30 |
| [#221 — Clone download](https://github.com/QuentinStoll/SpectraDsp/pull/221#pullrequestreview-6075881526) | Signed downloads preserve the storage token. | 14:32:27 | 14:32:31 |

The [formatting commit on #219](https://github.com/QuentinStoll/SpectraDsp/commit/2a4c0d8e6c59418fb484f3c4c1bbfc51f8fb71c6) predates the first review by 45 seconds. The [second approval](https://github.com/QuentinStoll/SpectraDsp/pull/219#pullrequestreview-6072751223) confirms the fix on the same PR. Neither review records a request that prompted the change.

The approvals on [#155](https://github.com/QuentinStoll/SpectraDsp/pull/155#pullrequestreview-5616418575) and #224–228 have empty bodies. [#229](https://github.com/QuentinStoll/SpectraDsp/pull/229#pullrequestreview-6203584435) adds only “ok”. The [comment on #251](https://github.com/QuentinStoll/SpectraDsp/pull/251#issuecomment-7873082056) is the author's own update. These entries lack substantive peer feedback.

**Remaining evidence.** Confirm that `QuentinStl` and `QuentinStoll` represent different team members before counting the three reviews as peer reviews. If confirmed, collect at least two more distinct PRs with specific feedback from other team members within the assessment period. For one of the five, link the review request, the resulting corrective commit and the subsequent merge.

## Historical pull request reviews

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

## Historical change resulting from a review

On 15 July 2026, RychlewL [identified a duplicate assignment](https://github.com/QuentinStoll/SpectraDsp/pull/121#discussion_r3586346839) in `Source/Src/Views/CloneView.cpp` during PR #121. `ampSlot.successMessage = "Amp loaded";` was present twice in the same function.

QuentinStoll removed the second assignment in [commit `023a4d1` — fix(gui): duplicate func call](https://github.com/QuentinStoll/SpectraDsp/commit/023a4d12371a5e41bf52e3d27f5a8582a94c59e0). The review thread was resolved, RychlewL [approved the revised PR](https://github.com/QuentinStoll/SpectraDsp/pull/121#pullrequestreview-4704193970), and the corrective commit is included in [merge commit `c52a51f`](https://github.com/QuentinStoll/SpectraDsp/commit/c52a51f).
