# Application error handling (QA-11, #207)

Spectra uses the return value of each operation to decide whether to continue. A profile or preset can apply its settings with a warning about an unavailable sound. Direct file replacement only succeeds when the new sound is usable. See [input validation](input-validation.md) for the limits and checks at each input.

| Failure | Application behavior | Recovery |
| --- | --- | --- |
| File chooser cancelled | The current sound stays active. No error appears. | Reopen the chooser when ready. |
| Missing, unreadable or invalid local amp or IR | Direct replacement keeps the active sound. A profile recall applies the controls, unloads the failed asset and keeps its path for the file card. | Select a valid NAM or RTNeural model, or a WAV, AIFF or FLAC IR. Restore the missing files and reload the profile. |
| Missing or unreadable preset capture | The affected block is unloaded. Its capture ID remains available for a later recall. Other blocks continue to load. Preset selection reports missing titles or a loading warning. Host state restoration has no dialog. | Download the missing sounds from the Library or marketplace and reapply the preset. Factory sounds arrive with factory content. |
| Missing or incompatible Spectra engine | Encrypted profiles and IR capture require the engine. A failed catalog load leaves direct replacements untouched. Local files can still be used. | Reinstall Spectra and restart the application or host. |
| Profile opens but decoding fails, or the engine cannot open it | The loader discards the temporary data and reports the failure. | Check the account and download the profile again. |
| Invalid host parameters, scene values or block settings | Invalid host state is rejected before replacement. Invalid scene entries are skipped. Invalid block parameters use their defaults. | Recall a valid state or edit the affected settings. |
| Marketplace unreachable, HTTP 503 or malformed response during renewal | The Library retains its session and existing items. The client preserves the failure status and the Library can retry. No empty result replaces the current list. | Check the connection or retry when the service recovers. |
| Refresh rejected with HTTP 401 or no refresh token | The Library requests sign-in. An expired access token alone triggers a refresh attempt first. | Sign in again on the Library page. |
| Capture cannot start, upload or finish | Device and signal checks stop invalid takes. A saved amp or pedal take stays on disk if sending fails. Polling reports temporary failures and retries. The IR panel displays the local save and upload results after refreshing account controls. | Check the indicated device or connection. Use the saved take to retry the upload. Check the Library for a completed clone. |
| Update check or installer download fails | Background checks stay quiet. A manual check displays the result. Transfers use a temporary file. Invalid links, interrupted or oversized transfers and disk failures stop before launch. The editor allows a new attempt. | Check for updates again. For a disk error, check available space and write permissions. |

## Verification

Run `ctest --test-dir <build> -C Release --output-on-failure` after building `ProfilerTests`. The following cases exercise recovery without live accounts or services.

- `Marketplace.Library` simulates network loss, HTTP 503, malformed renewal data, HTTP 401 and a successful retry. It checks status, messages and token retention.
- `ProfileProcessorIntegration.TracksProfileAssetPaths` covers missing and corrupt files. `Preset.RestoreChain` checks that an unreadable capture clears the previous sound and retains the reference. `Preset.MissingCaptures` verifies the missing title.
- `AudioProcessor.InvalidModelReplacement` covers direct replacement. `SpectraEngine` exercises the available engine or the missing-library path.
- `AppUpdate.ParseLatest` rejects an untrusted installer URL before network access. `Localisation.FrenchCoverage` checks the French text for interface strings.

### Windows x64 Release checks

The Standalone and VST3 targets built with MSVC. In Standalone, with audio input muted, Cabinet → Import WAV IR rejected a text file named `invalid-ir.wav` and listed the accepted formats. A mono 48 kHz, 16-bit, 1,024-frame impulse loaded on retry. Cancelling the chooser showed no error. A second invalid import displayed the warning and the cabinet remained active.

A local JUCE test host loaded the VST3 with one input and two outputs. At 48 kHz and 256 samples per block, it processed 64 blocks of a synthetic signal before state recall, after passing only the first eight bytes of the saved state, and after restoring the full state. The output was finite and nonzero in all three runs.

### Reviewer checks

- [ ] In a packaged build, repeat the IR check in French and English. Verify that the entire message is legible and that a failed direct replacement preserves the audible response.
- [ ] With a test account, interrupt connectivity during session renewal. Reconnect and refresh the Library. Check that the session and library survive the interruption. Confirm that a genuinely rejected refresh prompts sign-in.
- [ ] In a DAW with SpectraDsp installed, recall a preset with an unavailable capture. Check the warning, the affected block and the remaining audio. Restore the capture, recall again and reopen the saved session.
- [ ] With an audio device and the private engine, interrupt an amp or pedal upload and resend the saved take. Verify that IR capture reports the local save and remote upload results.
- [ ] Interrupt an installer download and test an unwritable destination in a disposable environment. Verify the distinct messages, the original installer and the retry controls.
