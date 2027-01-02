#include "Logging.h"

#include <simdjson.h>

#include <cstdint>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include "Components/NotificationBanner.h"
#include "Diagnostics.h"
#include "EqBandLayout.h"
#include "Fx/FxCatalog.h"
#include "SettingsPath.h"
#include "UiSettings.h"
#include "juce_core/juce_core.h"

#ifdef TRACY_ENABLE
#include <tracy/Tracy.hpp>
#endif

namespace Log {
const char* toString(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace:
            return "[Trace]";
        case LogLevel::Debug:
            return "[Debug]";
        case LogLevel::Info:
            return "[Info]";
        case LogLevel::Warning:
            return "[Warning]";
        case LogLevel::Error:
            return "[Error]";
        case LogLevel::Fatal:
            return "[Fatal]";
        default:
            return "[Other]";
    }
}

const char* toString(LogCategory category) noexcept {
    switch (category) {
        case LogCategory::Init:
            return "[Init]";
        case LogCategory::Dsp:
            return "[Dsp]";
        case LogCategory::Io:
            return "[Io]";
        case LogCategory::Ui:
            return "[Ui]";
        case LogCategory::Param:
            return "[Param]";
        case LogCategory::Host:
            return "[Host]";
        case LogCategory::Perf:
            return "[Perf]";
        default:
            return "[Other]";
    }
}

//  LogConfig factory methods
LogConfig LogConfig::fromDefaultPath() {
    return fromFile(getFileInSettingsFolder("log_settings.json"));
}

static LogConfig readConfig(const juce::File& file) {
    LogConfig config;  // defaults set in struct declaration
    if (!file.existsAsFile()) return config;

    juce::String jsonText = file.loadFileAsString();
    if (jsonText.isEmpty()) return config;

    simdjson::dom::parser parser;
    simdjson::dom::element root;
    auto error =
        parser.parse(jsonText.toRawUTF8(), jsonText.getNumBytesAsUTF8())
            .get(root);
    if (error) return config;
    // name
    std::string_view name;
    if (root["name"].get(name) == simdjson::SUCCESS)
        config.name = std::string(name);
    // log_level
    std::string_view _logLevel;
    if (root["log_level"].get(_logLevel) == simdjson::SUCCESS) {
        if (_logLevel == "Trace") {
            config.logLevel = LogLevel::Trace;
        } else if (_logLevel == "Debug") {
            config.logLevel = LogLevel::Debug;
        } else if (_logLevel == "Info") {
            config.logLevel = LogLevel::Info;
        } else if (_logLevel == "Warning") {
            config.logLevel = LogLevel::Warning;
        } else if (_logLevel == "Error") {
            config.logLevel = LogLevel::Error;
        } else if (_logLevel == "Fatal") {
            config.logLevel = LogLevel::Fatal;
        }
    }
    // show_in_ui
    bool showInUI = false;
    if (root["show_in_ui"].get(showInUI) == simdjson::SUCCESS)
        config.showInUI = showInUI;
    // write_to_file
    bool writeToFile = false;
    if (root["write_to_file"].get(writeToFile) == simdjson::SUCCESS)
        config.writeToFile = writeToFile;
    // write_to_debug
    bool writeToDebug = true;
    if (root["write_to_debug"].get(writeToDebug) == simdjson::SUCCESS)
        config.writeToDebug = writeToDebug;
    // write_to_tracy
    bool writeToTracy = true;
    if (root["write_to_tracy"].get(writeToTracy) == simdjson::SUCCESS)
        config.writeToTracy = writeToTracy;
    // log_directory
    std::string_view logDirectory;
    if (root["log_directory"].get(logDirectory) == simdjson::SUCCESS) {
        std::string logDirectoryStr = std::string(logDirectory);
        juce::File dir(logDirectoryStr);
        if (dir.isDirectory())
            config.logDirectory = dir;
    }
    return config;
}

LogLevel LogConfig::applicationLevel() {
    return readConfig(getFileInSettingsFolder("log_settings.json")).logLevel;
}

