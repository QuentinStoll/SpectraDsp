# SpectraDSP contribution outreach

[Issue #191](https://github.com/QuentinStoll/SpectraDsp/issues/191) calls for at least five personalized invitations and one follow-up.

## Publication tracker

Enter dates as YYYY-MM-DD. For Reddit, use the current pinned thread and save the permalink to your own comment. Update the linked message to match the published text. A dash means pending. Record zero only after checking the post. After the author completed the age check on 2026-12-28, all three Reddit comments were visible in the signed-in account. The links and view counts below come from that account. The author checked the three original comments while signed out on 2026-12-28 and reported that Reddit displayed them as removed. The r/opensource row now tracks the replacement comment. The author confirmed that moderators approved the replacement r/opensource comment and the r/cpp and r/AudioProgramming comments on 2026-12-28. The dates below record when the comments were submitted and approved.

| Community and venue | Target audience | Message | Published | Post permalink | Last checked | Reactions | Replies | Outcomes and next steps |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| [DEV Community](https://dev.to/t/contributorswanted) · #contributorswanted | Developers, testers and documentation writers | [Join SpectraDSP](#dev-community) | 2026-12-28 | [DEV article](https://dev.to/laurntzhang/help-make-the-first-spectradsp-build-easier-for-new-contributors-1n55) | 2026-12-28 | 0 reactions | 0 | Awaiting feedback |
| [r/opensource](https://www.reddit.com/r/opensource/) · Monthly Contributors Wanted | Open-source contributors across disciplines | [Open invitation](#ropensource) | 2026-12-28 | [Comment](https://www.reddit.com/r/opensource/comments/1xs6ok0/comment/19uta4nlefyg0/) | 2026-12-28 | Score 1 | — | Replacement comment approved by moderators (author confirmation). 7 views. |
| [r/AudioProgramming](https://www.reddit.com/r/AudioProgramming/) · Weekly Self-Promo Thread | Audio and DSP developers | [Audio development](#raudioprogramming) | 2026-12-28 | [Comment](https://www.reddit.com/r/AudioProgramming/comments/1yknoj9/comment/19ut7zt9vvjcz/) | 2026-12-28 | Score 1 | — | Approved by moderators (author confirmation). 4 views at the previous check. |
| [r/cpp](https://www.reddit.com/r/cpp/) · Monthly C++ Show and Tell | C++ developers and build engineers | [C++ development](#rcpp) | 2026-12-28 | [Comment](https://www.reddit.com/r/cpp/comments/1ya8fj4/comment/19ut81qjqhs5f/) | 2026-12-28 | Score 1 | — | Approved after manual review (author confirmation). 6 views. |
| [GitHub Community](https://github.com/orgs/community/discussions/categories/programming-help) · Programming Help | Open-source developers and prospective contributors | [Contributor onboarding feedback](#github-community) | 2026-12-28 | [Discussion #216665](https://github.com/orgs/community/discussions/216665) | 2026-12-30 | 1 upvote | 11 | [Eleven responses on onboarding](#github-community-feedback). Excludes the automated acknowledgment and the author's replies. |

Use the platform’s visible reaction count or score and note which measure you recorded. Count replies from other people. Summarize feedback and link any resulting issues or pull requests under Outcomes and next steps.

### GitHub Community feedback

On 2026-12-28, [keremuysal](https://github.com/orgs/community/discussions/216665#discussioncomment-20840357) suggested four ways to help new contributors get started.

- **Build setup** — Provide standard CMake presets and make OS-specific dependencies easy to find. The project already has [custom presets](../cmake/presets_config.json) and [prerequisites](../README.md#prerequisites). Consider linking these from the start of the contribution guide.
- **Architecture** — Make it easier to locate DSP, signal routing, IR loading and UI code. The [architecture overview](../README.md#architecture) provides a starting point for a diagram.
- **First contributions** — Highlight small tasks with acceptance criteria and relevant files. Three open issues already use the good first issue label. [Build troubleshooting](https://github.com/QuentinStoll/SpectraDsp/issues/214) · [Invalid audio file tests](https://github.com/QuentinStoll/SpectraDsp/issues/215) · [Audio device errors](https://github.com/QuentinStoll/SpectraDsp/issues/216)
- **Local testing** — Point newcomers to the [standalone launch instructions](../README.md#launch) and [audio tests](../README.md#tests) they can run without a DAW.

On 2026-12-28, the author [replied to keremuysal](https://github.com/orgs/community/discussions/216665#discussioncomment-20841015) about 25 minutes after the original call and 17 minutes after the feedback. The reply invited the contributor to choose a first issue and identify missing information. It is recorded as engagement. The later follow-up is still planned.

Two more responses arrived on 2026-12-28.

- [tanmoy-bot](https://github.com/orgs/community/discussions/216665#discussioncomment-20842099) suggested a beginner guide with installation steps, dependencies and a minimal working example, plus clearly labeled first issues and timely reviews.
- [rafa-houssam](https://github.com/orgs/community/discussions/216665#discussioncomment-20842159) identified [issue #214](https://github.com/QuentinStoll/SpectraDsp/issues/214) as a potential first contribution. They asked for version requirements, common build errors by OS and steps to reproduce failures and verify fixes. They also suggested screenshots or example error messages and expressed interest in documentation, testing, C++ and the audio pipeline.

The author replied to both comments on 2026-12-28.

- [Reply to tanmoy-bot](https://github.com/orgs/community/discussions/216665#discussioncomment-20842741) — Asked whether a standalone app example using a cabinet impulse response or a single audio test would be more useful to a newcomer.
- [Reply to rafa-houssam](https://github.com/orgs/community/discussions/216665#discussioncomment-20842745) — Linked the prerequisites, architecture overview and audio tests. Explained how to reproduce and verify two build failures for #214, asked which OS they use and invited them to discuss the scope on the issue.

On 2026-12-28, [keremuysal followed up](https://github.com/orgs/community/discussions/216665#discussioncomment-20843177) and chose [#215](https://github.com/QuentinStoll/SpectraDsp/issues/215) as a potential first issue. They valued its clear acceptance criteria and the ability to run tests without audio hardware or a DAW. They suggested adding the exact build and CTest commands and a note on temporary file cleanup to the issue, then collecting those instructions in a quickstart section in the contribution guide.

On 2026-12-28, the author [replied to keremuysal](https://github.com/orgs/community/discussions/216665#discussioncomment-20845977) with the Windows build and CTest commands for the existing missing-file test, a reference to temporary directory cleanup in [StageControlTests.cpp](../Tests/StageControlTests.cpp), and an invitation to discuss taking on #215 in the issue tracker.

Two more responses arrived on 2026-12-28.

- [keremuysal](https://github.com/orgs/community/discussions/216665#discussioncomment-20846724) confirmed that the CTest commands and temporary-file example would help new contributors. They recommended adding the commands to #215 and a quickstart section to the contribution guide. They are unavailable to take on #215 for now.
- [ArmanAZ44](https://github.com/orgs/community/discussions/216665#discussioncomment-20847601) identified a barrier to starting [#216](https://github.com/QuentinStoll/SpectraDsp/issues/216). Verifying the Windows standalone app requires access to Windows and a way to make an audio device unavailable. They suggested stating those prerequisites up front or separating the message wording from Windows verification. They also recommended documenting how to fork, clone, add the upstream remote, create a branch, push to the fork and open a PR against Main.

The author replied to both comments on 2026-12-28.

- [Reply to keremuysal](https://github.com/orgs/community/discussions/216665#discussioncomment-20847859) — Thanked them for identifying where new contributors could get stuck and agreed that #215 would benefit from the test commands and a cleanup example.
- [Reply to ArmanAZ44](https://github.com/orgs/community/discussions/216665#discussioncomment-20847875) — Acknowledged the need to highlight the Windows and audio device requirements in #216, suggested sharing verification with another contributor and agreed that the guide should explain how to contribute from a fork.

### Feedback on December 29 and 30

- [triple6xseven](https://github.com/orgs/community/discussions/216665#discussioncomment-20866986) preferred a single audio test with the exact command and passing output, followed by an optional standalone example.
- [AbuSufian777](https://github.com/orgs/community/discussions/216665#discussioncomment-20868364) suggested explaining the generated signal, buffer layout and expected result, then letting newcomers change the input and add an assertion.
- [trydavidqix](https://github.com/orgs/community/discussions/216665#discussioncomment-20875817) reported three passing isolated JUCE checks. Missing X11 and FreeType development packages prevented a full Linux processor test run.
- [07essi](https://github.com/orgs/community/discussions/216665#discussioncomment-20889059) preferred #215 for its clear scope and lack of hardware requirements. They suggested making prerequisites, test commands, fixture cleanup, Linux dependencies and the fork workflow easier to find.
- [kieuthuydang](https://github.com/orgs/community/discussions/216665#discussioncomment-20892002) suggested adding setup, a time estimate and a contact for questions to each first issue, with a checklist and a merged PR example. They also asked where newcomers tend to stop.

The [Quickstart](../CONTRIBUTING.md#quickstart) now walks through a dry impulse test and a local exercise. The guide also links to a merged PR and identifies the Linux packages needed for JUCE.

On 2026-12-30, the author replied to four contributors with details of the [documentation changes](https://github.com/QuentinStoll/SpectraDsp/commit/df7001d81936a229b23fad8c31aa2e1594c11088).

- [Reply to kieuthuydang](https://github.com/orgs/community/discussions/216665#discussioncomment-20912675) — Highlighted the setup requirements, first-session estimates and help instructions in #214–#216, plus the merged PR example. The team has too little information to identify where newcomers tend to stop.
- [Reply to 07essi](https://github.com/orgs/community/discussions/216665#discussioncomment-20912678) — Pointed to the hardware requirements, CTest output and temporary folder example in #215. Asked whether the audio exercise makes it easier to start the issue.
- [Reply to trydavidqix](https://github.com/orgs/community/discussions/216665#discussioncomment-20912683) — Shared the Linux dependency notes and clarified how to report processor test results. Asked for the distribution and first CMake error to help with #214.
- [Reply to AbuSufian777](https://github.com/orgs/community/discussions/216665#discussioncomment-20912685) — Described the impulse test and the exercise on amplitude and channel 1. Confirmed that the original test passed on Windows.

## Follow-up

Plan a reply on the original DEV article about seven days after publication. Adjust the timing to the discussion. Record the actual date and permalink, then add the exact reply below the table.

| Original call | Target audience | Planned date | Published | Reply permalink | Last checked | Reactions | Replies | Outcomes and next steps |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| [DEV Community](#dev-community) | Readers of the DEV invitation | 2027-01-04 | — | — | — | — | — | — |

**Follow-up message**

> —

## Messages

### DEV Community

**Title** · Join SpectraDSP, an open-source guitar audio project

```markdown
We’re looking for contributors to help shape SpectraDSP, a guitar app and plugin built with C++20, JUCE and CMake. If you’re curious about audio software, we’d love to hear what you’d like to work on.

Spectra lets guitarists play through amp models and speaker impulse responses in a DAW or as a standalone app. It runs on Windows, macOS and Linux.

There are several ways to get involved.

- **Development** — Work on audio processing, the plugin interface or cross-platform builds.
- **Testing** — Try Spectra in your DAW, investigate a bug or add a regression test.
- **Documentation** — Improve the setup guide or write an example that helps someone get their first guitar tone.

Your first contribution can be small. If you’d like to keep working on an area over time, tell us what interests you. We welcome ideas for new features and improvements, too.

Browse the [open issues](https://github.com/QuentinStoll/SpectraDsp/issues) or introduce yourself in the comments. For a larger idea, open an issue so we can discuss it with you before you start coding.

[Source code](https://github.com/QuentinStoll/SpectraDsp) · [Contribution guide](https://github.com/QuentinStoll/SpectraDsp/blob/Main/CONTRIBUTING.md)
```

### r/opensource

```markdown
**SpectraDSP — looking for contributors to an open-source guitar app and plugin**

[Source code](https://github.com/QuentinStoll/SpectraDsp) · GPLv3 or later with a linking exception · C++20, JUCE and CMake

SpectraDSP lets guitarists play through amp models and speaker impulse responses in a DAW or a standalone app. We’re looking for people who’d like to help develop the project on Windows, macOS and Linux.

We welcome C++ and DSP developers, people who enjoy working on interfaces and build tooling, and contributors who can improve our tests or documentation. If you play guitar or use a DAW, your experience can help us spot problems and make the plugin easier to use.

Whether you’re looking for a first contribution or an area to work on regularly, tell us what interests you. You can pick an [open issue](https://github.com/QuentinStoll/SpectraDsp/issues) or propose your own idea. If you’re unsure where to start, reply here with the kind of work you enjoy.

**AI policy:** AI-assisted code is welcome if a qualified human reviewer verifies, tests and understands it. Contributors must write their own PR descriptions.

[Contribution guide](https://github.com/QuentinStoll/SpectraDsp/blob/Main/CONTRIBUTING.md)
```

### r/AudioProgramming

```markdown
I’m contributing to [SpectraDSP](https://github.com/QuentinStoll/SpectraDsp), an open-source guitar plugin and standalone app built with JUCE and C++20. We’re looking for audio developers who’d like to work on the project with us.

The signal chain includes amp models, cabinet convolution and effects such as a pitch harmonizer. If you enjoy DSP, there’s room to work on effects and signal processing. If you’re more interested in real-time systems, we’d welcome work on callback performance, latency and how the plugin behaves across hosts.

Our [audio tests](https://github.com/QuentinStoll/SpectraDsp/blob/Main/Tests/AudioContractTests.cpp) are a good place to see what we care about. They cover things like continuity between blocks, bypass clicks and pitch accuracy.

What would you like to explore? If you have an idea for an effect, a better way to measure performance or a host compatibility issue you’d like to investigate, reply here or start a discussion in the [issue tracker](https://github.com/QuentinStoll/SpectraDsp/issues). We’d love to have people involved beyond a single patch.

[Contribution guide](https://github.com/QuentinStoll/SpectraDsp/blob/Main/CONTRIBUTING.md)
```

### r/cpp

```markdown
I’m contributing to [SpectraDSP](https://github.com/QuentinStoll/SpectraDsp), an open-source C++20 project that runs as a standalone guitar app and a plugin. We use JUCE and CMake to build for Windows, macOS and Linux.

One part of the codebase I find interesting is how we test real-time audio. For example, the [harmonizer test](https://github.com/QuentinStoll/SpectraDsp/blob/Main/Tests/AudioContractTests.cpp) checks both the latency the processor reports and the delay in the rendered signal. At 48 kHz, a 22 ms setting should correspond to 1,056 samples.

We’re looking for C++ contributors across the project. You could work on the audio processor, improve the JUCE interface, make the build more portable or help us write tests that catch regressions across platforms.

If you’d like to get involved, take a look at the [open issues](https://github.com/QuentinStoll/SpectraDsp/issues) and the [contribution guide](https://github.com/QuentinStoll/SpectraDsp/blob/Main/CONTRIBUTING.md). If a different part of the code catches your eye, tell us what you’d like to change. New proposals are welcome.
```

### GitHub Community

**Title** · How can we make it easier for new contributors to get started with SpectraDSP?

```markdown
I’m contributing to [SpectraDSP](https://github.com/QuentinStoll/SpectraDsp), an open-source guitar app and plugin built with C++20, JUCE and CMake. We’re looking for new contributors, and I’d appreciate feedback on how easy it is to get started.

The project runs on Windows, macOS and Linux. It lets guitarists play through amp models and speaker impulse responses in a DAW or as a standalone app.

There are several ways to contribute, from developing audio effects and improving the interface to writing tests, checking plugin compatibility and updating the documentation.

If you were joining the project for the first time, could you take a look at our [open issues](https://github.com/QuentinStoll/SpectraDsp/issues) and [contribution guide](https://github.com/QuentinStoll/SpectraDsp/blob/Main/CONTRIBUTING.md)?

- Which issue would you consider picking up first, and what makes it approachable?
- What information would you need before you could start working on it?
- Is there a step in the setup or contribution process that you’d like us to explain more clearly?

If you’d like to contribute, tell us what interests you. You’re welcome to pick an open issue or propose your own idea. If you have a larger change in mind, please open an issue so we can discuss it together before you start coding.
```
