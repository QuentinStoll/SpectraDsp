# Open-source license review

The licensing review covers the public Spectra source, desktop build, and the dependencies declared for the public training script. The open-source scope describes the public app and the separate private services. [Scope PR](https://github.com/QuentinStoll/SpectraDsp/pull/224), [Issue #183](https://github.com/QuentinStoll/SpectraDsp/issues/183)

## License choice

| Candidate | Effect on commercial distribution and modifications |
| --- | --- |
| MIT | Allows commercial use and proprietary derivatives, with the copyright and permission notice preserved. [License](https://opensource.org/license/mit) |
| Apache-2.0 | Allows commercial use and proprietary derivatives. Provides an express patent license and requires applicable notices and identification of modified files. [License](https://www.apache.org/licenses/LICENSE-2.0) |
| GPL-3.0-or-later | Allows commercial use and sales. Redistribution preserves the GPL freedoms for recipients and carries corresponding-source obligations for covered binaries. [License](https://opensource.org/license/gpl-3.0) |
| AGPL-3.0 | Adds a source offer for remote users interacting with a modified program over a network. Commercial use is allowed. [License](https://opensource.org/license/agpl-3.0) |

Spectra uses [GPL-3.0-or-later](../LICENCE.md) to keep distributed changes to the public desktop application available to recipients while allowing commercial use, sales, and separately operated services. The [existing section 7 exception](../LICENSE) addresses linking with independent modules. Its scope and the terms of each linked component matter when distributing a combined build.

### Practical reuse

- A studio can modify Spectra and use it internally without publishing its changes.
- A developer can sell a modified Spectra plug-in. They must identify the changes, retain the applicable notices and license, and give recipients access to the corresponding source under the GPL.
- If a developer incorporates Spectra's GPL-covered DSP code into a product they distribute, the resulting covered work must be distributed under the GPL. Distributing that covered work solely under proprietary terms requires separate permission from the relevant rights holders. [GPLv3 sections 5–7](https://opensource.org/license/gpl-3.0), [GNU FAQ on commercial sales](https://www.gnu.org/licenses/gpl-faq.html#GPLCommercially)

## Third-party compatibility

The [dependency declarations](../cmake/dependencies.cmake), [desktop targets](../Source/CMakeLists.txt), and [training script](../scripts/train_nam_modal.py) define the review scope.

| Component | License and distribution implications |
| --- | --- |
| JUCE 8.0.12 | AGPL-3.0 or a commercial JUCE license. The project uses the AGPLv3 option for its installers. GPLv3 and AGPLv3 section 13 permit the combination while preserving the license of each part and applying the AGPL network provision to the combination as applicable. Preserve both sets of terms and provide corresponding source. [JUCE licensing](https://github.com/juce-framework/JUCE/blob/8.0.12/LICENSE.md), [GPLv3 and AGPLv3 combination](https://opensource.org/license/gpl-3.0) |
| VST3 and Audio Unit SDKs in JUCE | MIT and Apache-2.0, respectively. Compatible with GPLv3 subject to their own notices. The desktop targets build Standalone and VST3, plus AU on macOS. JUCE lists its other bundled code by component. [JUCE bundled dependencies](https://github.com/juce-framework/JUCE/blob/8.0.12/LICENSE.md#the-juce-framework-dependencies) |
| Steinberg ASIO headers in JUCE 8.0.12 | Dual-licensed (Steinberg proprietary ASIO license or GPLv3). Spectra enables `JUCE_ASIO` on Windows and uses the GPLv3 path with the headers bundled in JUCE. ASIO is a trademark of Steinberg Media Technologies GmbH; the Settings UI and README credit that trademark. [ASIO notice in JUCE](https://github.com/juce-framework/JUCE/blob/8.0.12/modules/juce_audio_devices/native/asio/LICENSE.txt) |
| simdjson 4.2.4, RTNeural, Tracy | Apache-2.0, BSD-3-Clause, and BSD-3-Clause, respectively. RTNeural also selects its bundled MIT JSON header. These terms permit GPLv3 combinations with the applicable notices. RTNeural follows `main`, so its resolved revision must be recorded for each release. [simdjson](https://github.com/simdjson/simdjson/blob/v4.2.4/LICENSE), [RTNeural](https://github.com/jatinchowdhury18/RTNeural/blob/main/LICENSE), [RTNeural JSON](https://github.com/jatinchowdhury18/RTNeural/blob/main/modules/json/json.hpp), [Tracy](https://github.com/wolfpld/tracy/blob/0350df11f89e08687362be68da032889d822ef63/LICENSE) |
| Neural Amp Modeler Core 0.6.0 | MIT, including its selected nlohmann JSON header. Eigen is primarily MPL-2.0 with other terms on some files. Retain the applicable Eigen notices and covered source. MPL-2.0 section 3.3 allows combination with GPLv3 where its secondary-license terms apply. [NAM Core](https://github.com/sdatkinson/NeuralAmpModelerCore/blob/v0.6.0/LICENSE), [JSON](https://github.com/sdatkinson/NeuralAmpModelerCore/blob/v0.6.0/Dependencies/nlohmann/json.hpp), [Eigen revision](https://gitlab.com/libeigen/eigen/-/raw/bc3b39870ecb690a623a3f49149a358b95c5781d/COPYING.README), [MPL-2.0](https://www.mozilla.org/en-US/MPL/2.0/) |
| Linux system libraries | The build resolves libcurl and the JUCE system dependencies from the build environment. Check the actual libraries and their terms if redistributing them, including the selected libcurl TLS backend. [Build configuration](../cmake/dependencies.cmake), [curl license](https://curl.se/docs/copyright.html) |
| Orbitron fonts | Orbitron is bundled under SIL OFL 1.1. The repository has the full notice, and each font carries its copyright, license name, and license URL in metadata. Include the notice with redistributed binaries. [Orbitron notice](../Source/Assets/Fonts/Orbitron-OFL.txt) |

The default build fetches [spdlog 1.16.0 and bundled fmt](https://github.com/gabime/spdlog/blob/v1.16.0/LICENSE) under MIT. The app and test targets do not link spdlog. Coverage and installer tools run as separate build tools. The public cloud script uses [NAM 0.13.0](https://github.com/sdatkinson/neural-amp-modeler/blob/v0.13.0/LICENSE) (MIT), the [Modal client](https://github.com/modal-labs/modal-client/blob/main/LICENSE) (Apache-2.0), and [cryptography](https://github.com/pyca/cryptography/blob/main/LICENSE) (Apache-2.0 or BSD). Its Python and GPU dependency set is separate from the desktop installers. If that environment is redistributed, review the licenses of the resolved versions and their transitive dependencies.

The [release workflow](../.github/workflows/CI.yml) stages the private `SpectraDspDLL` library in official builds. The Spectra team confirms that it owns the library, has the right to redistribute it, and has agreement to the GPLv3 section 7 linking exception. The team also confirms that bundling the library with Spectra complies with the applicable JUCE AGPLv3 terms. The public build can run without the library. For sealed profiles, Spectra loads it in the same process and passes audio or encoded buffers through its C API. [Public build configuration](../cmake/spectra_dsp.cmake), [Runtime integration](../Source/Src/SpectraEngine.cpp), [C interface](../Source/Include/spectra_dsp.h), [JUCE licensing](https://github.com/juce-framework/JUCE/blob/8.0.12/LICENSE.md)

The release logs for `v2026.11.27-249` show that the Windows archives and Linux installer payload lacked a notice bundle. The Windows installer displayed Spectra's root license, and the release description listed the binaries without directions to the public dependency source revisions. [Release job](https://github.com/QuentinStoll/SpectraDsp/actions/runs/46018850853/job/140581125706), [Linux packaging job](https://github.com/QuentinStoll/SpectraDsp/actions/runs/46018850853/job/140573082911)

The [license staging step](../packaging/stage_release_licenses.py) adds `Spectra-Licenses.zip` to the Windows and Linux components and the macOS portable archive. The macOS installer places the ZIP in `/Library/Application Support/Spectra`. The release description points to the exact Spectra checkout and the per-platform `Spectra-sources-<platform>.md` files, which record the public dependency revisions. Check each platform's notices and corresponding-source access for each release, including any requirements for the bundled private library. [AGPLv3 sections 1 and 6](https://opensource.org/license/agpl-3.0)

CI run 253 generated all four installers. The Windows build logs show the notice ZIP compressed into the standalone and VST3 components on x64 and ARM64. The Linux installer file list contains the ZIP in both components. The macOS package was expanded and its notice ZIP passed integrity checks, including the per-platform source manifest. The test jobs passed on Windows, Linux, and macOS. This was a branch validation run. [CI run](https://github.com/QuentinStoll/SpectraDsp/actions/runs/47381860718)

## Ownership and provenance

The [copyright notice](../LICENCE.md) names Spectra DSP. The [contribution guide](../contributing.md) and [PR checklist](../.github/PULL_REQUEST_TEMPLATE.md) require contributors to have the right to submit their code and assets. GitHub's applicable repository terms also provide for contributions to be licensed under the terms posted in the repository at submission. The notice, contribution declarations, and Git authorship records give evidence about provenance and licensing. A copyright transfer requires separate evidence. [Current GitHub Terms of Service, D.6](https://docs.github.com/en/site-policy/github-terms/github-terms-of-service#6-contributions-under-repository-license), [Archived terms, D.6](https://github.com/github/site-policy/blob/e3ec830e5b29abf433b7c3737cf5e22a76c289be/Policies/github-terms/github-terms-of-service.md#L122-L126)

### Historical contributions

The review starts from the [published source baseline](https://github.com/QuentinStoll/SpectraDsp/tree/282414686b934717f97903920d62c6e4b61fdf76). It covers contributions still present in the public application, build and test files, scripts, packaging, documentation, and assets. Use Git history to find the submission and verify the license notice on its destination branch at that time.

| Contributions to review | Evidence to use |
| --- | --- |
| Before the GPL notice reached the destination branch | Verify an existing license or obtain a dated confirmation from the rights holder for the code still present. The logging PR is an early example. [Logging PR](https://github.com/QuentinStoll/SpectraDsp/pull/44), [GPL notice on Dev](https://github.com/QuentinStoll/SpectraDsp/pull/75), [GPL notice on Main](https://github.com/QuentinStoll/SpectraDsp/pull/77) |
| After the GPL notice and before the linking exception | Record the submission and its GPL terms. Verify the rights holder's consent to the linking permission for the contribution. [Settings PR](https://github.com/QuentinStoll/SpectraDsp/pull/110), [Full license PR](https://github.com/QuentinStoll/SpectraDsp/pull/125) |
| Once both terms were posted | Record the PR and its applicable terms. Check for any separate agreement or third-party material that affects the grant. [Exception PR](https://github.com/QuentinStoll/SpectraDsp/pull/138) |

On December 4, 2026, the Spectra team confirmed authorization to publish the historical contributions under GPLv3 or later and to apply the linking permission where applicable. The team also confirmed a separate agreement covering the external contribution in PR #110. The available record for those grants is the dated team confirmation. [Settings PR](https://github.com/QuentinStoll/SpectraDsp/pull/110)

The submissions below identify the contributions covered by the historical review.

| Contributor | Contributions reviewed |
| --- | --- |
| `QuentinStoll` | Early DSP and build code. [DSP PR](https://github.com/QuentinStoll/SpectraDsp/pull/32), [Build commit](https://github.com/QuentinStoll/SpectraDsp/commit/de434ec280de1d17c1875be321c054b6e2eea079) |
| `LaurntZhang` | Early UI and DSP, and later profile work. [Early source commit](https://github.com/QuentinStoll/SpectraDsp/commit/29296fda2d0336272108d926f3614546e36babf3), [Profile PR](https://github.com/QuentinStoll/SpectraDsp/pull/96) |
| `RychlewL` | Logging and setup. [Logging PR](https://github.com/QuentinStoll/SpectraDsp/pull/44), [Setup PR](https://github.com/QuentinStoll/SpectraDsp/pull/38) |
| `GrandDonkey` | Contributions to the neural build. The initial import used Projucer-generated JUCE 8.0.10 processor and editor templates, which retain their upstream licensing. [Initial source](https://github.com/QuentinStoll/SpectraDsp/commit/adfd640dd786f5fa4d7bf60e9f8b91f76ca40a3a), [JUCE templates](https://github.com/juce-framework/JUCE/tree/8.0.10/extras/Projucer/Source/BinaryData/Templates), [Neural build PR](https://github.com/QuentinStoll/SpectraDsp/pull/98) |
| `nathanda95` (external contributor) | Settings submitted under GPLv3 or later before the exception. The team confirmed a separate agreement for this submission. [Settings PR](https://github.com/QuentinStoll/SpectraDsp/pull/110) |
| `LeCentenaire` | Branch and PR title workflows submitted under GPLv3-or-later before the exception. [CI PR](https://github.com/QuentinStoll/SpectraDsp/pull/79) |

#### Confirmation for subsequent audits

Record the rights holder or authorized representative, the affected PRs, commits, or paths, and dated evidence of the applicable license and linking permission. Record any assignment separately where the project claims ownership.

> I have authority to license the original contributions identified in [PRs, commits, or paths]. I license them under the project's GPLv3-or-later terms, including the GPLv3 section 7 linking permission in the repository's LICENSE. The sources and licenses of any third-party material are recorded in [reference or none].

### Icons and other third-party assets

Simple SVG shapes drawn for Spectra replace the earlier [plus](../Source/Assets/Svg/plus-icon.svg), [cross](../Source/Assets/Svg/cross-icon.svg), and [music note](../Source/Assets/Svg/music-note.svg) artwork. The prior versions remain in Git history. The earlier music note adapted Smarticons' Glyph Iconset by changing the fill color, viewport, and SVG markup under CC BY-SA 4.0. [Upstream artwork](https://github.com/chutichhuy/glyph-iconset/blob/master/svg/si-glyph-music-note.svg), [License](https://creativecommons.org/licenses/by-sa/4.0/)