LogConfig LogConfig::fromFile(const juce::File& file) {
    auto config = readConfig(file);
    // Derive log file path from directory
    if (config.writeToFile && config.logDirectory.exists()) {
        juce::Time now = juce::Time::getCurrentTime();
        juce::String dateStr = now.formatted("%Y%m%d");
        juce::String timeStr = now.formatted("%H%M%S");
        juce::String fileName = dateStr + "-" + timeStr + "-" + config.name + ".log";
        config.logFile = config.logDirectory.getChildFile(fileName);
        if (!config.logFile.existsAsFile()) {
            if (!config.logFile.create().wasOk()) {
                config.logFile = juce::File();
                config.writeToFile = false;
            }
        }
    }

    return config;
}

LogConfig LogConfig::fromDefaultConfigFile() {
    return fromFile(getFileInSettingsFolder("log_settings_defaults.json"));
}

namespace {
#ifdef TRACY_ENABLE
// Colors shown in the Tracy "Messages" pane so severity is visible at a glance.
uint32_t tracyColorForLevel(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace:
            return 0x808080;  // grey
        case LogLevel::Debug:
            return 0x1E90FF;  // dodger blue
        case LogLevel::Info:
            return 0x2ECC71;  // green
        case LogLevel::Warning:
            return 0xF1C40F;  // yellow
        case LogLevel::Error:
            return 0xE74C3C;  // red
        case LogLevel::Fatal:
            return 0xFF00FF;  // magenta
        default:
            return 0xFFFFFF;  // white
    }
}
#endif

// Maps a LogLevel to a NotificationBanner::Type. Trace/Debug/Other have no
// sensible popup equivalent and are intentionally skipped (returns false)
// so routine/verbose logging doesn't spam the UI.
bool notificationTypeForLevel(LogLevel level, NotificationBanner::Type& outType) noexcept {
    switch (level) {
        case LogLevel::Info:
            outType = NotificationBanner::Type::Info;
            return true;
        case LogLevel::Warning:
            outType = NotificationBanner::Type::Warning;
            return true;
        case LogLevel::Error:
        case LogLevel::Fatal:
            outType = NotificationBanner::Type::Error;
            return true;
        default:
            return false;
    }
}
}  // namespace

//  LogRegistry
std::map<std::string, std::unique_ptr<Logger>> LogRegistry::registry_;

Logger& LogRegistry::create(const std::string& name, LogConfig config) {
    if (registry_.count(name))
        throw std::runtime_error("Logger '" + name + "' already exists. Use LogRegistry::get() instead.");

    config.name = name;
    auto instance = std::make_unique<Logger>(std::move(config));
    Logger& ref = *instance;
    registry_.emplace(name, std::move(instance));
    return ref;
}

Logger& LogRegistry::get(const std::string& name) {
    auto it = registry_.find(name);
    if (it == registry_.end())
        throw std::out_of_range("Logger '" + name + "' not found. Call LogRegistry::create() first.");
    return *it->second;
}

Logger* LogRegistry::find(const std::string& name) noexcept {
    auto it = registry_.find(name);
    return (it != registry_.end()) ? it->second.get() : nullptr;
}

void LogRegistry::shutdownAll() {
    for (auto& [name, instance] : registry_)
        instance->shutdown();
    registry_.clear();
}

//  Logger instance
Logger::Logger(LogConfig config)
    : config_(std::move(config)) {
    initialise();
}

Logger::~Logger() {
    shutdown();
}

void Logger::initialise() {
    if (initialised_) return;

    if (config_.writeToFile) {
        if (!config_.logFile.existsAsFile())
            config_.logFile.create();
        fileStream_ = std::make_unique<juce::FileOutputStream>(config_.logFile);
        if (fileStream_->failedToOpen()) {
            fileStream_.reset();
            config_.writeToFile = false;
        }
    }

    initialised_ = true;
    if (fileStream_ != nullptr && config_.includeHardwareInfo)
        writeSystemInfoHeader();

    info(LogCategory::Init, "Logger '" + juce::String(config_.name) + "' initialised");
    if (fileStream_ != nullptr)
        info(LogCategory::Init, "Writing to file: " + config_.logFile.getFileName());
}

