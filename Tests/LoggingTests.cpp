#include <JuceHeader.h>

#include <thread>

#include "Diagnostics.h"
#include "Logging.h"
#include "PluginProcessor.h"
#include "SettingsPath.h"
#include "TestRunner.h"
#include "UiSettings.h"

class LoggingUnitTests : public juce::UnitTest {
   public:
    LoggingUnitTests() : juce::UnitTest("Logging", "Profiler") {}

    void runTest() override {
        runCase("create and find logger", [this] { testCreateAndFind(); });
        runCase("duplicate create throws", [this] { testDuplicateCreateThrows(); });
        runCase("get non-existent throws", [this] { testGetNonExistentThrows(); });
        runCase("format log labels", [this] { testLogLabels(); });
        runCase("parse config and write log file", [this] { testLogConfigFromFileAndFileLogging(); });
        runCase("application logging and audio isolation", [this] { testApplicationLogging(); });
        runCase("application actions and parameter gestures", [this] { testActions(); });
    }

   private:
    template <typename Fn>
    void runCase(const juce::String& name, Fn&& fn) {
        if (!profiler_tests::requestedTestCase.isEmpty() && profiler_tests::requestedTestCase != name)
            return;
        beginTest(name);
        fn();
    }

    void testCreateAndFind() {
        Log::LogRegistry::shutdownAll();

        Log::LogConfig cfg;
        cfg.writeToFile = false;
        cfg.writeToDebug = false;
        cfg.writeToTracy = false;
        cfg.showInUI = false;

        auto& logger = Log::LogRegistry::create("unit_test_logger", cfg);
        expect(Log::LogRegistry::find("unit_test_logger") != nullptr, "Logger should be findable after create");
        expect(&Log::LogRegistry::get("unit_test_logger") == &logger, "get() should return the created instance");
        expect(logger.isInitialised(), "Logger should be initialised after create");

        Log::LogRegistry::shutdownAll();
        expect(Log::LogRegistry::find("unit_test_logger") == nullptr, "Logger should be removed after shutdownAll");
    }

    void testDuplicateCreateThrows() {
        Log::LogRegistry::shutdownAll();

        Log::LogConfig cfg;
        cfg.writeToFile = false;
        cfg.writeToDebug = false;
        cfg.writeToTracy = false;

        Log::LogRegistry::create("dup_logger", cfg);

        bool threw = false;
        try {
            Log::LogRegistry::create("dup_logger", cfg);
        } catch (const std::runtime_error&) {
            threw = true;
        }

        expect(threw, "Creating a logger with an existing name should throw runtime_error");
        Log::LogRegistry::shutdownAll();
    }

    void testGetNonExistentThrows() {
        Log::LogRegistry::shutdownAll();

        bool threw = false;
        try {
            (void)Log::LogRegistry::get("no_such_logger");
        } catch (const std::out_of_range&) {
            threw = true;
        }

        expect(threw, "get() for a non-existent logger should throw out_of_range");
    }

    void testLogLabels() {
        expectEquals(juce::String(Log::toString(Log::LogLevel::Trace)), juce::String("[Trace]"));
        expectEquals(juce::String(Log::toString(Log::LogLevel::Debug)), juce::String("[Debug]"));
        expectEquals(juce::String(Log::toString(Log::LogLevel::Info)), juce::String("[Info]"));
        expectEquals(juce::String(Log::toString(Log::LogLevel::Warning)), juce::String("[Warning]"));
        expectEquals(juce::String(Log::toString(Log::LogLevel::Error)), juce::String("[Error]"));
        expectEquals(juce::String(Log::toString(Log::LogLevel::Fatal)), juce::String("[Fatal]"));
        expectEquals(juce::String(Log::toString(Log::LogLevel::Other)), juce::String("[Other]"));

        expectEquals(juce::String(Log::toString(Log::LogCategory::Init)), juce::String("[Init]"));
        expectEquals(juce::String(Log::toString(Log::LogCategory::Dsp)), juce::String("[Dsp]"));
        expectEquals(juce::String(Log::toString(Log::LogCategory::Io)), juce::String("[Io]"));
        expectEquals(juce::String(Log::toString(Log::LogCategory::Ui)), juce::String("[Ui]"));
        expectEquals(juce::String(Log::toString(Log::LogCategory::Param)), juce::String("[Param]"));
        expectEquals(juce::String(Log::toString(Log::LogCategory::Host)), juce::String("[Host]"));
        expectEquals(juce::String(Log::toString(Log::LogCategory::Perf)), juce::String("[Perf]"));
        expectEquals(juce::String(Log::toString(Log::LogCategory::Other)), juce::String("[Other]"));
    }

