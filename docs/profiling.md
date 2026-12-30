# Profile Spectra and export the results

The `debug` preset builds Spectra with the [Tracy](https://github.com/wolfpld/tracy) client. Release builds do not contain it.

## Build and connect

1. Build the profiling version in its own folder:

   ```sh
   cmake -S . -B build-profiling -DPRESET_NAME=debug
   cmake --build build-profiling --config Debug --target Profiler_Standalone
   ```

   For timings close to a release, use `--config RelWithDebInfo` instead. The `! Crash app !` button only exists in `Debug`.

2. Download Tracy **0.15.1** from its [releases](https://github.com/wolfpld/tracy/releases/tag/v0.15.1). The version must match the client, or Tracy reports a protocol mismatch.
3. Start Spectra from `build-profiling/bin/Standalone/`, then open the Tracy profiler and connect to `127.0.0.1`. Data is recorded only while Tracy is connected.

The `Audio block` frames show one bar per audio block. The zones `Main chain`, `Signal path`, `Parallel paths`, `Load amp model`, `Load pedal model`, `Load cabinet IR`, and `Interface update` show where the time goes. The Messages window lists the log messages, with errors in red.

## Export

| Goal | In the Tracy window | On the command line |
| --- | --- | --- |
| Performance, errors, and logs in one file | Save the trace (`.tracy`) | `tracy-capture -a 127.0.0.1 -o spectra.tracy -s 10` |
| Performance as a table | Statistics, then Copy to clipboard | `tracy-csvexport spectra.tracy > spectra.csv` |
| Errors and logs as a table | Not available | `tracy-csvexport -m spectra.tracy > messages.csv` |

A `.tracy` file holds the computer's name and hardware. Read it before you attach it to a public issue.