void Logger::writeSystemInfoHeader() {
    if (!fileStream_) return;

    juce::String header;
    header << "==== Session Info ====" << "\n"
           << "Logger:          " << config_.name << "\n"
           << "Started:         " << juce::Time::getCurrentTime().toString(true, true) << "\n"
           << "OS:              " << juce::SystemStats::getOperatingSystemName() << "\n"
           << "Device:          " << juce::SystemStats::getDeviceDescription() << "\n"
           << "CPU:             " << juce::SystemStats::getCpuVendor() << " "
           << juce::SystemStats::getCpuModel() << " ("
           << juce::SystemStats::getNumPhysicalCpus() << " cores / "
           << juce::SystemStats::getNumCpus() << " logical, "
           << juce::SystemStats::getCpuSpeedInMegahertz() << " MHz)\n"
           << "RAM:             " << juce::SystemStats::getMemorySizeInMegabytes() << " MB\n"
           << "---- Config ----" << "\n"
           << "Log level:       " << Log::toString(config_.logLevel) << "\n"
           << "Show in UI:      " << (config_.showInUI ? "true" : "false") << "\n"
           << "Write to file:   " << (config_.writeToFile ? "true" : "false") << "\n"
           << "Write to debug:  " << (config_.writeToDebug ? "true" : "false") << "\n"
           << "Write to tracy:  " << (config_.writeToTracy ? "true" : "false") << "\n"
           << "=======================" << "\n";

    writeToFile(header);
}

void Logger::writeToFile(const juce::String& text) {
    const auto written = fileStream_->writeText(text, false, false, nullptr);
    fileStream_->flush();
    if (!written || fileStream_->getStatus().failed()) {
        fileStream_.reset();
        config_.writeToFile = false;
    }
}

void Logger::shutdown() {
    if (!initialised_) return;

    info(LogCategory::Init, "Logger '" + juce::String(config_.name) + "' shutdown");
    fileStream_.reset();
    initialised_ = false;
}

bool Logger::isInitialised() const noexcept {
    return initialised_;
}

const LogConfig& Logger::getConfig() const noexcept {
    return config_;
}

void Logger::reloadConfig() {
    shutdown();
    config_ = LogConfig::fromDefaultPath();
    initialise();
}

void Logger::log(LogLevel level, LogCategory category, const juce::String& message) {
    if (!initialised_) return;
    if (level < config_.logLevel) return;

    juce::String line;
    line << "[" << juce::Time::getCurrentTime().toString(true, true) << "] "
         << "[" << config_.name << "] "
         << Log::toString(level) << " " << Log::toString(category) << " " << message;

#if JUCE_DEBUG
    if (config_.writeToDebug)
        DBG(line);
#endif

    if (fileStream_)
        writeToFile(line + "\n");

#ifdef TRACY_ENABLE
    if (config_.writeToTracy) {
        TracyMessageC(line.toRawUTF8(), static_cast<size_t>(line.getNumBytesAsUTF8()),
                      tracyColorForLevel(level));
    }
#endif

    if (config_.showInUI) {
        NotificationBanner::Type notifType;
        NotificationBanner Banner;
        if (notificationTypeForLevel(level, notifType))
            Banner.showMessage(message, notifType, 5000);
    }
}

void Logger::trace(LogCategory c, const juce::String& m) {
    log(LogLevel::Trace, c, m);
}
void Logger::debug(LogCategory c, const juce::String& m) {
    log(LogLevel::Debug, c, m);
}
void Logger::info(LogCategory c, const juce::String& m) {
    log(LogLevel::Info, c, m);
}
void Logger::warn(LogCategory c, const juce::String& m) {
    log(LogLevel::Warning, c, m);
}
void Logger::error(LogCategory c, const juce::String& m) {
    log(LogLevel::Error, c, m);
}
void Logger::fatal(LogCategory c, const juce::String& m) {
    log(LogLevel::Fatal, c, m);
}

