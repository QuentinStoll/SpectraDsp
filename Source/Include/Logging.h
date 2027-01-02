#pragma once
#include <JuceHeader.h>

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <string>

namespace Log {
enum class LogLevel { Trace,
                      Debug,
                      Info,
                      Warning,
                      Error,
                      Fatal,
                      Other };

enum class LogCategory { Init,
                         Dsp,
                         Io,
                         Ui,
                         Param,
                         Host,
                         Perf,
                         Other };

// Log helpers
const char* toString(LogLevel level) noexcept;
const char* toString(LogCategory category) noexcept;

// LogConfig
struct LogConfig {
    std::string name = "default";
    LogLevel logLevel = LogLevel::Info;
    bool showInUI = false;
    bool writeToFile = false;
    bool writeToDebug = true;
    bool writeToTracy = true;
    bool includeHardwareInfo = false;
    juce::File logDirectory;
    juce::File logFile;

    static LogConfig fromDefaultPath();
    static LogLevel applicationLevel();
    static LogConfig fromFile(const juce::File& file);
    static LogConfig fromDefaultConfigFile();
};

// Logger
class Logger final {
   public:
    explicit Logger(LogConfig config);
    ~Logger();

    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    void shutdown();
    bool isInitialised() const noexcept;
    const LogConfig& getConfig() const noexcept;
    void reloadConfig();

    void log(LogLevel level, LogCategory category, const juce::String& message);
    void trace(LogCategory category, const juce::String& message);
    void debug(LogCategory category, const juce::String& message);
    void info(LogCategory category, const juce::String& message);
    void warn(LogCategory category, const juce::String& message);
    void error(LogCategory category, const juce::String& message);
    void fatal(LogCategory category, const juce::String& message);

   private:
    void initialise();
    void writeSystemInfoHeader();
    void writeToFile(const juce::String& text);

    LogConfig config_;
    bool initialised_ = false;
    std::unique_ptr<juce::FileOutputStream> fileStream_;
};

enum class Event {
    InvalidState,
    BranchFailed,
    IrUnreadable,
    IrInvalid,
    AmpUnreadable,
    AmpInvalid,
    PresetMissing,
    PresetPartial,
    PresetLoaded,
    ProfileLoading,
    ProfileMissing,
    EngineUnavailable,
    ProfileOpenFailed,
    ProfileInvalid,
    StateRestored,
    MidiLooperMain,
    MidiLooperStop,
    MidiLooperUndo,
    MidiLooperClear,
    MidiTempo,
    CaptureStopped,
    ProfileLoaded,
    ModelRejected,
    IrRejected,
    PedalRejected,
    Count
};

class ApplicationLog {
   public:
    explicit ApplicationLog(juce::AudioProcessorValueTreeState& state);
    ~ApplicationLog();
    // Producers only publish flags. The message thread owns the file and formats the entries.
    void record(Event event) noexcept;
    void midiParameter(int index) noexcept;
    void audioReady(double sampleRate, int blockSize, int inputs, int outputs) noexcept;
    // Non-realtime actions only. Write on the message thread and queue on other threads.
    void action(LogLevel level, LogCategory category, const juce::String& message) const;
    void action(Event event);
    void flush(bool engineAvailable, bool closing = false);

   private:
    struct Activity;
    std::atomic<std::uint32_t> pending_{0};
    unsigned settingsRevision_ = 0;
    std::unique_ptr<Activity> activity_;
};

// LogRegistry
class LogRegistry final {
   public:
    static Logger& create(const std::string& name, LogConfig config);
    static Logger& get(const std::string& name);
    static Logger* find(const std::string& name) noexcept;
    static void shutdownAll();

   private:
    LogRegistry() = delete;
    static std::map<std::string, std::unique_ptr<Logger>> registry_;
};
}  // namespace Log
