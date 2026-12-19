#pragma once

#include <JuceHeader.h>

// Audio device policy for the standalone application.
namespace StandaloneAudio {

// Windows standalone builds with PROFILER_ENABLE_ASIO also expose Steinberg ASIO
// device types next to WASAPI (shared and exclusive). ASIO drivers such as Helix
// appear in Options > Audio/MIDI Settings when installed; only one ASIO client
// can usually open a given driver at a time.
//
// Windows only. WASAPI exclusive mode takes the whole output endpoint, so while
// Spectra runs no other application (YouTube in a browser, for instance) can
// play through that device. Spectra no longer starts in exclusive mode: when
// the saved audio setup uses it, the setup moves once to Windows shared mode,
// on the same devices at 48 kHz. Choosing exclusive mode again afterwards in
// Options > Audio/MIDI Settings is respected.
//
// Call from the message thread, once the standalone window exists. It does
// nothing in a plugin host, on other platforms, or when the setup is already
// shared.
void moveOffExclusiveMode();

// Samples the device reports as dropped since it was opened. -1 when the count
// is not available (a plugin host, or no device open).
int xRunCount();

// Standalone only: reopens the processor on the audio device with these buses
// (the FX send and return), so their channels reach the interface's jacks. A
// plugin host decides its buses itself: nothing happens there.
void applyBuses(juce::AudioProcessor& processor, const juce::AudioProcessor::BusesLayout& layout);

}  // namespace StandaloneAudio