    void testActions() {
        const auto settings = getFileInSettingsFolder("ui_settings.json");
        const auto config = getFileInSettingsFolder("log_settings.json");
        const auto originalSettings = settings.loadFileAsString();
        const auto originalConfig = config.loadFileAsString();
        const auto logs = getFileInSettingsFolder("Logs");
        const auto existing = logs.findChildFiles(juce::File::findFiles, false, "*.log");
        UiSettings::saveTroubleshootingSetting(2);
        UiSettings::saveHardwareInfoSetting(1);
        for (const auto* level : {"Info", "Debug"}) {
            const auto prior = logs.findChildFiles(juce::File::findFiles, false, "*.log");
            const bool debug = juce::String(level) == "Debug";
            expect(config.replaceWithText(juce::String("{\"log_level\":\"") + level + "\"}"));
            ProfilerAudioProcessor processor;
            auto files = logs.findChildFiles(juce::File::findFiles, false, "*.log");
            files.removeValuesIn(prior);
            expectEquals(files.size(), 1);
            if (files.size() != 1)
                break;
            const auto file = files[0];
            const auto before = file.loadFileAsString();
            std::thread worker([&processor] {
                processor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Worker action.");
            });
            worker.join();
            expect(file.loadFileAsString() == before, "Worker actions must wait for the message thread");
            processor.placeChainStage(SignalChain::Stage::Amp, 1);
            processor.swapChainSlots(1, 3);
            processor.toggleChainSlotBypass(3);
            processor.clearChainSlot(3);
            processor.placeChainStage(SignalChain::Stage::Amp, 0);
            SignalChain::ForkGraph graph;
            SignalChain::Bifurcation fork;
            fork.splitGap = 2;
            fork.mergeGap = 4;
            fork.laneB[0] = SignalChain::Stage::Cab;
            graph.forks.push_back(fork);
            processor.setForkGraph(graph);
            const auto pathSlot = SignalChain::pathBSlotForIndex(0);
            processor.placeChainStage(SignalChain::Stage::Eq, pathSlot);
            processor.clearChainSlot(pathSlot);
            processor.storeScene(0);
            expect(processor.recallScene(0));
            expect(!processor.beginIrCapture(nullptr));
            expect(!processor.beginAmpCapture({}, nullptr));
            expect(!processor.applyPreset(-1));
            processor.setOutputRouting(1);
            auto* gain = processor._apvts.getParameter("gain");
            gain->beginChangeGesture();
            for (float db : {1.0f, 2.0f, 3.0f})
                gain->setValueNotifyingHost(gain->convertTo0to1(db));
            gain->endChangeGesture();
            auto* mute = processor._apvts.getParameter("isMute");
            mute->setValueNotifyingHost(1.0f);
            processor._apvts.getParameter("master")->setValueNotifyingHost(0.0f);
            const auto immediate = file.loadFileAsString();
            expect(immediate.contains("Worker action."));
            expect(immediate.indexOf("Worker action.") < immediate.indexOf("Added AMP at A1"));
            expect(immediate.contains("Loading preset."));
            expect(!immediate.contains("Mute on"), "Parameter changes must wait for the timer");
            processor.handleStageEvents();
            mute->setValueNotifyingHost(0.0f);
            processor.handleStageEvents();
            processor.prepareToPlay(48000.0, 256);
            StageControl::Mapping mapping;
            mapping.controller = 12;
            mapping.parameterId = "isMute";
            processor.getMidiMap().add(mapping);
            juce::AudioBuffer<float> buffer(2, 256);
            buffer.clear();
            juce::MidiBuffer midi;
            midi.addEvent(juce::MidiMessage::controllerEvent(1, 12, 127), 0);
            const auto beforeMidi = file.loadFileAsString();
            processor.processBlock(buffer, midi);
            expect(file.loadFileAsString() == beforeMidi);
            processor.handleStageEvents();
            const auto text = file.loadFileAsString();
            expect(text.contains("Added AMP at A1"));
            expect(text.contains("Moved AMP from A1 to A3"));
            expect(text.contains("Bypassed AMP at A3"));
            expect(text.contains("Removed AMP from A3"));
            expect(text.contains("Replaced CAB with EQ at B3"));
            expect(text.contains("Removed EQ from B3"));
            expect(text.contains("[Warning] [Ui] Block placement rejected"));
            expect(text.contains("Scene 1 saved"));
            expect(text.contains("Scene 1 recalled"));
            expect(text.contains("IR capture could not start"));
            expect(text.contains("Amp/pedal capture could not start"));
            expect(text.contains("Loading preset"));
            expect(text.indexOf("Loading preset") < text.indexOf("Preset not found"));
            expect(text.contains("Output routing"));
            expect(text.contains("Mute on"));
            expect(text.contains("Mute off"));
            expect(text.contains("Mute on (MIDI)"));
            expect(text.contains("Master volume reached zero"));
            expect(text.contains("Gain: 0.0 -> 3.0 dB") == debug);
            expect(text.indexOf("Gain:") == text.lastIndexOf("Gain:"));
            expect(!text.contains("Gain: 0.0 -> 1.0"));
            expect(!text.contains("Gain: 0.0 -> 2.0"));
            processor.clearAllChainBlocks();
            if (debug) {
                mapping.controller = 13;
                mapping.parameterId = "gain";
                processor.getMidiMap().add(mapping);
                midi.addEvent(juce::MidiMessage::controllerEvent(1, 13, 127), 0);
                processor.processBlock(buffer, midi);
                processor.handleStageEvents();
                expect(!file.loadFileAsString().contains("Gain: 3.0 -> 12.0 dB (MIDI)"));
            }
        }
        auto files = logs.findChildFiles(juce::File::findFiles, false, "*.log");
        files.removeValuesIn(existing);
        int midiFinalValues = 0;
        for (const auto& file : files)
            if (file.loadFileAsString().contains("Gain: 3.0 -> 12.0 dB (MIDI)"))
                ++midiFinalValues;
        expectEquals(midiFinalValues, 1, "The last MIDI movement must be saved on shutdown");
        {
            ProfilerAudioProcessor processor;
            processor.storeScene(0);
            std::thread worker([&processor] {
                processor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Pending worker action.");
            });
            worker.join();
            UiSettings::saveTroubleshootingSetting(1);
            processor.handleStageEvents();
            UiSettings::saveTroubleshootingSetting(2);
            processor.handleStageEvents();
            auto sessions = logs.findChildFiles(juce::File::findFiles, false, "*.log");
            sessions.removeValuesIn(existing);
            sessions.removeValuesIn(files);
            expectEquals(sessions.size(), 2);
            for (const auto& session : sessions)
                expect(!session.loadFileAsString().contains("Pending worker action."));
        }
        files = logs.findChildFiles(juce::File::findFiles, false, "*.log");
        files.removeValuesIn(existing);
        for (const auto& file : files)
            file.deleteFile();
        if (originalSettings.isEmpty())
            settings.deleteFile();
        else
            settings.replaceWithText(originalSettings);
        if (originalConfig.isEmpty())
            config.deleteFile();
        else
            config.replaceWithText(originalConfig);
    }

