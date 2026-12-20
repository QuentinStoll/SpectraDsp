#include <JuceHeader.h>

#include <tuple>

#include "PluginProcessor.h"
#include "StageControl.h"
#include "TestRunner.h"

// Live use: the foot controller, the scenes, the setlist and the outputs.
namespace profiler_tests {
namespace {

struct LiveFolder {
    LiveFolder() {
        folder = juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile(juce::Uuid().toDashedString());
        folder.createDirectory();
        for (const char* name : {"profiles", "presets", "catalog"}) {
            folder.getChildFile(name).createDirectory();
        }
    }
    ~LiveFolder() { folder.deleteRecursively(); }
    std::unique_ptr<ProfilerAudioProcessor> makeProcessor() const {
        return std::make_unique<ProfilerAudioProcessor>(folder.getChildFile("profiles"), folder.getChildFile("settings.json"),
                                                        folder.getChildFile("presets"), folder.getChildFile("catalog"));
    }
    juce::File folder;
};

struct Recorder : StageControl::Listener {
    std::vector<StageControl::Action> looper;
    std::vector<double> taps;
    void stageLooper(StageControl::Action action) override { looper.push_back(action); }
    void stageTap(double seconds) override { taps.push_back(seconds); }
};

juce::MidiBuffer controller(int channel, int number, int value, int position = 0) {
    juce::MidiBuffer midi;
    midi.addEvent(juce::MidiMessage::controllerEvent(channel, number, value), position);
    return midi;
}

float plain(juce::AudioProcessorValueTreeState& apvts, const char* id) {
    auto* parameter = apvts.getParameter(id);
    return parameter != nullptr ? parameter->convertFrom0to1(parameter->getValue()) : -1.0f;
}

void setPlain(juce::AudioProcessorValueTreeState& apvts, const char* id, float value) {
    if (auto* parameter = apvts.getParameter(id)) {
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
    }
}

class StageControlUnitTests : public juce::UnitTest {
   public:
    StageControlUnitTests()
        : juce::UnitTest("StageControl", "Profiler") {}

    void runTest() override {
        runCase("an expression pedal drives a knob across its calibrated travel", [this] { testExpression(); });
        runCase("footswitches toggle on press or follow a latching switch", [this] { testFootswitch(); });
        runCase("learning maps the next control moved", [this] { testLearn(); });
        runCase("looper, tap tempo, scenes and setlist from the controller", [this] { testActions(); });
        runCase("the MIDI map survives a restart", [this] { testSaveLoad(); });
        runCase("scenes recall values and on/off states and travel with the preset", [this] { testScenes(); });
        runCase("the setlist and program changes step through presets", [this] { testSetlist(); });
        runCase("mono plus DI puts the dry guitar on the right", [this] { testRouting(); });
        runCase("tap tempo averages the last taps", [this] { testTap(); });
        runCase("the processor obeys the foot controller", [this] { testProcessorMidi(); });
        runCase("the direct output carries the dry guitar", [this] { testDirectBus(); });
        runCase("editing the MIDI map", [this] { testEditing(); });
        runCase("the tap button and the tempo", [this] { testTapButton(); });
        runCase("the FX loop reaches the interface's jacks", [this] { testFxLoopJacks(); });
    }

   private:
    template <typename Function>
    void runCase(const juce::String& name, Function&& function) {
        if (requestedTestCase.isNotEmpty() && requestedTestCase != name) {
            return;
        }
        beginTest(name);
        function();
    }

