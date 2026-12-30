# Contributing to SpectraDsp

Contributions to code, tests, documentation, and compatibility testing are welcome. Please follow the [code of conduct](CODE_OF_CONDUCT.md). For suspected vulnerabilities, follow the [security policy](SECURITY.md) instead of opening a public bug report.

## Contents

- [Plan your contribution](#plan-your-contribution)
- [Contribution scope](#contribution-scope)
- [Open an issue](#open-an-issue)
- [Set up the project](#set-up-the-project)
- [Quickstart](#quickstart)
- [Create a branch](#create-a-branch)
- [Make and validate changes](#make-and-validate-changes)
- [Write commit messages](#write-commit-messages)
- [Submit a pull request](#submit-a-pull-request)
- [Review and merge](#review-and-merge)
- [Publish a release](#publish-a-release)

## Plan your contribution

Check existing issues and pull requests to avoid duplicate work. The [project board](https://github.com/users/QuentinStoll/projects/5) tracks ongoing priorities; new proposals are welcome too.

For a first contribution, browse the [good first issues](https://github.com/QuentinStoll/SpectraDsp/issues?q=is%3Aissue+is%3Aopen+label%3A%22good+first+issue%22). Check the setup and acceptance criteria before you start. If you get stuck, ask the maintainers in a comment on the issue. Include your OS, the command you ran and the first relevant error.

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

Install Git, CMake 3.24 or later and a C++20 compiler. The first configure step needs access to GitHub and GitLab to download JUCE 8.0.12 and the other [dependencies](cmake/dependencies.cmake).

- **Windows** — Use Developer PowerShell with Visual Studio 2022 or 2026, the Desktop development with C++ workload and a Windows SDK. Visual Studio 2026 requires CMake 4.2 or later.
- **macOS** — Install Xcode or the Xcode Command Line Tools.
- **Linux** — Use GCC or Clang with C++20 support. On Debian or Ubuntu, install the [full package list](README.md#prerequisites) before configuring. It includes `libasound2-dev` (ALSA), `libjack-jackd2-dev` (JACK), `libx11-dev` (X11), `libfreetype6-dev` (FreeType) and `libwebkit2gtk-4.1-dev` (WebKitGTK).

If JUCE fails to configure on Linux with a missing X11 or FreeType header, check those development packages first. For example, on Debian or Ubuntu run `sudo apt-get install libx11-dev libfreetype6-dev` and rerun the configure command below.

### Quickstart

From the root of your checkout, build the test runner and send a generated impulse through the processor. You can do this without a guitar, audio interface or DAW.

```sh
cmake -S . -B build -DPRESET_NAME=default -DPROFILER_BUILD_TESTS=ON
cmake --build build --config Release --target ProfilerTests
ctest --test-dir build -C Release --output-on-failure --no-tests=error -R '^ProfilerTests\.AudioContract\.DryLatencyIsZero$'
```

The last command runs one test. Look for this summary.

```text
100% tests passed out of 1
```

In [testDryLatency](Tests/AudioContractTests.cpp), the processor runs at 48 kHz with two channels and blocks of 256 samples per channel. With effects disabled, the test sends a single sample at amplitude 0.8 followed by silence on both channels. It checks for zero reported latency, finite output and a first sample on channel 0 within 0.08 of the input.

For a local exercise, lower the impulse on both channels to 0.4 and update the expected amplitude. Add the same tolerance check for channel 1, then rebuild `ProfilerTests` and rerun the test. For a first contribution, try [the invalid audio file tests](https://github.com/QuentinStoll/SpectraDsp/issues/215).

To run all registered audio processor cases, use the command below. Report the filter and test count in your PR. A single passing case or an isolated JUCE file check covers only that check.

```sh
ctest --test-dir build -C Release --output-on-failure --no-tests=error -R '^ProfilerTests\.AudioProcessor\.'
```

To try the standalone app, build it with `cmake --build build --config Release --target Profiler_Standalone` and follow the [launch instructions](README.md#launch). For other formats and configurations, see the [build guide](README.md#build-from-source) and [project presets](cmake/presets_config.json).

### Repository structure

The [architecture overview](README.md#architecture) and the [wiki diagrams](https://github.com/QuentinStoll/SpectraDsp/wiki/Diagrams) show how audio moves through the app and plugin. Start with [PluginProcessor.cpp](Source/Src/PluginProcessor.cpp) for DSP and IR loading, [SignalChainLayout.h](Source/Include/SignalChainLayout.h) for routing, and [PluginEditor.cpp](Source/Src/PluginEditor.cpp) for the UI.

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

Start from an up-to-date `Main`, the default branch, and do the work on a short-lived branch.

### Work from a fork

If you lack write access, select **Fork** on [SpectraDsp](https://github.com/QuentinStoll/SpectraDsp). Replace `YOUR_USERNAME` with your GitHub username. The clone sets `origin` to your fork. Add the original repository as `upstream` once.

```sh
git clone https://github.com/YOUR_USERNAME/SpectraDsp.git
cd SpectraDsp
git remote add upstream https://github.com/QuentinStoll/SpectraDsp.git
```

For each change, fetch the latest `Main` from the original repository and create a branch from it.

```sh
git fetch upstream
git switch -c feature/profile-export upstream/Main
```

After committing, run `git push -u origin feature/profile-export`. Open a pull request from your fork's branch against `QuentinStoll/SpectraDsp:Main`.

### Work directly in the repository

If you have write access and cloned the original repository, update your local `Main` first.

```sh
git switch Main
git pull --ff-only origin Main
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

The [branch-name workflow](.github/workflows/check-branch.yml) accepts `Main` and `main` as base branch names. Target `Main` in this repository. The check also accepts legacy `feat/` and `poc/` branch prefixes. Use `feature/` for new feature work.

## Make and validate changes

Follow the existing C++ style and the [.clang-format](.clang-format) configuration. CI checks C/C++ files under `Source` and `Tests` with `clang-format --dry-run --Werror`.

Add or update tests for meaningful behavior changes. Update documentation whenever installation or observable behavior changes, and add examples where they help explain a feature.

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

For an example of a merged documentation change, see [PR #228](https://github.com/QuentinStoll/SpectraDsp/pull/228). It links the setup issue and describes the changes and verification steps.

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

At least one founder-team member must approve the change before it can be merged. Maintainers may request revisions or decline changes that do not fit the project's direction or quality expectations.

Missing information may result in a PR being closed. The final decision to merge rests with the maintainers.

## Publish a release

The pull request runs formatting checks, tests, coverage, and the plugin builds.

To publish, run **CI/CD Pipeline** manually from the Actions tab, with the branch set to `Main`. The workflow then creates a GitHub Release with one installer per OS (`Spectra-windows-x64.exe`, `Spectra-windows-arm64.exe`, `Spectra-macos-arm64.pkg`, `Spectra-linux-x64.run`) plus the portable zip/tar archives. spectradsp.com fetches those installer names from the latest release. Running the same workflow on a feature branch repeats the checks and does not publish. The macOS package is not notarized.
