# SpectraDSP project governance

This policy covers the public SpectraDSP plugin, standalone application, Marketplace client, build tooling, tests, and documentation. See the [open-source scope](docs/open-source-scope.md) for the components maintained separately. The [project board](https://github.com/users/QuentinStoll/projects/5), [roadmap](ROADMAP.md), and GitHub issues track project priorities.

## Maintainers and responsibilities

The founding team maintains SpectraDSP: [QuentinStoll](https://github.com/QuentinStoll), [LaurntZhang](https://github.com/LaurntZhang), [RychlewL](https://github.com/RychlewL), and [LeCentenaire](https://github.com/LeCentenaire). These four maintainers are the founding team members referred to in the contribution and approval rules below.

| Role | Responsibilities |
|---|---|
| Repository owner | Maintains repository settings and access, designates maintainers and release coordinators, and resolves disagreements that maintainers cannot settle. |
| Maintainers | Triage issues, review contributions, maintain the roadmap and documentation, and make merge decisions. Assign one maintainer to each active change so contributors know whom to contact. |
| Release coordinator | Confirms readiness, records the release decision, coordinates package verification, and triggers publication or asks a maintainer with the necessary access to do so. |

The repository owner coordinates any responsibility without an assigned maintainer. A maintainer can ask another maintainer to cover their work by recording the handover in the relevant issue or release record. Contributors can propose changes and help with testing, documentation, and reviews through the [contribution guide](CONTRIBUTING.md).

## Contribution approval

Discuss significant features, breaking changes, and architecture decisions in an issue or an early draft pull request. Open the PR against `Main`, link the relevant issue, and describe the validation and any limitations. Allow one to two weeks for an initial response after the PR is ready for review, depending on maintainer availability.

Before merging, a maintainer checks that:

1. At least one founding team member has approved the change. Approval of the latest reviewable push comes from someone other than the person who pushed it, as required by the [Main ruleset](https://github.com/QuentinStoll/SpectraDsp/rules/10912410).
2. Review conversations are resolved and the PR records the relevant test or reproduction results.
3. The PR's formatting, test, coverage, and build jobs have passed. A maintainer records the reason when a job is legitimately skipped. Fix a failing check or rerun it after resolving an infrastructure failure before merging.

The maintainer reviewing the PR makes the merge decision and explains any request for changes or rejection. GitHub enforces the active [Main ruleset](https://github.com/QuentinStoll/SpectraDsp/rules/10912410). Maintainers verify the CI results in the merge checklist while mandatory status checks are being configured and verified under [#199](https://github.com/QuentinStoll/SpectraDsp/issues/199).

## Resolving disagreements

1. Discuss the disagreement in the related issue or PR. Summarize the options, trade-offs, and available evidence.
2. If the participants cannot agree, ask a maintainer who is independent of the change to review the options. Keep the change open while the disagreement is unresolved.
3. If maintainers still disagree, refer the decision to the repository owner. If the owner authored the change or is directly involved in the dispute, ask the other maintainers to decide. If an independent maintainer is unavailable, defer the change.
4. Record the decision, its reason, and any follow-up in the issue or PR.

Use the [code of conduct](CODE_OF_CONDUCT.md) for conduct concerns and the [security policy](SECURITY.md) for private vulnerability reporting.

## Release approval

The release coordinator records the commit, expected version, release notes, and validation results in a release issue before publishing. A second maintainer reviews the record and explicitly approves publication. The release coordinator checks that:

- Formatting, tests, coverage, and builds have passed for the release commit.
- Release notes cover the changes, supported platforms and plugin formats, and any known compatibility limits.
- A maintainer has checked that the candidate installer launches on each platform being released, and that the supported plugin formats load in a compatible host.

After approval, the release coordinator manually runs the [CI/CD Pipeline](https://github.com/QuentinStoll/SpectraDsp/actions/workflows/CI.yml) on `Main`. The [release workflow](.github/workflows/CI.yml) gates publication on successful tests and builds. The coordinator checks the coverage result separately. Verify that the expected assets and source revision are present on the published release, then record its URL and the verification outcome in the release issue.

## Updating this policy

Propose governance changes through a pull request and record their rationale in the linked issue. Use the same approval process as other contributions. Record any change of responsibility in the [post-EIP maintenance plan](https://github.com/QuentinStoll/SpectraDsp/issues/195).