namespace {
struct Diagnostic {
    LogLevel level;
    LogCategory category;
    const char* message;
};

constexpr Diagnostic diagnostics[] = {
    {LogLevel::Warning, LogCategory::Host, "Invalid saved state rejected. Restore a valid project or preset."},
    {LogLevel::Error, LogCategory::Dsp, "Parallel path B failed and was muted for this block."},
    {LogLevel::Error, LogCategory::Io, "IR file missing, unreadable or too large. Check the file and permissions."},
    {LogLevel::Error, LogCategory::Io, "IR rejected. Select a valid WAV, AIFF or FLAC impulse response."},
    {LogLevel::Error, LogCategory::Io, "Amp file missing, unreadable or too large. Check the file and permissions."},
    {LogLevel::Error, LogCategory::Io, "Amp model rejected. Select a compatible NAM or RTNeural model."},
    {LogLevel::Error, LogCategory::Io, "Preset not found. Refresh the preset list."},
    {LogLevel::Warning, LogCategory::Io, "Preset applied with unavailable sounds. Restore the captures and reload."},
    {LogLevel::Info, LogCategory::Io, "Preset applied."},
    {LogLevel::Info, LogCategory::Io, "Loading Library profile."},
    {LogLevel::Warning, LogCategory::Io, "Profile missing or unreadable. Download it from the Library."},
    {LogLevel::Warning, LogCategory::Init, "Spectra engine unavailable. Reinstall Spectra for encrypted profiles."},
    {LogLevel::Error, LogCategory::Io, "Profile could not be opened. Check your account and download it again."},
    {LogLevel::Error, LogCategory::Io, "Invalid profile data. Download the profile again from the Library."},
    {LogLevel::Info, LogCategory::Host, "Host state restored."},
    {LogLevel::Info, LogCategory::Host, "MIDI looper: record, play or overdub."},
    {LogLevel::Info, LogCategory::Host, "MIDI looper: stop."},
    {LogLevel::Info, LogCategory::Host, "MIDI looper: undo."},
    {LogLevel::Info, LogCategory::Host, "MIDI looper: clear."},
    {LogLevel::Info, LogCategory::Host, "MIDI tap tempo updated."},
    {LogLevel::Info, LogCategory::Io, "Amp/pedal capture stopped."},
    {LogLevel::Info, LogCategory::Io, "Library profile loaded."},
    {LogLevel::Error, LogCategory::Io, "Amp model data rejected. Check model format and dimensions."},
    {LogLevel::Error, LogCategory::Io, "IR data rejected. Check format and length."},
    {LogLevel::Error, LogCategory::Io, "Pedal model data rejected. Check model format and dimensions."},
};
static_assert(std::size(diagnostics) == static_cast<size_t>(Event::Count));
static_assert(std::size(diagnostics) <= 32);
static_assert(std::atomic<std::uint32_t>::is_always_lock_free);

}  // namespace

struct ApplicationLog::Activity final : juce::AudioProcessorParameter::Listener {
    struct Change {
        float initial;
        float final;
    };
    static_assert(std::atomic<Change>::is_always_lock_free);
    static_assert(std::atomic<float>::is_always_lock_free);

    struct Parameter {
        juce::RangedAudioParameter* control = nullptr;
        juce::String label;
        juce::String unit;
        std::atomic<float> initial{-1.0f};
        std::atomic<Change> completed{Change{-1.0f, -1.0f}};
        std::atomic<float> midiInitial{-1.0f};
        std::atomic<Change> midiChange{Change{-1.0f, -1.0f}};
        std::atomic<std::uint32_t> midiRevision{0};
        std::uint32_t lastMidiRevision = 0;
        std::uint32_t lastMidiTime = 0;
        bool discrete = false;
        std::atomic<bool> silent{false};
    };
    struct Entry {
        LogLevel level;
        LogCategory category;
        juce::String message;
    };