    void testApplicationLogging() {
        const auto settings = getFileInSettingsFolder("ui_settings.json");
        const auto original = settings.loadFileAsString();
        const auto configFile = getFileInSettingsFolder("log_settings.json");
        const auto originalConfig = configFile.loadFileAsString();
        expect(configFile.replaceWithText(R"({"log_level":"Info","write_to_file":true})"));
        const auto logs = getFileInSettingsFolder("Logs");
        const auto existing = logs.findChildFiles(juce::File::findFiles, false, "*.log");
        const auto newLogs = [&] {
            auto files = logs.findChildFiles(juce::File::findFiles, false, "*.log");
            files.removeValuesIn(existing);
            return files;
        };

        UiSettings::saveTroubleshootingSetting(1);
        UiSettings::saveHardwareInfoSetting(2);
        {
            ProfilerAudioProcessor disabled;
            disabled.setStateInformation(nullptr, 0);
            disabled.handleStageEvents();
        }
        expect(newLogs().isEmpty(), "Hardware consent alone must not enable logging");

        UiSettings::saveTroubleshootingSetting(2);
        UiSettings::saveHardwareInfoSetting(1);
        {
            ProfilerAudioProcessor processor;
            processor.prepareToPlay(48000.0, 256);
            processor.handleStageEvents();
            const auto files = newLogs();
            expectEquals(files.size(), 1, "An opt-in session should create a log");
            if (files.size() == 1) {
                const auto before = files[0].loadFileAsString();
                expect(before.contains("[Info] [Init]"));
                expect(before.contains("Audio ready: 48000 Hz, blocks of 256 samples"));
                expect(files[0] == Diagnostics::currentLogFile());
                expect(!before.contains("Session Info"));
                processor.setStateInformation(nullptr, 0);
                processor.setStateInformation(nullptr, 0);
                juce::AudioBuffer<float> buffer(2, 256);
                juce::MidiBuffer midi;
                for (int i = 0; i < 64; ++i) {
                    buffer.clear();
                    processor.processBlock(buffer, midi);
                }
                expect(files[0].loadFileAsString() == before, "Audio must not flush pending diagnostics");
                expect(!processor.loadIRFile(logs.getChildFile("private-path.wav")));
                const auto invalid = logs.getChildFile(juce::Uuid().toDashedString() + ".json");
                expect(invalid.replaceWithText("private-payload"));
                expect(!processor.loadAmpFile(invalid));
                const auto immediate = files[0].loadFileAsString();
                expect(immediate.contains("Loading IR file."));
                expect(immediate.contains("Loading amp model."), "Log the load before returning to the event loop");
                expect(!immediate.contains("[Warning] [Host]"), "Host diagnostics must wait for the timer");
                invalid.deleteFile();
                expect(!processor.applyPreset(-1));
                processor.handleStageEvents();
                const auto after = files[0].loadFileAsString();
                expect(after.contains("[Warning] [Host]"));
                expect(after.indexOf("[Warning] [Host]") == after.lastIndexOf("[Warning] [Host]"));
                expect(after.contains("[Error] [Io] IR"));
                expect(after.contains("[Error] [Io] Amp"));
                expect(after.contains("[Error] [Io] Preset"));
                expect(!after.contains("private-path"));
                expect(!after.contains("private-payload"));

                processor.setStateInformation(nullptr, 0);
                UiSettings::saveHardwareInfoSetting(2);
                processor.handleStageEvents();
                for (const auto& file : newLogs())
                    if (file != files[0])
                        expect(file.loadFileAsString().contains("[Warning] [Host]"));
                {
                    ProfilerAudioProcessor second;
                    expectEquals(newLogs().size(), 2, "Instances must share the same process log");
                    const auto shared = Diagnostics::currentLogFile();
                    second.storeScene(0);
                    second.handleStageEvents();
                    expect(shared.loadFileAsString().contains("Scene 1 saved"));
                    expect(shared.loadFileAsString().contains("CPU:"));
                    for (const auto& file : newLogs())
                        if (file != files[0])
                            expect(file.loadFileAsString().contains("Session Info"));
                    // A failed settings write must still stop logging in the running process.
                    const auto previous = settings.loadFileAsString();
                    expect(settings.deleteFile());
                    expect(settings.createDirectory().wasOk());
                    // JUCE can replace an empty directory on Linux when its rename falls back to copying.
                    const auto blocker = settings.getChildFile("keep.txt");
                    expect(blocker.replaceWithText("Keep this directory"));
                    UiSettings::saveTroubleshootingSetting(1);
                    expect(blocker.loadFileAsString() == "Keep this directory");
                    expect(blocker.deleteFile());
                    expect(settings.deleteFile());
                    expect(settings.replaceWithText(previous));
                    expectEquals(UiSettings::loadTroubleshootingSetting(), 1);
                    processor.handleStageEvents();
                    second.handleStageEvents();
                    expect(Diagnostics::currentLogFile() == juce::File());
                    const auto closed = newLogs();
                    for (const auto& file : closed)
                        expect(file.loadFileAsString().contains("shutdown"));
                    second.setStateInformation(nullptr, 0);
                    second.handleStageEvents();
                    expectEquals(newLogs().size(), closed.size());
                    for (const auto& file : closed)
                        expect(file.loadFileAsString().trimEnd().endsWith("shutdown"));
                }
            }
        }
        expect(configFile.replaceWithText(R"({"log_level":"Error"})"));
        UiSettings::saveTroubleshootingSetting(1);
        UiSettings::saveHardwareInfoSetting(1);
        UiSettings::saveTroubleshootingSetting(2);
        {
            ProfilerAudioProcessor filtered;
            filtered.setStateInformation(nullptr, 0);
            filtered.applyPreset(-1);
            filtered.handleStageEvents();
            const auto files = newLogs();
            expectEquals(files.size(), 3);
            for (const auto& file : files) {
                const auto content = file.loadFileAsString();
                if (!content.contains("shutdown")) {
                    expect(content.contains("[Error] [Io] Preset"));
                    expect(!content.contains("[Info]"));
                    expect(!content.contains("[Warning]"));
                }
            }
        }
        for (const auto& file : newLogs())
            file.deleteFile();
        const auto cleared = logs.deleteFile();
        expect(cleared, "Could not clear the test log directory");
        if (cleared) {
            expect(logs.replaceWithText("A file blocks directory creation"));
            {
                ProfilerAudioProcessor blocked;
                blocked.setStateInformation(nullptr, 0);
                blocked.handleStageEvents();
            }
            expect(logs.loadFileAsString() == "A file blocks directory creation");
            logs.deleteFile();
        }
        if (originalConfig.isEmpty())
            configFile.deleteFile();
        else
            configFile.replaceWithText(originalConfig);
        if (original.isEmpty())
            settings.deleteFile();
        else
            settings.replaceWithText(original);
    }