    void testExpression() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        auto& map = processor->getMidiMap();
        StageControl::Mapping mapping;
        mapping.controller = 11;
        mapping.parameterId = "wahPos";
        mapping.inLow = 10;
        mapping.inHigh = 110;
        map.setMappings({mapping});
        Recorder recorder;
        map.process(controller(1, 11, 10), 64, 48000.0, recorder);
        expect(plain(processor->_apvts, "wahPos") < 0.5f, "Heel gives the bottom of the knob.");
        map.process(controller(1, 11, 60), 64, 48000.0, recorder);
        expect(std::abs(plain(processor->_apvts, "wahPos") - 50.0f) < 1.0f, "Mid travel is mid knob: " + juce::String(plain(processor->_apvts, "wahPos")));
        map.process(controller(1, 11, 127), 64, 48000.0, recorder);
        expect(plain(processor->_apvts, "wahPos") > 99.5f, "Toe past the calibrated top stays at the top.");
        // Another channel is ignored when the mapping names one.
        mapping.channel = 2;
        map.setMappings({mapping});
        map.process(controller(1, 11, 10), 64, 48000.0, recorder);
        expect(plain(processor->_apvts, "wahPos") > 99.5f, "A mapping on channel 2 ignores channel 1.");
    }

    void testFootswitch() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        auto& map = processor->getMidiMap();
        StageControl::Mapping mapping;
        mapping.controller = 80;
        mapping.parameterId = "bbdOn";
        map.setMappings({mapping});
        Recorder recorder;
        const bool before = plain(processor->_apvts, "bbdOn") > 0.5f;
        map.process(controller(1, 80, 127), 64, 48000.0, recorder);
        map.process(controller(1, 80, 0), 64, 48000.0, recorder);
        expect((plain(processor->_apvts, "bbdOn") > 0.5f) != before, "A press flips the block.");
        map.process(controller(1, 80, 127), 64, 48000.0, recorder);
        map.process(controller(1, 80, 0), 64, 48000.0, recorder);
        expect((plain(processor->_apvts, "bbdOn") > 0.5f) == before, "A second press flips it back.");

        mapping.toggle = false;
        map.setMappings({mapping});
        map.process(controller(1, 80, 127), 64, 48000.0, recorder);
        expect(plain(processor->_apvts, "bbdOn") > 0.5f, "A latching switch at 127 turns it on.");
        map.process(controller(1, 80, 0), 64, 48000.0, recorder);
        expect(plain(processor->_apvts, "bbdOn") < 0.5f, "And at 0 turns it off.");
    }

    void testLearn() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        auto& map = processor->getMidiMap();
        StageControl::Mapping target;
        target.parameterId = "volLevel";
        map.armLearn(target);
        expect(map.isLearning());
        Recorder recorder;
        map.process(controller(5, 7, 90), 64, 48000.0, recorder);
        expect(map.finishLearn(), "The moved control is learned.");
        expect(!map.isLearning());
        expect(map.mappings().size() == 1 && map.mappings()[0].controller == 7 && map.mappings()[0].channel == 5);
        expect(plain(processor->_apvts, "volLevel") > 99.0f, "Learning does not move the target.");
        // Mapping the same control again replaces it.
        target.parameterId = "wahPos";
        map.armLearn(target);
        map.process(controller(5, 7, 30), 64, 48000.0, recorder);
        map.finishLearn();
        expect(map.mappings().size() == 1 && map.mappings()[0].parameterId == "wahPos", "One control, one target.");