    explicit Activity(juce::AudioProcessorValueTreeState& state)
        : count(state.processor.getParameters().size()), parameters(std::make_unique<Parameter[]>(count)) {
        for (int i = 0; i < count; ++i) {
            auto& param = parameters[i];
            param.control = dynamic_cast<juce::RangedAudioParameter*>(state.processor.getParameters()[i]);
            if (!param.control)
                continue;
            const auto id = param.control->getParameterID();
            param.label = param.control->getName(80);
            param.unit = param.control->getLabel();
            param.discrete = param.control->isDiscrete();
            if (id == "isMute")
                mute = i;
            if (id == "master")
                master = i;
            if (id == "master" || id == "pedalTone" || id == "conditionAmount" || id.endsWith("Pan"))
                param.unit = "%";
            else if (id == "tempo")
                param.unit = "BPM";
            else if (id == "noiseDecay")
                param.unit = "ms";
            else if (id == "cabLowCut" || id.endsWith("Freq"))
                param.unit = "Hz";
            else if (id == "gain" || id == "input" || id == "output" || id == "noise" || id.endsWith("Level"))
                param.unit = "dB";
            for (const auto& band : EqBands::specs)
                if (id == band.gainId)
                    param.unit = "dB";
            param.control->addListener(this);
        }
        for (int i = 0; i < Fx::moduleCount(); ++i) {
            const auto& module = Fx::moduleAt(i);
            for (int j = 0; j < module.paramCount; ++j) {
                const auto& spec = module.params[j];
                if (auto* control = state.getParameter(spec.id)) {
                    auto& param = parameters[control->getParameterIndex()];
                    param.label = juce::String(module.name) + " / " + spec.label;
                    param.unit = spec.suffix != nullptr ? spec.suffix : "";
                }
            }
        }
    }

    ~Activity() override {
        for (int i = 0; i < count; ++i)
            if (parameters[i].control)
                parameters[i].control->removeListener(this);
    }

    void parameterGestureChanged(int index, bool starting) override {
        if (threshold.load(std::memory_order_relaxed) > LogLevel::Info)
            return;
        auto& param = parameters[index];
        const auto value = param.control->getValue();
        if (starting) {
            param.initial.store(value, std::memory_order_relaxed);
        } else {
            const auto before = param.initial.exchange(-1.0f, std::memory_order_relaxed);
            if (before >= 0.0f && value != before && index != mute &&
                (param.discrete || threshold.load(std::memory_order_relaxed) <= LogLevel::Debug)) {
                param.completed.store({before, value}, std::memory_order_relaxed);
                dirty.store(true, std::memory_order_release);
            }
        }
    }

    void parameterValueChanged(int index, float value) override {
        auto& param = parameters[index];
        const auto midiInitial = param.midiInitial.exchange(-1.0f, std::memory_order_relaxed);
        const bool midi = midiInitial >= 0.0f;
        if (threshold.load(std::memory_order_relaxed) > LogLevel::Info)
            return;
        if (index == mute) {
            const auto source = midi ? 2 : param.initial.load(std::memory_order_relaxed) >= 0.0f ? 1
                                                                                                 : 0;
            const bool muted = value >= 0.5f;
            if (param.silent.exchange(muted, std::memory_order_relaxed) != muted)
                muteChange.store(muted ? source + 1 : -source - 1, std::memory_order_relaxed);
        } else if (index == master) {
            const bool silent = value <= 0.0f;
            if (param.silent.exchange(silent, std::memory_order_relaxed) != silent)
                volumeChange.store(silent ? 1 : -1, std::memory_order_relaxed);
        }
        if (midi && index != mute && (param.discrete || threshold.load(std::memory_order_relaxed) <= LogLevel::Debug)) {
            const auto previous = param.midiChange.load(std::memory_order_relaxed);
            param.midiChange.store({previous.initial >= 0.0f ? previous.initial : midiInitial, value},
                                   std::memory_order_relaxed);
            param.midiRevision.fetch_add(1, std::memory_order_release);
            dirty.store(true, std::memory_order_release);
        }
    }

