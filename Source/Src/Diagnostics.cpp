#include "Diagnostics.h"

#include <algorithm>
#include <memory>

#include "AppUpdate.h"
#include "SettingsPath.h"
#include "UiSettings.h"

namespace Diagnostics {
namespace {
constexpr int kKeptLogs = 20;
constexpr int kAllowed = 2;

// A profiling build sends the messages to Tracy even when no file is allowed.
#ifdef TRACY_ENABLE
constexpr bool kProfiling = true;
#else
constexpr bool kProfiling = false;
#endif

struct State {
    juce::CriticalSection lock;
    std::unique_ptr<Log::Logger> logger;
    juce::String format;
    int sessions = 0;
    bool writesFile = false;
    bool identifiable = false;
};

State& state() {
    static State instance;
    return instance;
}

// The caller holds the lock.
void closeLogger(State& current) {
    current.logger.reset();
}

// The caller holds the lock.
void openLogger(State& current) {
    Log::LogConfig config;
    config.name = "spectra";
    config.logLevel = Log::LogConfig::applicationLevel();
    config.includeHardwareInfo = current.identifiable;
    config.writeToFile = current.writesFile;
    if (current.writesFile) {
        const auto directory = logDirectory();
        pruneFiles(directory, "spectra-*.log", kKeptLogs - 1);
        config.logDirectory = directory;
        config.logFile = directory.getNonexistentChildFile(
            "spectra-" + juce::Time::getCurrentTime().formatted("%Y%m%d-%H%M%S"), ".log", false);
        if (config.logFile.create().failed()) {
            config.writeToFile = false;
            config.logFile = juce::File{};
            if (!kProfiling)
                return;
        } else {
            keepPrivate(config.logFile);
        }
    }

    current.logger = std::make_unique<Log::Logger>(std::move(config));
    if (!kProfiling && !current.logger->getConfig().writeToFile) {
        closeLogger(current);
        return;
    }
    current.logger->info(Log::LogCategory::Init, "Spectra " + AppUpdate::currentTag() + ", " + current.format);
}
}  // namespace

Log::LogLevel level() {
    auto& current = state();
    const juce::ScopedLock guard(current.lock);
    return current.logger ? current.logger->getConfig().logLevel : Log::LogLevel::Other;
}

void write(Log::LogLevel level, Log::LogCategory category, const juce::String& message) {
    auto& current = state();
    const juce::ScopedLock guard(current.lock);
    if (current.logger != nullptr && level >= current.logger->getConfig().logLevel) {
        current.logger->log(level, category, current.identifiable ? message : withoutHomeFolder(message));
    }
}

juce::File logDirectory() {
    const auto directory = getFileInSettingsFolder("Logs");
    directory.createDirectory();
    return directory;
}

void openLogDirectory() {
    logDirectory().startAsProcess();
}

void applySettings() {
    auto& current = state();
    const juce::ScopedLock guard(current.lock);
    const auto writesFile = UiSettings::loadTroubleshootingSetting() == kAllowed;
    const auto identifiable = writesFile && UiSettings::loadHardwareInfoSetting() == kAllowed;
    const auto wanted = current.sessions > 0 && (writesFile || kProfiling);
    if (wanted == (current.logger != nullptr) && writesFile == current.writesFile && identifiable == current.identifiable) {
        return;
    }

    // A new file, so a log written without identifiable data never gains any.
    closeLogger(current);
    current.writesFile = writesFile;
    current.identifiable = identifiable;
    if (wanted) {
        openLogger(current);
    }
}

Session::Session(const juce::String& format) {
    auto& current = state();
    {
        const juce::ScopedLock guard(current.lock);
        ++current.sessions;
        current.format = format;
    }
    applySettings();
}

Session::~Session() {
    auto& current = state();
    const juce::ScopedLock guard(current.lock);
    if (--current.sessions == 0) {
        closeLogger(current);
    }
}

void info(Log::LogCategory category, const juce::String& message) {
    write(Log::LogLevel::Info, category, message);
}

void warn(Log::LogCategory category, const juce::String& message) {
    write(Log::LogLevel::Warning, category, message);
}

void error(Log::LogCategory category, const juce::String& message) {
    write(Log::LogLevel::Error, category, message);
}

juce::String withoutHomeFolder(const juce::String& text) {
    const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory).getFullPathName();
    if (home.length() < 4) {
        return text;
    }
    return text.replace(home, "~", juce::File::areFileNamesCaseSensitive() == false);
}

void pruneFiles(const juce::File& directory, const juce::String& pattern, int keep) {
    auto files = directory.findChildFiles(juce::File::findFiles, false, pattern);
    // The names hold the date, so their order is the order of the sessions.
    std::sort(files.begin(), files.end(), [](const juce::File& left, const juce::File& right) {
        return left.getFileName() > right.getFileName();
    });
    for (int index = juce::jmax(0, keep); index < files.size(); ++index) {
        files.getReference(index).deleteFile();
    }
}

juce::File currentLogFile() {
    auto& current = state();
    const juce::ScopedLock guard(current.lock);
    return current.logger && current.logger->getConfig().writeToFile ? current.logger->getConfig().logFile : juce::File();
}

}  // namespace Diagnostics
