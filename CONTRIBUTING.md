# Contributing to SpectraDsp

Contributions to code, tests, documentation, and compatibility testing are welcome. Please follow the [code of conduct](CODE_OF_CONDUCT.md). For suspected vulnerabilities, follow the [security policy](SECURITY.md) instead of opening a public bug report.

## Contents

- [Plan your contribution](#plan-your-contribution)
- [Contribution scope](#contribution-scope)
- [Open an issue](#open-an-issue)
- [Set up the project](#set-up-the-project)
- [Create a branch](#create-a-branch)
- [Make and validate changes](#make-and-validate-changes)
- [Write commit messages](#write-commit-messages)
- [Submit a pull request](#submit-a-pull-request)
- [Review and merge](#review-and-merge)
- [Publish a release](#publish-a-release)

## Plan your contribution

Check existing issues and pull requests to avoid duplicate work. The [project board](https://github.com/users/QuentinStoll/projects/5) tracks ongoing priorities; new proposals are welcome too.

Discuss significant features, breaking changes, and architectural decisions in an issue or an early draft pull request. Keep each contribution focused so it is practical to review and test.

## Contribution scope

We welcome bug fixes, small features, and improvements to the plugin, standalone application, public Marketplace client, build tooling, tests, and documentation. Reproducible compatibility reports for audio devices, operating systems, and plugin hosts are also welcome.

The production Marketplace backend, deployed training service, and separate profile decryption library are private components outside the scope of this repository. For issues that affect the public client, describe the behavior you can observe and include sanitized logs when useful. Use the [security policy](SECURITY.md) for private vulnerability reports.

## Open an issue

Use the forms under [Issues](https://github.com/QuentinStoll/SpectraDsp/issues/new/choose). Each issue gets a type badge and one area badge.

| Type | Use it for |
| --- | --- |
| Bug | A behavior that is wrong and can be reproduced |
| Feature | A new capability or a change to how the plugin behaves |
| Task | Implementation, documentation, or maintenance with a clear end |
| Question | A question about install, usage, or contributing |

| Area badge | Use it for |
| --- | --- |
| `audio` | Processing, capture, models, and impulse responses |
| `interface` | The plugin window and controls |
| `documentation` | README, changelog, and other docs |
| `build` | Build, tests, and CI |
| `security` | Private reporting, file loading, and trust boundaries |

The area dropdown on the form sets that badge. Do not also add `bug` or `enhancement` on top of the type badge.

A bug report needs the environment, the steps, and both the expected and actual result. A feature or task needs the outcome and how to tell that it is done.

## Set up the project

Install the [prerequisites](README.md#prerequisites), follow the [build steps for your operating system](README.md#build-from-source), and use the [launch instructions](README.md#launch) to try the standalone app or plugin.

### Repository structure

| Directory | Contents |
| --- | --- |
| `Source/Include/` | Headers, shared interfaces, and styling |
| `Source/Src/` | Audio processor, editor, views, and UI modules |
| `Source/Assets/` | Images and other interface assets |
| `Tests/` | Automated tests and test support |
| `cmake/` | Dependencies, build presets, and compiler configuration |
| `packaging/` | Windows, macOS, and Linux installer scripts used by CI |
| `.github/` | Workflows and contribution templates |

## Create a branch

Start from an up-to-date `Main`, the default branch, and do the work on a short-lived branch. If you work from a fork, sync its `Main` with the upstream repository first.

```sh
git switch Main
git pull
git switch -c feature/profile-export
```

| Prefix | Purpose |
| --- | --- |
| `feature/` | New features or significant improvements |
| `fix/` | Bug fixes |
| `docs/` | Documentation, research notes, or architecture decisions |
| `chore/` | Maintenance, configuration, or dependency updates |

After the prefix, use only lowercase letters, digits, hyphens, underscores, or dots. Do not use spaces, uppercase letters, accented characters, or other special characters.

The pull request title still uses [Conventional Commits](#write-commit-messages) (`feat:`, `fix:`, `docs:`, `chore:`, `refactor:`). The branch prefix `feature/` and the title prefix `feat:` are the same kind of change.

Target `Main` for standalone pull requests. For a stack, target the branch of the preceding pull request. The [branch-name workflow](.github/workflows/check-branch.yml) follows the open pull requests in this repository to `Main` or `main`. Each intermediate branch must have exactly one open parent pull request. After a parent merges, retarget its child to the parent's base if GitHub has not already done so. The check also accepts legacy `feat/` and `poc/` prefixes. Use `feature/` for new feature work.

## Make and validate changes

Follow the [C++ quality checks](docs/code-quality.md) for formatting, linting, static analysis, and type checking.

Add or update tests for meaningful behavior changes. Update documentation whenever installation or observable behavior changes, and add examples where they help explain a feature.

Use the [testing strategy](docs/testing-strategy.md) to choose tests for critical workflows, review coverage, and follow the test suite conventions.

### Automated tests

Follow the [automated test instructions in the README](README.md#tests).

### Build and manual checks

Verify that affected application and plugin targets still build. Manually check affected model loading, cabinet loading, capture, UI, and performance behavior. Record the commands, results, and steps needed to reproduce your checks, including relevant platform, host, audio-device, sample-rate, and buffer-size details.

For documentation-only changes, verify links, examples, and claims against the repository. Explain any build or audio checks you did not run and why.

By submitting your original work, you license it under the project's [GPLv3-or-later notice](LICENCE.md) with the [GPLv3 section 7 linking permission](LICENSE). Confirm that you hold the necessary rights or have authorization from the rights holder. For third-party code or assets, identify the upstream source and license in the PR and preserve the required notices.

## Write commit messages

Use Conventional Commits with the format `type(scope): description`. The scope is optional and identifies an affected area such as `dsp`, `ui`, or `build`.

| Type | Purpose |
| --- | --- |
| `feat` | New functionality |
| `fix` | Bug fixes |
| `docs` | Documentation changes |
| `style` | Formatting without behavior changes |
| `refactor` | Code restructuring without a feature or bug fix |
| `perf` | Performance improvements |
| `test` | New or corrected tests |
| `chore` | Build, dependency, or CI maintenance |

Use a lowercase type and a space after the colon. Write a concise imperative description without a final period, keeping it under 50 characters where practical.

```text
feat(ui): add profile export controls
fix(dsp): correct noise gate bypass
docs: clarify Windows installation
```

## Submit a pull request

1. Push your branch to your fork or the repository you have access to.
2. Open a pull request against `Main` in the upstream repository.
3. Use the [pull request template](.github/PULL_REQUEST_TEMPLATE.md) to describe the change and its validation.
4. For work in progress, select **Create draft pull request** from the creation dropdown.
5. Address feedback, then mark the PR **Ready for review** when complete.

### PR title

Use the format `type(scope): description`, with one of the types accepted by CI: **`feat`, `fix`, `docs`, `chore`, or `refactor`**. For example: `docs: clarify Windows setup`.

The [PR-title workflow](.github/workflows/check-commits.yml) checks the PR title, despite its commit-check filename. It does not validate individual commit messages. The broader list above applies to commit messages; PR titles use this narrower list.

### Description and AI-assisted contributions

The PR description must be **human-written**. Explain what changed, why it was needed, and how reviewers can reproduce your validation. State which checks passed and disclose checks that were not run.

AI-assisted contributions are welcome only when a qualified human reviewer verifies, tests, and understands the code. The person submitting the PR must be able to explain its correctness and maintainability.

## Review and merge

Allow one to two weeks for an initial response to an issue or a pull request marked ready for review, depending on maintainer availability.

Every pull request targeting `Main` requires approval from at least one founder-team member other than its author before it can be merged. The [Protect main ruleset](https://github.com/QuentinStoll/SpectraDsp/rules/10912410) enforces peer approval in GitHub.

1. Request a review from a team member familiar with the affected area. Rotate reviewers across the team based on expertise and availability.
2. Review the diff for correctness, regressions, maintainability, and relevant tests. Leave specific feedback in GitHub and request changes when necessary.
3. Address feedback in the pull request, reply to review comments, and request another review when changes are ready. Keep discussions in the pull request and resolve outstanding review conversations before merging.
4. Obtain approval of the latest reviewable push from another team member before merging.

See the [code review evidence](docs/code-review-evidence.md) for examples of completed reviews and changes resulting from feedback. Maintainers may request revisions or decline changes that do not fit the project's direction or quality expectations.

Missing information may result in a PR being closed. The final decision to merge rests with the maintainers.

## Publish a release

Branch pushes (except `gh-pages`) and pull requests trigger CI. A working branch push skips validation only when a pull request run for the same commit is pending, running or successful. Otherwise the push runs formatting, tests, coverage, plugin builds and Linux clang-tidy analysis. Pushes to `Main` always run the full pipeline. View the logs and downloadable reports in the [Actions history](https://github.com/QuentinStoll/SpectraDsp/actions).

To publish, run **CI/CD Pipeline** manually from the Actions tab, with the branch set to `Main`. The workflow then creates a GitHub Release with one installer per OS (`Spectra-windows-x64.exe`, `Spectra-windows-arm64.exe`, `Spectra-macos-arm64.pkg`, `Spectra-linux-x64.run`) plus the portable zip/tar archives. spectradsp.com fetches those installer names from the latest release. Running the same workflow on a feature branch repeats the checks and does not publish. The macOS package is not notarized.
