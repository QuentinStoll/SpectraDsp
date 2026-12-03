# Open-source scope and rationale

The Spectra plugin and standalone application are open source under [GPLv3 or later](../LICENCE.md). The public repository contains the [application and audio processing code](../Source), including the Marketplace client and the local impulse response (IR) capture workflow, as well as the [build files](../CMakeLists.txt), [tests](../Tests), [packaging](../packaging), and [NAM training script](../scripts/train_nam_modal.py). Publishing the application code lets users build the software and contributors inspect, test, and improve it.

| Private component | Why it stays private | How it is isolated |
| --- | --- | --- |
| Marketplace web application and backend | The Marketplace is the central service for accounts and the distribution of profiles. Its implementation and operations remain under the team's control. | The web application is maintained separately. The public [Marketplace client](../Source/Src/MarketplaceClient.cpp) calls its HTTPS API. |
| Production training service on Modal | Access to the deployed service and its training jobs is restricted to protect captured profiles from unauthorized access and sharing. | The public application requests training for amp and pedal captures through the Marketplace API. The service runs on Modal with authenticated access. |
| Profile decryption library | Keeping the implementation private helps protect sealed profiles from unauthorized copying and redistribution. | The public [integration code](../Source/Src/SpectraEngine.cpp) loads the separate shared library at runtime. The [build configuration](../cmake/spectra_dsp.cmake) can omit the private library source by setting `SPECTRA_DSP_SOURCE_DIR` to an empty value. |

The standalone application plays a sweep and records its return locally. The [sealed IR capture workflow](../Source/Src/Views/IrCapturePanel.cpp) uses the separate library to prepare the sweep and seal the profile, then submits a sealed copy to the Marketplace. The [public audio processor](../Source/Src/PluginProcessor.cpp) handles playback with imported IR files.
