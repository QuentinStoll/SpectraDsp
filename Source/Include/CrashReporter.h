#pragma once

#include <JuceHeader.h>

// Crash reports of the standalone application. A plugin never installs this: the
// process belongs to the host, which has its own crash handling.
//
// On a crash the handler writes a short text file in the log folder, then starts
// Spectra again with a command line that only opens the crash window. Nothing is sent.
namespace CrashReporter {

// Prepares the next report and installs the handler. Call once, on the message thread.
void install();

// The report named on the command line, or an empty File for a normal start.
juce::File reportFromCommandLine(const juce::String& commandLine);

// New-issue page of the repository with the report filled in. The user reads it and
// decides whether to submit it.
juce::URL issueUrl(const juce::String& report);

// Text written at the top of every report. It names no user, computer, or folder.
juce::String reportHeader();

// Only for the developer button and for testing the handler.
[[noreturn]] void crashNow();

}  // namespace CrashReporter
