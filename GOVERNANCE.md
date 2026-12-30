# SpectraDSP project governance

This document covers the public SpectraDSP plugin, standalone application, Marketplace client, build tools, tests, and documentation. See the [open-source scope](docs/open-source-scope.md) for the boundary between the public repository and separately operated services. The [project board](https://github.com/users/QuentinStoll/projects/5), [roadmap](ROADMAP.md), and GitHub issues track proposed work.

## Maintainers and contributions

Maintainers make the final merge decision. They may request revisions or decline changes that do not meet the project's direction or quality expectations. Contributors should discuss major features, breaking changes, and architecture decisions in a GitHub issue or an early draft pull request. The [contribution guide](CONTRIBUTING.md) explains how to propose, test, and submit a change.

Pull requests target `Main`. The contribution guide requires approval from at least one founding team member. The [active Main ruleset](https://github.com/QuentinStoll/SpectraDsp/rules/10912410) requires a pull request, at least one approval, approval of the most recent reviewable push by someone other than the person who pushed it, and resolution of review conversations. The CI pipeline runs formatting, tests, coverage, and builds. GitHub currently has no required status checks in the Main ruleset. Follow [#199](https://github.com/QuentinStoll/SpectraDsp/issues/199) for the decision and verification of mandatory checks.

For contributions ready for review, the contribution guide gives an initial response window of one to two weeks, depending on maintainer availability.

## Disagreements

Discuss a technical disagreement in the related issue or pull request. Explain the trade-offs and provide reproducible evidence where possible. Maintainers already hold the final merge decision under the contribution guide. The escalation process for disagreements among maintainers is pending team approval.

For conduct concerns, follow the [code of conduct](CODE_OF_CONDUCT.md). For vulnerability reports, follow the [security policy](SECURITY.md) and its private reporting guidance.

## Releases

A manual run of [CI/CD Pipeline](https://github.com/QuentinStoll/SpectraDsp/actions/workflows/CI.yml) on `Main` can publish a GitHub Release. The [release workflow](.github/workflows/CI.yml) requires successful test and build jobs. Coverage is reported separately and is not a condition for publication in the current workflow. The [roadmap](ROADMAP.md) calls for validating release binaries and documenting compatibility and release notes.

## Decisions for the team to confirm

| Area | Decision pending |
|---|---|
| Maintainer responsibilities | Publish who handles issue triage, contribution reviews, roadmap updates, and release coordination. Name a backup for each ongoing responsibility. |
| Contribution approval | Confirm which CI checks must pass before merge and how to obtain a qualified review when the normal reviewer authored the change. |
| Disagreement resolution | Agree on an escalation path when maintainers disagree. Proposed process: record the options and trade-offs in the issue, ask an uninvolved maintainer to review, then record who made the decision and why. |
| Release approval | Name who authorizes and triggers a release. Confirm the pre-release checks for coverage, release notes, installer launch, and plugin-host compatibility. |
| Publication and handover | Approve and publish this policy through [#193](https://github.com/QuentinStoll/SpectraDsp/issues/193), and record who maintains it after the EIP in [#195](https://github.com/QuentinStoll/SpectraDsp/issues/195). |