    void writeParameter(const Parameter& param, Change change, bool midi) {
        if (change.initial < 0.0f || change.initial == change.final)
            return;
        const auto level = param.discrete ? LogLevel::Info : LogLevel::Debug;
        if (level < threshold.load(std::memory_order_relaxed))
            return;
        const auto before = param.control->getText(change.initial, 32);
        const auto after = param.control->getText(change.final, 32);
        Diagnostics::write(level, LogCategory::Param, param.label + ": " + before + " -> " + after + (param.unit.isEmpty() ? "" : " " + param.unit) + (midi ? " (MIDI)" : ""));
    }

    void flushParameters(bool closing) {
        if (const auto change = muteChange.exchange(0)) {
            const auto* source = std::abs(change) == 3 ? " (MIDI)" : std::abs(change) == 2 ? " (gesture)"
                                                                                           : "";
            Diagnostics::info(LogCategory::Param, juce::String(change > 0 ? "Mute on" : "Mute off") + source);
        }
        if (const auto change = volumeChange.exchange(0))
            Diagnostics::info(LogCategory::Param, change > 0 ? "Master volume reached zero." : "Master volume restored above zero.");
        if (!dirty.exchange(false, std::memory_order_acquire))
            return;
        const auto now = juce::Time::getMillisecondCounter();
        for (int i = 0; i < count; ++i) {
            auto& param = parameters[i];
            writeParameter(param, param.completed.exchange({-1.0f, -1.0f}, std::memory_order_relaxed), false);
            if (param.midiChange.load(std::memory_order_relaxed).initial < 0.0f)
                continue;
            // Expression pedals have no gesture end. Wait for a pause in the controller stream.
            const auto revision = param.midiRevision.load(std::memory_order_acquire);
            if (revision != param.lastMidiRevision) {
                param.lastMidiRevision = revision;
                param.lastMidiTime = now;
            }
            if (!closing && !param.discrete && now - param.lastMidiTime < 150) {
                dirty.store(true, std::memory_order_relaxed);
                continue;
            }
            writeParameter(param, param.midiChange.exchange({-1.0f, -1.0f}, std::memory_order_relaxed), true);
        }
    }

    void flushActions() {
        std::vector<Entry> pending;
        int omitted;
        {
            const juce::ScopedLock guard(lock);
            pending.swap(actions);
            omitted = std::exchange(dropped, 0);
        }
        for (const auto& entry : pending)
            Diagnostics::write(entry.level, entry.category, entry.message);
        if (omitted > 0)
            Diagnostics::warn(LogCategory::Perf, juce::String(omitted) + " actions omitted during a burst.");
    }

    int count;
    std::atomic<bool> dirty{false};
    int mute = -1;
    int master = -1;
    std::unique_ptr<Parameter[]> parameters;
    std::atomic<int> muteChange{0};
    std::atomic<int> volumeChange{0};
    std::atomic<LogLevel> threshold{LogLevel::Other};
    std::atomic<double> sampleRate{0.0};
    std::atomic<int> blockSize{0};
    std::atomic<int> inputs{0};
    std::atomic<int> outputs{0};
    std::atomic<bool> prepared{false};
    juce::CriticalSection lock;
    std::vector<Entry> actions;
    int dropped = 0;
};

ApplicationLog::ApplicationLog(juce::AudioProcessorValueTreeState& state)
    : activity_(std::make_unique<Activity>(state)) {}

ApplicationLog::~ApplicationLog() = default;

void ApplicationLog::audioReady(double sampleRate, int blockSize, int inputs, int outputs) noexcept {
    static_assert(std::atomic<double>::is_always_lock_free);
    if (activity_->threshold.load(std::memory_order_relaxed) > LogLevel::Info)
        return;
    activity_->sampleRate.store(sampleRate, std::memory_order_relaxed);
    activity_->blockSize.store(blockSize, std::memory_order_relaxed);
    activity_->inputs.store(inputs, std::memory_order_relaxed);
    activity_->outputs.store(outputs, std::memory_order_relaxed);
    activity_->prepared.store(true, std::memory_order_release);
}