        // Calibration keeps the travel the pedal really has.
        map.startCalibration(0);
        for (int value : {20, 64, 100, 22, 98}) {
            map.process(controller(5, 7, value), 64, 48000.0, recorder);
        }
        map.stopCalibration();
        expect(map.mappings()[0].inLow == 20 && map.mappings()[0].inHigh == 100, "Calibrated from 20 to 100.");
    }

    void testActions() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        auto& map = processor->getMidiMap();
        std::vector<StageControl::Mapping> mappings;
        auto action = [&](int cc, StageControl::Action kind, int scene = 0) {
            StageControl::Mapping mapping;
            mapping.controller = cc;
            mapping.action = kind;
            mapping.scene = scene;
            mappings.push_back(mapping);
        };
        action(20, StageControl::Action::LooperMain);
        action(21, StageControl::Action::TapTempo);
        action(22, StageControl::Action::Scene, 3);
        action(23, StageControl::Action::PresetNext);
        map.setMappings(mappings);
        Recorder recorder;
        map.process(controller(1, 20, 127), 64, 48000.0, recorder);
        map.process(controller(1, 20, 127), 64, 48000.0, recorder);
        expect(recorder.looper.size() == 1, "Holding a switch acts once.");
        map.process(controller(1, 21, 127, 0), 24000, 48000.0, recorder);
        map.process(controller(1, 21, 0), 64, 48000.0, recorder);
        map.process(controller(1, 21, 127, 10), 64, 48000.0, recorder);
        expect(recorder.taps.size() == 2, "Two taps.");
        if (recorder.taps.size() == 2) {
            expect(std::abs(recorder.taps[1] - recorder.taps[0] - (24000.0 + 64.0 + 10.0) / 48000.0) < 1.0e-6, "Taps carry sample-accurate times.");
        }
        map.process(controller(1, 22, 127), 64, 48000.0, recorder);
        map.process(controller(1, 23, 127), 64, 48000.0, recorder);
        StageControl::Event event;
        expect(map.nextEvent(event) && event.action == StageControl::Action::Scene && event.value == 3, "Scenes go to the message thread.");
        expect(map.nextEvent(event) && event.action == StageControl::Action::PresetNext, "So does the setlist.");
        juce::MidiBuffer program;
        program.addEvent(juce::MidiMessage::programChange(1, 4), 0);
        map.process(program, 64, 48000.0, recorder);
        expect(map.nextEvent(event) && event.action == StageControl::Action::Program && event.value == 4, "Program change 5 (index 4).");
        expect(!map.nextEvent(event));
    }

    void testSaveLoad() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        StageControl::Mapping mapping;
        mapping.controller = 11;
        mapping.channel = 3;
        mapping.parameterId = "wahPos";
        mapping.inLow = 4;
        mapping.inHigh = 120;
        mapping.outHigh = 0.8f;
        StageControl::Mapping scene;
        scene.controller = 30;
        scene.action = StageControl::Action::Scene;
        scene.scene = 6;
        processor->getMidiMap().setMappings({mapping, scene});
        processor->saveMidiMap();
        processor.reset();
        auto reopened = folder.makeProcessor();
        const auto& loaded = reopened->getMidiMap().mappings();
        expect(loaded.size() == 2 && loaded[0] == mapping && loaded[1] == scene, "The map comes back as it was saved.");
    }

    void testScenes() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        processor->clearAllChainBlocks();
        processor->placeChainStage(SignalChain::Stage::DelayAnalog, 3);
        setPlain(processor->_apvts, "bbdMix", 20.0f);
        setPlain(processor->_apvts, "gain", -3.0f);
        processor->storeScene(0);
        setPlain(processor->_apvts, "bbdMix", 70.0f);
        setPlain(processor->_apvts, "gain", 6.0f);
        processor->setChainSlotBypassed(3, true);
        processor->storeScene(1);
        expect(processor->currentScene() == 1);

        expect(processor->recallScene(0), "Scene 1 is stored.");
        expect(std::abs(plain(processor->_apvts, "bbdMix") - 20.0f) < 0.2f && std::abs(plain(processor->_apvts, "gain") + 3.0f) < 0.05f,
               "Scene 1 brings back its values.");
        expect(!processor->isChainSlotBypassed(3), "And its on/off states.");
        expect(processor->recallScene(1) && processor->isChainSlotBypassed(3), "Scene 2 bypasses the delay.");
        expect(!processor->recallScene(5) && !processor->isSceneStored(5), "An empty scene does nothing.");
        // Scenes do not hold the tempo of the rig.
        setPlain(processor->_apvts, "tempo", 90.0f);
        processor->recallScene(0);
        expect(std::abs(plain(processor->_apvts, "tempo") - 90.0f) < 0.2f, "The tempo is not part of a scene.");

        juce::String error;
        expect(processor->saveCurrentPreset("Verse and solo", &error), error);
        processor->getPresetManager().refresh();
        auto other = folder.makeProcessor();
        expect(other->applyPreset(0, &error), error);
        expect(other->isSceneStored(0) && other->isSceneStored(1) && !other->isSceneStored(2), "Scenes travel with the preset.");
        expect(other->recallScene(1) && std::abs(plain(other->_apvts, "bbdMix") - 70.0f) < 0.2f, "And recall in another session.");
    }

    void testSetlist() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        juce::String error;
        for (const char* name : {"Intro", "Verse", "Solo"}) {
            setPlain(processor->_apvts, "gain", (float)juce::String(name).length());
            expect(processor->saveCurrentPreset(name, &error), error);
        }
        auto& presets = processor->getPresetManager();
        auto idOf = [&](const char* name) {
            for (int index = 0; index < presets.getCount(); ++index) {
                if (presets.getPreset(index)->name == name) {
                    return presets.getPreset(index)->id;
                }
            }
            return juce::String();
        };
        presets.setSetlist({idOf("Solo"), idOf("Intro")});
        expect(presets.getSetlist().size() == 2);
        expect(processor->loadProgram(0) && presets.getCurrentId() == idOf("Solo"), "Program 1 is the first song of the setlist.");
        expect(processor->stepSetlist(1) && presets.getCurrentId() == idOf("Intro"), "Next goes down the setlist.");
        expect(!processor->stepSetlist(1), "The end of the setlist stays put.");
        expect(processor->stepSetlist(-1) && presets.getCurrentId() == idOf("Solo"), "Previous goes back up.");
        expect(!processor->loadProgram(7), "A program past the end does nothing.");
        auto reopened = folder.makeProcessor();
        expect(reopened->getPresetManager().getSetlist().size() == 2, "The setlist is kept.");
    }

    void testRouting() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        processor->prepareToPlay(48000.0, 256);
        processor->setOutputRouting(1);
        juce::AudioBuffer<float> buffer(2, 256);
        juce::MidiBuffer midi;
        for (int block = 0; block < 4; ++block) {
            for (int sample = 0; sample < 256; ++sample) {
                const float value = 0.2f * std::sin(0.05f * (float)(block * 256 + sample));
                buffer.setSample(0, sample, value);
                buffer.setSample(1, sample, value);
            }
            juce::AudioBuffer<float> input;
            input.makeCopyOf(buffer);
            processor->processBlock(buffer, midi);
            float difference = 0.0f;
            for (int sample = 0; sample < 256; ++sample) {
                difference = juce::jmax(difference, std::abs(buffer.getSample(1, sample) - input.getSample(0, sample)));
            }
            expect(difference < 1.0e-6f, "The right output is the dry input.");
        }
        processor->setOutputRouting(0);
        expect(processor->getOutputRouting() == 0);
    }

    void testTap() {
        StageControl::TapTempo tap;
        expect(tap.tap(10.0) == 0.0, "One tap is not a tempo.");
        expect(std::abs(tap.tap(10.5) - 120.0) < 0.01, "Two taps half a second apart: 120 BPM.");
        tap.tap(11.0);
        expect(std::abs(tap.tap(11.5) - 120.0) < 0.01, "Steady taps stay at 120.");
        expect(tap.tap(20.0) == 0.0, "A long pause starts over.");
        expect(std::abs(tap.tap(20.4) - 150.0) < 0.01, "Then 400 ms gives 150 BPM.");
    }

    void testProcessorMidi() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        processor->clearAllChainBlocks();
        processor->placeChainStage(SignalChain::Stage::Looper, 3);
        juce::String error;
        expect(processor->saveCurrentPreset("A", &error), error);
        processor->storeScene(0);
        setPlain(processor->_apvts, "gain", 4.0f);
        processor->storeScene(1);
        expect(processor->saveCurrentPreset("B", &error), error);
        expect(processor->applyPreset(processor->getPresetManager().indexOfId(processor->getPresetManager().getCurrentId()), &error), error);
        processor->prepareToPlay(48000.0, 256);

        std::vector<StageControl::Mapping> mappings;
        for (auto [cc, action, scene] : {std::tuple{20, StageControl::Action::LooperMain, 0}, std::tuple{21, StageControl::Action::TapTempo, 0},
                                         std::tuple{22, StageControl::Action::Scene, 0}, std::tuple{23, StageControl::Action::PresetPrevious, 0},
                                         std::tuple{24, StageControl::Action::LooperStop, 0}, std::tuple{25, StageControl::Action::LooperUndo, 0},
                                         std::tuple{26, StageControl::Action::LooperClear, 0}}) {
            StageControl::Mapping mapping;
            mapping.controller = cc;
            mapping.action = action;
            mapping.scene = scene;
            mappings.push_back(mapping);
        }
        processor->getMidiMap().setMappings(mappings);
        juce::AudioBuffer<float> buffer(2, 256);
        auto block = [&](juce::MidiBuffer midi) {
            buffer.clear();
            for (int sample = 0; sample < 256; ++sample) {
                buffer.setSample(0, sample, 0.1f * std::sin(0.07f * (float)sample));
            }
            processor->processBlock(buffer, midi);
        };
        block(controller(1, 20, 127));
        for (int index = 0; index < 20; ++index) {
            block({});
        }
        FxDsp::LooperSnapshot snapshot;
        processor->readLooper(snapshot);
        expect(snapshot.state == FxDsp::LooperState::Recording, "A footswitch starts the looper.");
        block(controller(1, 24, 127));
        block({});
        processor->readLooper(snapshot);
        expect(snapshot.state == FxDsp::LooperState::Stopped || snapshot.state == FxDsp::LooperState::Empty, "Stop ends it.");
        block(controller(1, 25, 127));
        block(controller(1, 26, 127));

        // Two taps 24000 samples apart at 48 kHz: 120 BPM, then 93 blocks later.
        block(controller(1, 21, 127));
        block(controller(1, 21, 0));
        for (int index = 0; index < 90; ++index) {
            block({});
        }
        block(controller(1, 21, 127, 0));
        const double expected = 60.0 / ((92.0 * 256.0) / 48000.0);
        expect(std::abs(plain(processor->_apvts, "tempo") - expected) < 0.5, "Tap from the pedal sets the tempo: " + juce::String(plain(processor->_apvts, "tempo")));

        block(controller(1, 22, 127));
        processor->handleStageEvents();
        expect(processor->currentScene() == 0 && std::abs(plain(processor->_apvts, "gain")) < 0.05f, "A switch recalls scene 1.");
        const auto before = processor->getPresetManager().getCurrentId();
        block(controller(1, 23, 127));
        processor->handleStageEvents();
        expect(processor->getPresetManager().getCurrentId() != before, "A switch steps to the previous preset.");
        juce::MidiBuffer program;
        program.addEvent(juce::MidiMessage::programChange(1, 1), 0);
        block(program);
        processor->handleStageEvents();
        expect(processor->getPresetManager().getCurrentId() == before, "Program change 2 loads the second preset.");
    }

    void testDirectBus() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        auto layout = processor->getBusesLayout();
        expect(layout.outputBuses.size() == 3 && layout.outputBuses[2].isDisabled(), "The direct output is off by default.");
        layout.outputBuses.getReference(2) = juce::AudioChannelSet::stereo();
        expect(processor->setBusesLayout(layout), "A host can turn the direct output on.");
        processor->prepareToPlay(48000.0, 128);
        juce::AudioBuffer<float> buffer(4, 128);
        buffer.clear();
        for (int sample = 0; sample < 128; ++sample) {
            buffer.setSample(0, sample, 0.25f * std::sin(0.1f * (float)sample));
        }
        juce::AudioBuffer<float> input;
        input.makeCopyOf(buffer);
        juce::MidiBuffer midi;
        processor->processBlock(buffer, midi);
        float difference = 0.0f;
        for (int channel = 2; channel < 4; ++channel) {
            for (int sample = 0; sample < 128; ++sample) {
                difference = juce::jmax(difference, std::abs(buffer.getSample(channel, sample) - input.getSample(0, sample)));
            }
        }
        expect(difference < 1.0e-6f, "Both direct channels carry the input.");
        auto wrong = layout;
        wrong.outputBuses.getReference(2) = juce::AudioChannelSet::create5point1();
        expect(!processor->checkBusesLayoutSupported(wrong), "Only mono or stereo direct outputs.");
    }

    void testTapButton() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        processor->setTempo(97.0);
        expect(std::abs(plain(processor->_apvts, "tempo") - 97.0f) < 0.2f, "The tempo can be set.");
        processor->setTempo(1000.0);
        expect(std::abs(plain(processor->_apvts, "tempo") - 300.0f) < 0.2f, "And is kept within 40-300 BPM.");
        // Timed around the taps themselves: a busy machine may sleep longer than asked.
        const double first = juce::Time::getMillisecondCounterHiRes();
        processor->tapTempo();
        juce::Thread::sleep(400);
        const double second = juce::Time::getMillisecondCounterHiRes();
        processor->tapTempo();
        const float tapped = plain(processor->_apvts, "tempo");
        const double fastest = 60000.0 / juce::jmax(1.0, second - first - 5.0);
        const double slowest = 60000.0 / (second - first + 20.0);
        expect(tapped >= slowest - 1.0 && tapped <= fastest + 1.0,
               "Two taps " + juce::String(second - first, 0) + " ms apart give " + juce::String(tapped, 1) + " BPM");
        processor->prepareToPlay(48000.0, 256);
        juce::AudioBuffer<float> buffer(2, 256);
        juce::MidiBuffer midi;
        buffer.clear();
        processor->processBlock(buffer, midi);
        expect(std::abs(processor->currentTempo() - tapped) < 0.5, "The effects use the tapped tempo without a host.");
        FxDsp::LooperSnapshot snapshot;
        processor->looperCommand(FxDsp::LooperCommand::Clear);
        processor->readLooper(snapshot);
        expect(snapshot.state == FxDsp::LooperState::Empty, "No looper placed: nothing to read.");
    }

    void testEditing() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        auto& map = processor->getMidiMap();
        StageControl::Mapping a;
        a.controller = 1;
        a.parameterId = "wahPos";
        StageControl::Mapping b;
        b.controller = 2;
        b.parameterId = "volLevel";
        map.setMappings({a, b});
        auto changed = b;
        changed.outHigh = 0.5f;
        map.replace(1, changed);
        expect(map.mappings()[1].outHigh == 0.5f, "A mapping can be changed in place.");
        map.remove(0);
        expect(map.mappings().size() == 1 && map.mappings()[0].parameterId == "volLevel", "And removed.");
        map.remove(5);
        expect(map.mappings().size() == 1, "Removing past the end does nothing.");
        map.armLearn(a);
        map.cancelLearn();
        expect(!map.isLearning() && !map.finishLearn(), "Cancelling a learn maps nothing.");
        StageControl::Mapping unknown;
        unknown.controller = 9;
        unknown.parameterId = "noSuchParameter";
        map.setMappings({unknown});
        Recorder recorder;
        map.process(controller(1, 9, 100), 32, 48000.0, recorder);
        expect(recorder.looper.empty() && recorder.taps.empty(), "A mapping to a missing parameter is ignored.");
        // A pedal barely moved keeps its calibration.
        StageControl::Mapping pedal;
        pedal.controller = 11;
        pedal.parameterId = "wahPos";
        map.setMappings({pedal});
        map.startCalibration(0);
        map.process(controller(1, 11, 60), 32, 48000.0, recorder);
        map.process(controller(1, 11, 64), 32, 48000.0, recorder);
        map.stopCalibration();
        expect(map.mappings()[0].inLow == 0 && map.mappings()[0].inHigh == 127, "Calibration needs real travel.");
        const auto tree = map.toTree();
        map.fromTree(juce::ValueTree("Other"));
        expect(map.mappings().empty(), "An unknown tree gives an empty map.");
        map.fromTree(tree);
        expect(map.mappings().size() == 1, "And the map comes back from its tree.");
        map.load(folder.folder.getChildFile("missing.xml"));
        expect(map.mappings().size() == 1, "A missing file leaves the map alone.");
    }

    void testFxLoopJacks() {
        LiveFolder folder;
        auto processor = folder.makeProcessor();
        processor->clearAllChainBlocks();
        processor->placeChainStage(SignalChain::Stage::FxLoop, 3);
        // Four outputs: the send on 3-4, the return on input 2.
        expect(processor->setBusesLayout(processor->layoutForRouting(3)), "Send and return buses can open.");
        processor->setOutputRouting(3);
        expect(processor->getTotalNumInputChannels() == 2 && processor->getTotalNumOutputChannels() == 4);
        processor->prepareToPlay(48000.0, 256);
        juce::MidiBuffer midi;
        auto run = [&](float returnLevel) {
            juce::AudioBuffer<float> buffer(4, 256);
            double sendEnergy = 0.0;
            double outEnergy = 0.0;
            for (int block = 0; block < 40; ++block) {
                buffer.clear();
                for (int sample = 0; sample < 256; ++sample) {
                    buffer.setSample(0, sample, 0.2f * std::sin(0.05f * (float)(block * 256 + sample)));
                    buffer.setSample(1, sample, returnLevel * std::sin(0.11f * (float)(block * 256 + sample)));
                }
                processor->processBlock(buffer, midi);
                if (block >= 20) {
                    sendEnergy += buffer.getRMSLevel(2, 0, 256);
                    outEnergy += buffer.getRMSLevel(0, 0, 256);
                }
            }
            return std::pair<double, double>{sendEnergy / 20.0, outEnergy / 20.0};
        };
        auto [send, silentOut] = run(0.0f);
        expect(send > 1.0e-3, "The guitar reaches the send on output 3: " + juce::String(send, 5));
        expect(silentOut < 1.0e-4, "In series, a silent return silences the output: " + juce::String(silentOut, 6));
        auto [send2, out] = run(0.2f);
        expect(out > 1.0e-3, "The return comes back into the chain: " + juce::String(out, 5));

        // Two-in, two-out interface: the send on output 2.
        expect(processor->setBusesLayout(processor->layoutForRouting(2)));
        processor->setOutputRouting(2);
        processor->prepareToPlay(48000.0, 256);
        juce::AudioBuffer<float> buffer(2, 256);
        double right = 0.0;
        for (int block = 0; block < 30; ++block) {
            for (int sample = 0; sample < 256; ++sample) {
                buffer.setSample(0, sample, 0.2f * std::sin(0.05f * (float)(block * 256 + sample)));
                buffer.setSample(1, sample, 0.0f);
            }
            processor->processBlock(buffer, midi);
            if (block >= 15) {
                right += buffer.getRMSLevel(1, 0, 256);
            }
        }
        expect(right / 15.0 > 1.0e-3, "Output 2 carries the send.");
        expect(processor->layoutForRouting(0).inputBuses[1].isDisabled() && processor->layoutForRouting(0).outputBuses[1].isDisabled(),
               "Stereo closes the loop jacks.");
    }
};

StageControlUnitTests stageControlUnitTests;
}  // namespace
}  // namespace profiler_tests