    void testLogConfigFromFileAndFileLogging() {
        Log::LogRegistry::shutdownAll();

        // Prepare a temp folder for logs
        const auto baseFolder = juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile(juce::Uuid().toDashedString());
        const auto folderResult = baseFolder.createDirectory();
        expect(folderResult.wasOk(), "Could not create temp folder");

        juce::var configObject(new juce::DynamicObject());
        configObject.getDynamicObject()->setProperty("name", "cfgtest");
        configObject.getDynamicObject()->setProperty("log_level", "Debug");
        configObject.getDynamicObject()->setProperty("show_in_ui", false);
        configObject.getDynamicObject()->setProperty("write_to_file", true);
        configObject.getDynamicObject()->setProperty("write_to_debug", false);
        configObject.getDynamicObject()->setProperty("write_to_tracy", false);
        configObject.getDynamicObject()->setProperty("log_directory", baseFolder.getFullPathName());

        const auto cfgFile = baseFolder.getChildFile("log_settings.json");
        expect(cfgFile.replaceWithText(juce::JSON::toString(configObject, true)),
               "Could not write config JSON");

        auto cfg = Log::LogConfig::fromFile(cfgFile);
        expect(cfg.name == "cfgtest", "Config name should be parsed");
        expect(cfg.logLevel == Log::LogLevel::Debug, "Config log level should be Debug");
        expect(cfg.writeToFile == true, "Config writeToFile should be true");
        expect(cfg.logDirectory.exists(), "Config logDirectory should exist");
        expect(cfg.logFile.existsAsFile(), "Derived log file should exist when writeToFile and directory exist");

        // Create a logger that writes to the derived file and test writing/filtering
        cfg.writeToDebug = false;
        cfg.writeToTracy = false;
        cfg.includeHardwareInfo = true;
        auto& logger = Log::LogRegistry::create("file_logger", cfg);

        logger.info(Log::LogCategory::Init, "Test message 1");
        logger.error(Log::LogCategory::Init, "Error message");

        logger.shutdown();
        // Read after closing the writer so Windows can open the file for reading.
        juce::String contents = cfg.logFile.loadFileAsString();
        expect(contents.isNotEmpty(), "Log file should contain text");
        expect(contents.contains("Test message 1") && contents.contains("Error message"), "Both messages are logged");

        // Test log level filtering: set high threshold so info is filtered
        cfg.logLevel = Log::LogLevel::Error;
        auto& logger2 = Log::LogRegistry::create("file_logger2", cfg);
        logger2.info(Log::LogCategory::Init, "Should be filtered");
        logger2.error(Log::LogCategory::Init, "Should appear");
        logger2.shutdown();
        juce::String contents2 = cfg.logFile.loadFileAsString();
        expect(contents2.contains("Should appear"), "Error message should appear in file");
        expect(!contents2.contains("Should be filtered"), "Info is filtered at error level");

        // Cleanup
        Log::LogRegistry::shutdownAll();
        baseFolder.deleteRecursively();
    }
};

static LoggingUnitTests loggingUnitTests;