void ApplicationLog::midiParameter(int index) noexcept {
    if (index < 0 || index >= activity_->count || activity_->threshold.load(std::memory_order_relaxed) > LogLevel::Info)
        return;
    auto& param = activity_->parameters[index];
    param.midiInitial.store(param.control->getValue(), std::memory_order_relaxed);
}

void ApplicationLog::action(LogLevel level, LogCategory category, const juce::String& message) const {
    if (level < activity_->threshold.load(std::memory_order_relaxed))
        return;
    // Record the operation before it can fail, preserving earlier worker messages.
    if (const auto* manager = juce::MessageManager::getInstanceWithoutCreating(); manager && manager->isThisTheMessageThread()) {
        activity_->flushActions();
        Diagnostics::write(level, category, message);
        return;
    }
    const juce::ScopedLock lock(activity_->lock);
    if (level < activity_->threshold.load(std::memory_order_relaxed))
        return;
    if (activity_->actions.size() < 256)
        activity_->actions.push_back({level, category, message});
    else
        ++activity_->dropped;
}

void ApplicationLog::action(Event event) {
    const auto& diagnostic = diagnostics[static_cast<size_t>(event)];
    action(diagnostic.level, diagnostic.category, diagnostic.message);
}

void ApplicationLog::record(Event event) noexcept {
    pending_.fetch_or(1u << static_cast<unsigned>(event), std::memory_order_relaxed);
}

void ApplicationLog::flush(bool engineAvailable, bool closing) {
    const auto revision = UiSettings::loggingRevision();
    if (settingsRevision_ != revision) {
        settingsRevision_ = revision;
        Diagnostics::applySettings();
        const auto level = Diagnostics::level();
        const auto previous = activity_->threshold.exchange(level);
        if (previous == LogLevel::Other || level == LogLevel::Other) {
            pending_.store(0, std::memory_order_relaxed);
            activity_->prepared.store(false);
            activity_->volumeChange.store(0);
            activity_->muteChange.store(0);
            for (int i = 0; i < activity_->count; ++i) {
                auto& param = activity_->parameters[i];
                param.initial.store(-1.0f);
                param.completed.store({-1.0f, -1.0f});
                param.midiChange.store({-1.0f, -1.0f});
                if (i == activity_->mute || i == activity_->master)
                    param.silent.store(i == activity_->mute ? param.control->getValue() >= 0.5f : param.control->getValue() <= 0.0f);
            }
        }
        if (level == LogLevel::Other) {
            const juce::ScopedLock lock(activity_->lock);
            activity_->actions.clear();
            activity_->dropped = 0;
        }
        if (level != LogLevel::Other && !engineAvailable)
            record(Event::EngineUnavailable);
    }

    if (activity_->threshold.load(std::memory_order_relaxed) == LogLevel::Other)
        return;
    if (activity_->prepared.exchange(false, std::memory_order_acquire)) {
        Diagnostics::info(LogCategory::Dsp, "Audio ready: " + juce::String(activity_->sampleRate.load(), 0) +
                                                " Hz, blocks of " + juce::String(activity_->blockSize.load()) +
                                                " samples, " + juce::String(activity_->inputs.load()) + " in, " +
                                                juce::String(activity_->outputs.load()) + " out");
    }
    activity_->flushActions();
    activity_->flushParameters(closing);
    const auto events = pending_.exchange(0, std::memory_order_relaxed);
    for (size_t i = 0; i < std::size(diagnostics); ++i) {
        if ((events & (1u << i)) != 0) {
            const auto& diagnostic = diagnostics[i];
            Diagnostics::write(diagnostic.level, diagnostic.category, diagnostic.message);
        }
    }
}
}  // namespace Log
