#pragma once

#include <JuceHeader.h>

#include "Logging.h"

// Troubleshooting logs of the application. Nothing is ever sent: the files stay on
// the computer until the user attaches one to an issue.
namespace Diagnostics {

// [AppData]/Spectra/Logs. Created on demand.
juce::File logDirectory();

// Shows the log folder in the system file explorer.
void openLogDirectory();

// Opens or closes the log file to match the settings page. Safe to call at any time
// from any thread but the audio one.
void applySettings();

// One log file per process, shared by every plugin instance in a host. The file
// opens with the first session and closes with the last.
class Session final {
   public:
    explicit Session(const juce::String& format);
    ~Session();

   private:
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Session)
};

// Do nothing when logs are off. Never call these from the audio thread.
Log::LogLevel level();
void write(Log::LogLevel level, Log::LogCategory category, const juce::String& message);
void info(Log::LogCategory category, const juce::String& message);
void warn(Log::LogCategory category, const juce::String& message);
void error(Log::LogCategory category, const juce::String& message);

// Replaces the user's home folder, which holds their name, with "~".
juce::String withoutHomeFolder(const juce::String& text);

// Deletes the oldest files matching the pattern until `keep` are left.
void pruneFiles(const juce::File& directory, const juce::String& pattern, int keep);

// Current log file, or an empty File when logs are off.
juce::File currentLogFile();

}  // namespace Diagnostics
