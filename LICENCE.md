# GNU GENERAL PUBLIC LICENSE

Version 3, 29 June 2007

## SpectraDsp - Guitar Amplifier

Copyright (C) 2026 Spectra DSP

This program is free software: you can redistribute it and/or modify it under
the terms of the GNU General Public License as published by the Free Software
Foundation, either version 3 of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful, but WITHOUT
ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
more details.

You should have received a copy of the GNU General Public License along with
this program. If not, see the [GNU license website](https://www.gnu.org/licenses/).

## Full license text

The complete, unmodified GPL version 3 text is included in [LICENSE](LICENSE).
The project notice above permits version 3 or, at your option, any later version.
[LICENSE](LICENSE) also grants an additional permission under GPLv3 section 7: this
program may be linked with independent modules, including proprietary DLLs, shared
objects, and dylibs, without those modules being covered by the GPLv3. The source
of this program itself stays available under the GPLv3.

## Permissions and commercial use

- Anyone may run, study, copy, modify, and redistribute the GPL-covered code, including for commercial purposes. You may charge for copies or services and use modified versions privately.
- When distributing GPL-covered code or binaries, preserve the applicable notices and license, mark modified versions, and give recipients the GPL rights. Make the corresponding source of distributed binaries available as required by GPLv3 section 6.
- The [section 7 exception](LICENSE) is an additional permission for independent modules. Each third-party component remains subject to its own terms.

The GPL text governs the permissions above.

## Third-party dependencies

The desktop application uses the following components under their respective licenses.

- [JUCE 8.0.12](https://github.com/juce-framework/JUCE/blob/8.0.12/LICENSE.md) (AGPLv3 for Spectra), including the VST3 SDK (MIT) and the Audio Unit SDK on macOS (Apache-2.0). See the [JUCE dependency list](https://github.com/juce-framework/JUCE/blob/8.0.12/LICENSE.md#the-juce-framework-dependencies) for the remaining bundled components.
- [simdjson](https://github.com/simdjson/simdjson/blob/v4.2.4/LICENSE) (Apache-2.0).
- [RTNeural](https://github.com/jatinchowdhury18/RTNeural/blob/main/LICENSE) and [Tracy](https://github.com/wolfpld/tracy/blob/0350df11f89e08687362be68da032889d822ef63/LICENSE) (BSD-3-Clause).
- [Neural Amp Modeler Core](https://github.com/sdatkinson/NeuralAmpModelerCore/blob/v0.6.0/LICENSE) and [nlohmann/json](packaging/nlohmann-json-MIT.txt) (MIT), with [Eigen](https://gitlab.com/libeigen/eigen/-/raw/bc3b39870ecb690a623a3f49149a358b95c5781d/COPYING.README) (primarily MPL-2.0).
- [Orbitron fonts](Source/Assets/Fonts/Orbitron-OFL.txt) (SIL OFL 1.1).

The build also fetches [spdlog and its bundled fmt](https://github.com/gabime/spdlog/blob/v1.16.0/LICENSE) (MIT). See the [license review](docs/license-review.md) for platform and training dependencies, license compatibility, and release notices.
