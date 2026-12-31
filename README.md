<a id="readme-top"></a>

[![C++20](https://img.shields.io/badge/C++-20-blue)](CMakeLists.txt)
[![JUCE](https://img.shields.io/badge/JUCE-8.0.12-red)](cmake/dependencies.cmake)

<p align="center">
  <img src="docs/logo.png" alt="SpectraDsp" width="280">
</p>

# SpectraDsp

SpectraDSP is free guitar software for PC, Mac, and Linux. The standalone application and the plugin are named **Spectra**. A high-quality WaveNet, adapted for real time, clones an amplifier or a speaker with very high fidelity. One click clones an amplifier and trains it in the cloud. One click clones a speaker, and that impulse response is ready almost at once. It is the easiest guitar software to use. It plays those tones in a DAW or on its own, and loads tones from the [spectradsp.com](https://spectradsp.com) library. It also clones clean amplifiers, and raw amplifiers for raw black and raw death.

[Getting started](#getting-started) · [Usage](#usage) · [Contributing](#contributing) · [Report a bug](https://github.com/QuentinStoll/SpectraDsp/issues) · [Request a feature](https://github.com/QuentinStoll/SpectraDsp/issues)

## Table of contents

- [Why this project](#why-this-project)
- [Features and current limitations](#features-and-current-limitations)
- [Studio preview](#studio-preview)
- [Getting started](#getting-started)
- [Usage](#usage)
- [Architecture](#architecture)
- [Open-source scope](#open-source-scope)
- [Tests](#tests)
- [Contributing](#contributing)
- [Security](#security)
- [License](#license)
- [Project status](#project-status)

## Why this project

SpectraDSP is professional guitar software. Play an amp model through a cabinet, and come back to the same tone later. The marketplace at spectradsp.com is where account tones live. One click in the standalone app clones an amplifier in the cloud, or a speaker. The engine is a high-quality WaveNet adapted for real time, with very high fidelity.

## Features and current limitations

### Implemented features

- The amplifier clone is a high-quality WaveNet adapted for real time, with very high fidelity. It is not a GRU, and it is not a lighter stand-in for a WaveNet. Cabinet processing uses convolution.
- One click clones an amplifier and sends the training to the cloud. The sealed tone shows up in Library when it is ready.
- One click clones a speaker. That impulse response is ready almost at once.
- One click clones a distortion pedal with the same capture and cloud training as an amplifier. The sealed pedal loads in the pedal slot, in front of the amp. Screamer, Distortion, and Boost stay available when no clone is loaded.
- Adjust input trim, noise gate, amp gain, mute, master volume, and a five-band EQ from the studio.
- Reorder amp, cabinet, pedal, EQ, and effects blocks in the studio and route parts of the chain in parallel.
- Recall a tone from the profile menu in the top bar. Profiles are `.profilerprofile` files: parameter values plus paths to external amp and IR files.
- Sign in from **Library** and use tones from the spectradsp.com account.
- Build a standalone application and a VST3 plugin on Windows, macOS, and Linux. macOS builds also produce an Audio Unit.
- On Windows, the standalone can use Steinberg ASIO devices (next to WASAPI) when built with `PROFILER_ENABLE_ASIO` (on by default). ASIO is a trademark of Steinberg Media Technologies GmbH.

### Current limitations

- Capturing an amplifier, cabinet, or distortion pedal requires the standalone application and a signed-in spectradsp.com account. You can play the resulting tones in the standalone application or the plugin.
- A SpectraDSP clone is a WaveNet trained in the cloud. An imported amplifier file is a separate path. The file chooser lists `.nam`, `.json`, and `.txt`, but an extension alone does not guarantee the file will load.
- Profiles reference external amp and IR files rather than embedding them. Keep those files available when reopening or sharing a profile.
- The processor currently requires mono input and stereo output. Configure the host's channel layout accordingly.
- CI builds and tests Windows x64, Linux x64, and macOS Apple Silicon, and attaches a per-OS installer to GitHub Releases. A local macOS run in a DAW still needs to be checked on a Mac.
- AAX builds are currently unavailable.

## Studio preview

![Spectra Studio on Windows showing the default signal chain and the block picker](docs/studio-windows.png)

Follow the [amp and cabinet walkthrough](#play-through-an-amp-model-and-cabinet-ir) to try it with your guitar.

## Getting started

### Prerequisites

- Git, CMake **3.24 or later**, and a **C++20** compiler. The Neural Amp Modeler Core and Eigen downloads use an archive extraction option introduced in CMake 3.24. [CMake documentation](https://cmake.org/cmake/help/v3.24/policy/CMP0135.html)
- Internet access to GitHub and GitLab for the first configure step. CMake fetches JUCE **8.0.12**, spdlog, simdjson, RTNeural, Tracy, Neural Amp Modeler Core, and Eigen. See [dependency configuration](cmake/dependencies.cmake) for the selected versions.
- On Windows, install Visual Studio 2022 or 2026 (or the matching Build Tools) with the **Desktop development with C++** workload and a Windows SDK. Use CMake **4.2 or later** with [Visual Studio 2026](https://cmake.org/cmake/help/v4.2/generator/Visual%20Studio%2018%202026.html). Run the build commands in Developer PowerShell. Windows Release builds enable ASIO by default (`-DPROFILER_ENABLE_ASIO=OFF` to disable).
- On macOS: Xcode, or the Xcode Command Line Tools, which include Clang and the macOS SDK. No extra package such as GTK is required. Building VST3, Audio Unit, and the standalone app does not require a paid license. Notarizing a build so other people can open it without a Gatekeeper warning requires the Apple Developer Program.
- On Linux, use a C++20-capable GCC or Clang toolchain and install the JUCE system dependencies below. Use a distribution that provides WebKitGTK 4.1.
- For live guitar input: an audio interface and a configured audio input/output device. The VST3 build also needs a compatible plugin host. On macOS, the Audio Unit can be loaded by hosts that scan `~/Library/Audio/Plug-Ins/Components`.

For Debian/Ubuntu, the system libraries used by the repository's CI can be installed with:

```sh
sudo apt-get update
sudo apt-get install -y build-essential cmake git pkg-config \
  libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxcomposite-dev \
  libfreetype6-dev libfontconfig1-dev libasound2-dev libcurl4-openssl-dev \
  libssl-dev libwebkit2gtk-4.1-dev libgtk-3-dev libglib2.0-dev \
  mesa-common-dev libjack-jackd2-dev libdbus-1-dev
```

### Installation

Prebuilt installers are attached to [GitHub Releases](https://github.com/QuentinStoll/SpectraDsp/releases). Each installer lets you choose the standalone application and/or the plugin (VST3, and Audio Unit on macOS). [spectradsp.com](https://spectradsp.com) downloads the latest of those release assets.

- Windows: `Spectra-windows-x64.exe` (ARM64: `Spectra-windows-arm64.exe`)
- macOS Apple Silicon: `Spectra-macos-arm64.pkg`. The package is not notarized; Gatekeeper may require Open anyway.
- Linux x64: make `Spectra-linux-x64.run` executable with `chmod +x Spectra-linux-x64.run`, then run `./Spectra-linux-x64.run`.

### Build from source

1. Install the [prerequisites](#prerequisites) for your operating system.
2. Clone the repository and enter its directory.

   ```sh
   git clone https://github.com/QuentinStoll/SpectraDsp.git
   cd SpectraDsp
   ```

3. Configure and compile from the repository root. On Windows, run `install.bat` in Developer PowerShell.

   ```powershell
   .\install.bat config default
   .\install.bat build
   ```

   On a fresh checkout, `.\install.bat all default` configures and builds in one step. With Visual Studio, `install.bat build` uses the generator's default configuration, normally Debug. For a Release build, run `cmake --build build --config Release` after configuring.

   To select the Windows target architecture explicitly on the first configure, run `cmake -S . -B build -A x64 -DPRESET_NAME=default` in place of the script's `config` command. Use `-A ARM64` for a native ARM64 host.

   On Linux or macOS, use the build script.

   ```sh
   bash ./install.sh config default
   bash ./install.sh build
   ```

4. Find the standalone application under `build/bin/Standalone/` and the VST3 bundle under `build/bin/lib/VST3/`. On macOS, the default build also produces `build/bin/lib/AU/Spectra.component`. Follow the [launch steps](#launch) to use the artifacts.

Use a fresh build directory when changing the generator or target architecture. Build configurations share the same artifact paths, so building Debug can replace a Release binary.

On managed Windows systems, Device Guard may block `Profiler_vst3_helper.exe` during VST3 manifest generation. To build the standalone app separately, run `cmake --build build --config Release --target Profiler_Standalone`.

### Configuration

The local build and tests require no `.env` file, account, or API key. You can play compatible local amp models and cabinet IRs in a source build. Protected tones and cabinet capture require a spectradsp.com account and the SpectraDsp engine library bundled in the release installers.

Build presets in [cmake/presets_config.json](cmake/presets_config.json) select the plugin formats and development features. Set `-DPRESET_NAME=<name>` in the CMake configure command or pass the name to the script's `config` action. The available presets are `default`, `release`, `all-formats`, `dev`, and `debug`. Set `-DPROFILER_BUILD_TESTS=OFF` at configure time if you only need the application and plugin. Set it back to `ON` before running tests.

| Optional environment variable | When to set it |
| --- | --- |
| `SPECTRA_DSP_PATH` | Before launching Spectra, the DAW, or the tests, set this to the absolute path of a compatible SpectraDsp shared library or its containing directory if the library is kept outside the build artifacts. The expected filenames are `SpectraDsp.dll` on Windows, `libSpectraDsp.dylib` on macOS, and `libSpectraDsp.so` on Linux. |
| `SPECTRA_RELEASE_TAG` | Before CMake configuration, set this to the release tag embedded in the binary for update checks. A fresh local build defaults to `0.0.0-dev`. |
| `PROFILER_AUDIO_METRICS` | Set this to the absolute output path for the audio metrics JSON written by the full `ProfilerTests` run. From the repository root, the default is `build/audio-metrics.json`. |
| `SPECTRA_DSP_TOKEN` | Used by the [release bundling helper](scripts/fetch_spectra_dsp.py) to fetch the engine from the private release repository. The public source build and standard test suite work without this token. |

If you have the engine source, set the CMake cache option `-DSPECTRA_DSP_SOURCE_DIR=<path>` to its checkout. CMake checks for a sibling `../SpectraDspDLL` by default and copies the compiled library next to the relevant binaries when the engine target is available.

The application normally stores settings under `%APPDATA%\Spectra` on Windows, `~/Library/Application Support/Spectra` on macOS, and `~/.config/Spectra` on Linux. Profiles live in the `Profiles` subdirectory. External amp and IR files remain at their selected paths.

### Launch

On Windows:

```powershell
& ".\build\bin\Standalone\Spectra.exe"
```

On macOS:

```sh
open ./build/bin/Standalone/Spectra.app
```

On Linux:

```sh
./build/bin/Standalone/Spectra
```

In the standalone app, open **Options → Audio/MIDI Settings** and select your audio interface, input channel, and output device.

For DAW use, copy the entire `build/bin/lib/VST3/Spectra.vst3` bundle to a folder your host scans. Create the folder if needed.

| Operating system | Typical VST3 scan folder |
| --- | --- |
| Windows | `%CommonProgramFiles%\VST3` |
| macOS | `~/Library/Audio/Plug-Ins/VST3` |
| Linux | `~/.vst3` |

Rescan plugins in your DAW, insert **Spectra** as an audio effect, and route a mono input to a stereo output. Match the plugin architecture to the host. For Audio Unit on macOS, copy `build/bin/lib/AU/Spectra.component` to `~/Library/Audio/Plug-Ins/Components` and rescan Audio Units.

## Usage

### Play through an amp model and cabinet IR

1. Launch the standalone application and select your audio device, or load the plugin in your DAW and route your guitar input to it.
2. In the studio, open the amp block and choose a compatible model. Open the cabinet block and choose an impulse response. The chooser lists WAV, AIFF, AIF, and FLAC files.
3. Adjust input trim, noise gate, gain, EQ, and master volume while monitoring your input.
4. Recall a saved tone from the profile menu in the top bar. Open **Library** to sign in and use tones from the spectradsp.com account.

### Clone a cabinet or an amplifier

One click clones an amplifier. Training runs in the cloud, and the tone appears in Library when it is ready. One click clones a speaker. That impulse response is ready almost at once. One click clones a distortion pedal with the same capture. The pedal loads in the pedal slot, in front of the amp. These actions are in the standalone app, after you sign in from **Library**.

### Profiles

Profiles use the `.profilerprofile` extension and live in the Spectra application-data `Profiles` folder. They store parameter values and the paths of the amp and IR files they use. When sharing a profile, provide those files separately and update their paths on the receiving machine.

## Architecture

| Component | Responsibility |
| --- | --- |
| [PluginProcessor](Source/Src/PluginProcessor.cpp) | Audio processing, host parameters, model/IR loading, and plugin state. |
| [PluginEditor](Source/Src/PluginEditor.cpp), the studio, and [Modules](Source/Src/Modules) | JUCE interface, signal chain, file selection, Library, and Settings. |
| [ProfileManager](Source/Src/ProfileManager.cpp) | Profile validation, local JSON storage, import/export, and parameter recall. |
| [MarketplaceClient](Source/Src/MarketplaceClient.cpp) | spectradsp.com sign-in, the account library, and sealed tone download. |
| [Source/Include](Source/Include) | Shared interfaces, settings paths, and styling definitions. |
| [cmake](cmake) | Dependency fetching, build presets, and compiler configuration. |
| [Tests](Tests) | Automated checks for audio processing, profiles, settings, logging, marketplace, and UI components. |
| [Application logging](docs/application-logging.md) | Enable troubleshooting logs, locate a session file, and interpret failures. |

Audio from the host or standalone device passes through input trim and the noise gate before entering the [configurable signal chain](Source/Include/SignalChainLayout.h). The processor runs the blocks in series or across parallel paths, then applies master volume and output trim before returning the audio. UI controls and recalled profiles update the processor's parameter state. Settings and profiles are stored locally. Account tones come from spectradsp.com.

## Open-source scope

- **Public.** The Spectra plugin and standalone application are open source under [GPLv3 or later](LICENCE.md). The public repository includes the audio processing code, the local impulse response (IR) capture workflow, the Marketplace client, the NAM training script, and the build, test, and packaging files.
- **Private.** The Marketplace web application and backend, the production training service on Modal, and the profile decryption library.

See the [open-source scope and rationale](docs/open-source-scope.md) for the reasons behind these choices and how the private components are isolated.

## Tests

Run the test command from the repository root after [configuring the build](#build-from-source).

On Windows:

```powershell
.\install.bat test
```

On Linux or macOS:

```sh
bash ./install.sh test
```

The scripts build `ProfilerTests`, run the registered CTest cases, and run the full test executable. Tests are enabled by default through `PROFILER_BUILD_TESTS`. Two NAM checks for model quality and real-time performance skip their measurements when the optional local capture files are absent.

To rerun the audio processor cases after building, use `ctest --test-dir build --output-on-failure -R ProfilerTests.AudioProcessor`. On Windows with Visual Studio, add `-C Release`.

The [CI workflow](.github/workflows/CI.yml) defines Windows, Linux, and macOS test jobs, plus a Windows coverage job. A manual workflow dispatch on `Main` publishes installers on the GitHub Release. Commits on `Main` publish the 48 kHz latencies and realtime ratios at https://quentinstoll.github.io/SpectraDsp/dev/bench/.

### Profiling and benchmarks

[docs/profiling.md](docs/profiling.md) explains how to profile a `debug` build with Tracy and export the results. The [Benchmarks wiki page](https://github.com/QuentinStoll/SpectraDsp/wiki/Benchmarks) compares latency and processing cost between versions.

## Contributing

Contributions to code, tests, documentation, and compatibility testing are welcome.

1. Read [the contribution guide](CONTRIBUTING.md) and check existing issues and pull requests.
2. Discuss substantial changes in an issue or an early draft pull request.
3. Make a focused change, update relevant documentation, and run the tests. For audio or UI changes, also verify affected behavior manually.
4. Submit a pull request describing the change and how to reproduce your checks. A founder-team member must approve it before merging.

See the [issue tracker](https://github.com/QuentinStoll/SpectraDsp/issues) for bugs, feature requests, and questions, and the [project board](https://github.com/users/QuentinStoll/projects/5) for ongoing work.

Use the repository's issue and pull request templates when submitting changes or feedback. Participation follows the [code of conduct](CODE_OF_CONDUCT.md).

## Security

See the [security policy](SECURITY.md) for vulnerability-reporting guidance and current support limitations. Quentin's proposed reporting email remains an unconfirmed placeholder; do not post vulnerability details in public issues.

## License

The project's [license notice](LICENCE.md) specifies **GNU GPL version 3 or later**. The complete GPLv3 text is included in [LICENSE](LICENSE). Third-party dependencies retain their own licenses.

## Project status

- **Maturity:** professional guitar software. The engine is a high-quality WaveNet adapted for real time.
- **Maintenance:** developed by SpectraDSP.
- **Support:** use the issue tracker for questions and reproducible reports. See the [estimated first response time](CONTRIBUTING.md#review-and-merge).
- **Planning and history:** see the proposed [roadmap](ROADMAP.md) and [changelog](CHANGELOG.md).
- **Open setup tasks:** confirm or replace the placeholder reporting email in the security and conduct policies, and check the macOS standalone app and Audio Unit in a host on a Mac.

[Back to top](#readme-top)
