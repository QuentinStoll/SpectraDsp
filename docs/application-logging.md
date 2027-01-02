# Troubleshooting logs

Open **Clone → General → Allow troubleshooting logs** and select **Allow**. The French setting is **Autoriser les journaux de dépannage**. File logging is off by default. **Identifiable data in logs** is available only while logging is enabled. Choose **Allow** there to include hardware details and full paths. Otherwise, Spectra omits the hardware header and replaces your home directory with `~` in logged paths.

Reproduce the problem, then select **Don't allow** to close the log. Use **Open log directory** in the same panel and open the most recent `spectra-*.log` in a text editor. Instances in the same process share one file. Changing the identifiable data setting opens a new file. Spectra retains the 20 newest logs locally.

| Platform | Folder |
| --- | --- |
| Windows | `%APPDATA%\Spectra\Logs` |
| macOS | `~/Library/Spectra/Logs` |
| Linux | `$XDG_CONFIG_HOME/Spectra/Logs` or `~/.config/Spectra/Logs` |

If no file appears, check the setting, free disk space and write permissions for the folder. A failed settings save disables the affected option for the current process. If the disk becomes writable again, select **Allow** to start a new session. Check paths and the hardware header before sharing an excerpt. The diagnostic messages omit account credentials and model contents.

The standalone application can also save a separate `crash-*.txt` report in the same folder. Its crash window lets you inspect the report, open a prefilled GitHub issue or restart Spectra. You decide whether to submit the issue. For performance traces, see [profiling with Tracy](profiling.md).

## Reading a session

Each entry gives local time, logger name, severity, category and a description. The default threshold is **Info**. To see slider changes, put `{"log_level":"Debug"}` in `log_settings.json` in the Spectra settings folder, one level above `Logs`. Start a new session by turning logging off and back on. Use `Warning` or `Error` to limit the file to failures and recoveries.

| Level | Meaning |
| --- | --- |
| Trace, Debug | Detailed developer diagnostics. |
| Info | Session start and shutdown, and successful operations. |
| Warning | A rejected input or a partial recovery. |
| Error | An operation failed. Check the suggested recovery. |
| Fatal | A failure that prevents the application from continuing. |

## Actions and controls

| Action | What appears in the log |
| --- | --- |
| Signal chain | Adding, replacing, moving, swapping, bypassing, enabling or removing a block. Positions A1–A12 follow the main chain from left to right across the two rows. B marks a parallel position at the corresponding column. |
| Sound and routing | Mute transitions, master volume reaching or leaving zero, output routing, scenes, setlist edits, looper commands, MIDI mappings and controller requests. |
| Presets and profiles | Loading, saving, replacing, resetting, importing, exporting and other file operations, with results and recovery messages. |
| Captures and updates | Capture start, completion or interruption, storage, upload and training outcomes. Manual update checks, installer downloads and launch results. |
| Controls | Discrete switches and choices at Info. Continuous controls at Debug record the initial and final values of each completed gesture. MIDI expression changes are grouped after a 150 ms pause. |

For example, `[Info] [Ui] Moved AMP from A1 to A3` records a completed move. `[Info] [Param] Mute on (MIDI)` identifies a controller command. A gain drag from 0 to 3 dB produces `[Debug] [Param] Gain: 0.0 -> 3.0 dB`. Continuous host automation without a gesture does not produce a line for each sample.

## Failure examples

| Example entry | What to check |
| --- | --- |
| `[Warning] [Host] Invalid saved state rejected.` | Restore a valid project or preset. |
| `[Error] [Io] IR rejected.` | Check the file format and try a valid WAV, AIFF or FLAC impulse response. |
| `[Warning] [Io] Preset applied with unavailable sounds.` | Restore the missing captures and reload the preset. |
| `[Warning] [Init] Spectra engine unavailable.` | Reinstall Spectra if you need encrypted profiles. |
| `[Error] [Dsp] Parallel path B failed and was muted for this block.` | Check the blocks on path B around the reported time. |

See [application error handling](error-handling.md) for recovery steps.

Actions on the message thread are written immediately. For example, `Loading amp model.` is written before Spectra reads the model file. Earlier actions from worker threads are written first. The JUCE timer drains any remaining worker actions and groups repeated audio diagnostics of the same kind. The timestamp reflects the write time. Audio rendering performs no log formatting, file access or waiting for the logger. If the 256-entry worker queue fills up, the log reports how many actions were omitted.
