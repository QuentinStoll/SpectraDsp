#include <JuceHeader.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

#include "AmpCapture.h"
#include "Fx/FxCatalog.h"
#include "PluginProcessor.h"
#include "SignalChainLayout.h"
#include "SpectraRateAdapter.h"
#include "TestRunner.h"

namespace profiler_tests {
namespace {

class AudioProcessorUnitTests : public juce::UnitTest {
   public:
    AudioProcessorUnitTests()
        : juce::UnitTest("AudioProcessor", "Profiler") {}

    void runTest() override {
        runCase("audio processor metadata", [this] {
            testMetadata();
        });

        runCase("audio processor bus layouts", [this] {
            testBusLayouts();
        });

        runCase("audio processor parameter defaults", [this] {
            testParameterDefaults();
        });

        runCase("audio processor state round trip", [this] {
            testStateRoundTrip();
        });

        runCase("audio processor chain layout round trip", [this] {
            testChainLayoutRoundTrip();
        });

        runCase("audio processor process block smoke", [this] {
            testProcessBlockSmoke();
        });

        runCase("audio processor mute clears buffer", [this] {
            testMuteClearsBuffer();
        });

        runCase("audio processor master zero silences buffer", [this] {
            testMasterZeroSilencesBuffer();
        });

        runCase("audio processor noise gate zero bypasses", [this] {
            testNoiseGateZeroBypasses();
        });

        runCase("audio processor noise gate depth and decay", [this] {
            testNoiseGateDepthAndDecay();
        });

        runCase("audio processor gain changes output level", [this] {
            testGainChangesOutputLevel();
        });

        runCase("audio processor silent input stays silent", [this] {
            testSilentInputStaysSilent();
        });

        runCase("audio processor handles prepare block sizes", [this] {
            testPrepareBlockSizes();
        });

        runCase("audio processor release and reprepare", [this] {
            testReleaseAndReprepare();
        });

        runCase("audio processor rejects missing asset files", [this] {
            testMissingAssetFiles();
        });

        runCase("audio processor amp model residual and bypass", [this] {
            testAmpModelResidualAndBypass();
        });

        runCase("audio processor spectra neural amp", [this] {
            testSpectraNeuralAmp();
        });

        runCase("reject invalid audio models and host parameters", [this] { testInvalidInputs(); });
        runCase("invalid model replacement keeps the active amp", [this] {
            testInvalidModelReplacement();
        });

        runCase("audio processor pedal clone follows the level knob", [this] {
            testPedalCloneLevel();
        });

        runCase("audio processor chain blocks stay independent", [this] {
            testChainBlocksStayIndependent();
        });

        runCase("audio processor output limiter", [this] {
            testOutputLimiter();
        });

        runCase("audio processor amp level match", [this] {
            testAmpLevelMatch();
        });

        runCase("audio processor nam a2 realtime", [this] {
            testNamA2Realtime();
        });

        runCase("audio processor nam clone quality", [this] {
            testNamCloneQuality();
        });

        runCase("audio processor cabinet ir reaches the signal", [this] {
            testCabinetIrReachesSignal();
        });

        runCase("audio processor effect chain", [this] {
            testEffectChain();
        });

        runCase("audio processor condition stays on the amp", [this] {
            testConditionStaysOnTheAmp();
        });

        runCase("audio processor parallel route", [this] {
            testParallelRoute();
        });

        runCase("fork graph keeps bifurcations apart", [this] {
            testForkGraph();
        });
        runCase("amp rejects empty and oversized model payloads", [this] { testInvalidPayload(); });
        runCase("amp distinguishes legacy models from invalid neural models", [this] { testLegacyModel(); });
        runCase("amp rejects unknown neural architectures", [this] { testUnknownArchitecture(); });
        runCase("amp waits for preparation before rendering", [this] { testLoadBeforePrepare(); });
        runCase("amp switches to a new valid model", [this] { testReplaceModel(); });
        runCase("amp recovers after a failed initial load", [this] { testRecoverModel(); });
        runCase("amp renders independent instances and rejects invalid indices", [this] { testInstances(); });
        runCase("amp renders a partial final block", [this] { testOversizedRender(); });
        runCase("amp rejects invalid render buffers", [this] { testInvalidRender(); });
        runCase("audio processor loads and unloads a local nam file", [this] { testModelFile(); });
    }

   private:
    template <typename Function>
    void runCase(const juce::String& testCaseName, Function&& testCase) {
        if (requestedTestCase.isNotEmpty() && requestedTestCase != testCaseName) {
            return;
        }

        beginTest(testCaseName);
        testCase();
    }

    void expectClose(float actual, float expected, const juce::String& label) {
        expect(std::abs(actual - expected) <= 0.001f,
               label + " expected " + juce::String(expected) + " but got " + juce::String(actual));
    }

    float getParameterValue(ProfilerAudioProcessor& processor, const juce::String& parameterId) {
        const auto* value = processor._apvts.getRawParameterValue(parameterId);
        expect(value != nullptr, "Missing parameter: " + parameterId);
        return value != nullptr ? value->load() : 0.0f;
    }

    void setParameterValue(ProfilerAudioProcessor& processor,
                           const juce::String& parameterId,
                           float value) {
        auto* parameter = processor._apvts.getParameter(parameterId);
        expect(parameter != nullptr, "Missing parameter: " + parameterId);

        if (parameter != nullptr) {
            parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
        }
    }

    juce::AudioProcessor::BusesLayout makeLayout(const juce::AudioChannelSet& input,
                                                 const juce::AudioChannelSet& output) {
        juce::AudioProcessor::BusesLayout layout;
        layout.inputBuses.add(input);
        layout.outputBuses.add(output);
        return layout;
    }

    void prepareProcessor(ProfilerAudioProcessor& processor, double sampleRate, int blockSize) {
        processor.setRateAndBufferSizeDetails(sampleRate, blockSize);
        processor.prepareToPlay(sampleRate, blockSize);
    }

    void fillBuffer(juce::AudioBuffer<float>& buffer, float value) {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel) {
            for (int sample = 0; sample < buffer.getNumSamples(); ++sample) {
                buffer.setSample(channel, sample, value);
            }
        }
    }

    void fillSineBuffer(juce::AudioBuffer<float>& buffer,
                        double sampleRate,
                        float frequency,
                        float amplitude) {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel) {
            for (int sample = 0; sample < buffer.getNumSamples(); ++sample) {
                const auto phase = juce::MathConstants<double>::twoPi * frequency * sample / sampleRate;
                buffer.setSample(channel, sample, amplitude * static_cast<float>(std::sin(phase)));
            }
        }
    }

    bool allSamplesFinite(const juce::AudioBuffer<float>& buffer) {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel) {
            const auto* samples = buffer.getReadPointer(channel);
            for (int sample = 0; sample < buffer.getNumSamples(); ++sample) {
                if (!std::isfinite(samples[sample])) {
                    return false;
                }
            }
        }

        return true;
    }

    float getMaximumRmsLevel(const juce::AudioBuffer<float>& buffer) {
        float rms = 0.0f;
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel) {
            rms = juce::jmax(rms, buffer.getRMSLevel(channel, 0, buffer.getNumSamples()));
        }

        return rms;
    }

    float processSineAndMeasureRms(ProfilerAudioProcessor& processor,
                                   int blockSize = 256,
                                   int blockCount = 32) {
        constexpr double sampleRate = 44100.0;
        juce::AudioBuffer<float> buffer(2, blockSize);
        juce::MidiBuffer midi;

        for (int block = 0; block < blockCount; ++block) {
            fillSineBuffer(buffer, sampleRate, 1000.0f, 0.25f);
            processor.processBlock(buffer, midi);
        }

        expect(allSamplesFinite(buffer), "Processed sine buffer should stay finite.");
        return getMaximumRmsLevel(buffer);
    }

    void testMetadata() {
        ProfilerAudioProcessor processor;

        expect(processor.getName() == "Spectra", "Processor should expose the plugin name.");
        expect(processor.acceptsMidi(), "Spectra reads a MIDI foot controller.");
        expect(!processor.producesMidi(), "Spectra should not produce MIDI.");
        expect(!processor.isMidiEffect(), "Spectra should not be a MIDI effect.");
        expect(processor.getTailLengthSeconds() == 0.0, "Spectra should not declare a tail.");
        expect(processor.getNumPrograms() == 1, "Spectra should expose one default program.");
        expect(processor.getCurrentProgram() == 0, "Spectra should start on program zero.");
        expect(processor.getProgramName(0).isEmpty(), "Default program should not have a custom name.");
    }

    void testBusLayouts() {
        ProfilerAudioProcessor processor;

        expect(processor.isBusesLayoutSupported(makeLayout(juce::AudioChannelSet::mono(),
                                                           juce::AudioChannelSet::stereo())),
               "Mono input with stereo output should be supported.");
        expect(!processor.isBusesLayoutSupported(makeLayout(juce::AudioChannelSet::mono(),
                                                            juce::AudioChannelSet::mono())),
               "Mono output should be rejected.");
        expect(!processor.isBusesLayoutSupported(makeLayout(juce::AudioChannelSet::stereo(),
                                                            juce::AudioChannelSet::stereo())),
               "Stereo input should be rejected.");
        expect(!processor.isBusesLayoutSupported(makeLayout(juce::AudioChannelSet::create5point1(),
                                                            juce::AudioChannelSet::create5point1())),
               "Surround layouts should be rejected.");
    }

    void testParameterDefaults() {
        ProfilerAudioProcessor processor;

        expect(processor.getParameters().size() == 44 + Fx::parameterCount(),
               "Unexpected processor parameter count.");
        expectClose(getParameterValue(processor, "master"), 50.0f, "master default");
        expectClose(getParameterValue(processor, "gain"), 0.0f, "gain default");
        expectClose(getParameterValue(processor, "noise"), 10.0f, "noise default");
        expectClose(getParameterValue(processor, "noiseDecay"), 250.0f, "noise decay default");
        expectClose(getParameterValue(processor, "noiseDepth"), 3.0f, "noise depth default");
        expectClose(getParameterValue(processor, "input"), 0.0f, "input default");
        expectClose(getParameterValue(processor, "output"), 0.0f, "output default");
        expectClose(getParameterValue(processor, "bass"), 1.0f, "bass default");
        expectClose(getParameterValue(processor, "mid"), -3.5f, "mid default");
        expectClose(getParameterValue(processor, "highMid"), 1.5f, "highMid default");
        expectClose(getParameterValue(processor, "treble"), 3.0f, "treble default");
        expectClose(getParameterValue(processor, "presence"), -1.5f, "presence default");
        expectClose(getParameterValue(processor, "depth"), 2.5f, "depth default");
        expectClose(getParameterValue(processor, "depthFreq"), 80.0f, "depthFreq default");
        expectClose(getParameterValue(processor, "bassFreq"), 180.0f, "bassFreq default");
        expectClose(getParameterValue(processor, "midFreq"), 450.0f, "midFreq default");
        expectClose(getParameterValue(processor, "highMidFreq"), 1000.0f, "highMidFreq default");
        expectClose(getParameterValue(processor, "trebleFreq"), 2800.0f, "trebleFreq default");
        expectClose(getParameterValue(processor, "presenceFreq"), 6000.0f, "presenceFreq default");
        expectClose(getParameterValue(processor, "isMute"), 0.0f, "isMute default");
        expectClose(getParameterValue(processor, "isEqEnabled"), 1.0f, "isEqEnabled default");
        expectClose(getParameterValue(processor, "isGateEnabled"), 1.0f, "isGateEnabled default");
        expectClose(getParameterValue(processor, "isAmpEnabled"), 1.0f, "isAmpEnabled default");
        expectClose(getParameterValue(processor, "isCabEnabled"), 1.0f, "isCabEnabled default");
        expectClose(getParameterValue(processor, "cabLowCut"), 80.0f, "cabLowCut default");
        expectClose(getParameterValue(processor, "isPedalEnabled"), 1.0f, "isPedalEnabled default");
        expectClose(getParameterValue(processor, "pedalDrive"), 4.0f, "pedalDrive default");
        expectClose(getParameterValue(processor, "pedalTone"), 65.0f, "pedalTone default");
        expectClose(getParameterValue(processor, "pedalLevel"), 0.0f, "pedalLevel default");
        expectClose(getParameterValue(processor, "conditionProfile"), 0.0f, "conditionProfile default");
        expectClose(getParameterValue(processor, "conditionAmount"), 0.0f, "conditionAmount default");
    }

    void testStateRoundTrip() {
        ProfilerAudioProcessor source;
        setParameterValue(source, "master", 25.0f);
        setParameterValue(source, "gain", -4.0f);
        setParameterValue(source, "bass", 6.0f);
        setParameterValue(source, "highMid", -3.0f);
        setParameterValue(source, "midFreq", 750.0f);
        setParameterValue(source, "isMute", 1.0f);
        setParameterValue(source, "isEqEnabled", 0.0f);

        juce::MemoryBlock state;
        source.getStateInformation(state);
        expect(state.getSize() > 0, "Saved state should not be empty.");

        ProfilerAudioProcessor restored;
        restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));

        expectClose(getParameterValue(restored, "master"), 25.0f, "restored master");
        expectClose(getParameterValue(restored, "gain"), -4.0f, "restored gain");
        expectClose(getParameterValue(restored, "bass"), 6.0f, "restored bass");
        expectClose(getParameterValue(restored, "highMid"), -3.0f, "restored highMid");
        expectClose(getParameterValue(restored, "midFreq"), 750.0f, "restored midFreq");
        expectClose(getParameterValue(restored, "isMute"), 1.0f, "restored isMute");
        expectClose(getParameterValue(restored, "isEqEnabled"), 0.0f, "restored isEqEnabled");

        for (const float endpoint : {0.0f, 1.0f}) {
            for (auto* parameter : source.getParameters()) {
                parameter->setValueNotifyingHost(endpoint);
            }
            source.getStateInformation(state);
            restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
            for (auto* parameter : source.getParameters()) {
                const auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter);
                if (ranged != nullptr) {
                    const auto id = ranged->getParameterID();
                    expectClose(getParameterValue(restored, id), getParameterValue(source, id), "restored " + id);
                }
            }
        }
    }

    void testChainLayoutRoundTrip() {
        SignalChain::Layout layout;
        expect(layout.slotFor(SignalChain::Stage::Amp) == 2, "Default Amp slot should be 2.");
        expect(layout.slotFor(SignalChain::Stage::Cab) == 4, "Default Cab slot should be 4.");
        expect(layout.slotFor(SignalChain::Stage::Eq) == 6, "Default EQ slot should be 6.");
        expect(!layout.contains(SignalChain::Stage::Pedal), "Default layout should not include a pedal.");
        expect(layout.isValid(), "Default layout should be valid.");
        expect(SignalChain::Layout::fromPacked(0xFFFFFFFFu).isValid(),
               "Invalid packed layout should fall back to the default.");

        layout.moveSlot(2, 5);
        layout.moveSlot(4, 1);
        layout.moveSlot(6, 3);
        expect(layout.slotFor(SignalChain::Stage::Cab) == 1, "Cab should move to slot 1.");
        expect(layout.slotFor(SignalChain::Stage::Eq) == 3, "EQ should move to slot 3.");
        expect(layout.slotFor(SignalChain::Stage::Amp) == 5, "Amp should move to slot 5.");

        const auto order = layout.processingOrder();
        expect(order[0] == SignalChain::Stage::Cab, "Left-most movable block should process first.");
        expect(order[1] == SignalChain::Stage::Eq, "Middle movable block should process second.");
        expect(order[2] == SignalChain::Stage::Amp, "Right-most movable block should process last.");

        layout.place(SignalChain::Stage::Pedal, 2);
        expect(layout.contains(SignalChain::Stage::Pedal), "Placing a pedal should add it to the chain.");
        expect(layout.atSlot(2) == SignalChain::Stage::Pedal, "Pedal should occupy the chosen slot.");

        ProfilerAudioProcessor source;
        source.setChainLayout(layout);
        expect(source.getChainLayout().slotFor(SignalChain::Stage::Amp) == 5, "Processor should store the Amp slot.");
        expect(source.getChainLayout().slotFor(SignalChain::Stage::Cab) == 1, "Processor should store the Cab slot.");
        expect(source.getChainLayout().slotFor(SignalChain::Stage::Eq) == 3, "Processor should store the EQ slot.");
        expect(source.getChainLayout().slotFor(SignalChain::Stage::Pedal) == 2, "Processor should store the Pedal slot.");

        juce::MemoryBlock state;
        source.getStateInformation(state);
        ProfilerAudioProcessor restored;
        restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        expect(restored.getChainLayout().packed() == layout.packed(),
               "Chain layout should survive processor state round-trip.");

        restored.resetChainLayout();
        expect(restored.getChainLayout().packed() == SignalChain::defaultPacked,
               "Reset should restore Amp/Cab/EQ to slots 2/4/6.");

        expect(SignalChain::visualColumn(SignalChain::downSlot) == 7,
               "The wrap node should stay at the right end of the upper row.");
        expect(SignalChain::visualRow(SignalChain::returnSlot) == 1, "The chain should continue on a second row.");
        expect(SignalChain::visualColumn(SignalChain::returnSlot) == 0,
               "The second row should start at the left, like a line wrap.");
        expect(SignalChain::visualColumn(SignalChain::outputSlot) == 7,
               "The output should sit at the right end of the second row.");

        SignalChain::Layout wrapped;
        wrapped.moveSlot(6, SignalChain::chainSlotAt(1, 6));
        wrapped.place(SignalChain::Stage::Pedal, SignalChain::chainSlotAt(1, 1));
        const auto wrappedOrder = wrapped.processingOrder();
        expect(wrappedOrder[0] == SignalChain::Stage::Amp, "Upper-row Amp should still process first.");
        expect(wrappedOrder[1] == SignalChain::Stage::Cab, "Upper-row Cab should process before the lower row.");
        expect(wrappedOrder[2] == SignalChain::Stage::Pedal,
               "The leftmost lower-row block should process first on that row.");
        expect(wrappedOrder[3] == SignalChain::Stage::Eq,
               "The rightmost lower-row block should process last.");

        ProfilerAudioProcessor wrappedSource;
        wrappedSource.setChainLayout(wrapped);
        juce::MemoryBlock wrappedState;
        wrappedSource.getStateInformation(wrappedState);
        ProfilerAudioProcessor wrappedRestored;
        wrappedRestored.setStateInformation(wrappedState.getData(), static_cast<int>(wrappedState.getSize()));
        expect(wrappedRestored.getChainLayout().packed() == wrapped.packed(),
               "A block on the lower row should survive processor state round-trip.");
        expect(wrappedRestored.getChainLayout().slotFor(SignalChain::Stage::Eq) == SignalChain::chainSlotAt(1, 6),
               "The lower-row EQ slot should survive processor state round-trip.");

        SignalChain::Layout duplicates;
        duplicates.place(SignalChain::Stage::Amp, 3);
        expect(duplicates.count(SignalChain::Stage::Amp) == 2, "Placing an amp should keep the existing one.");
        expect(duplicates.atSlot(2) == SignalChain::Stage::Amp, "The original amp should stay in place.");
        expect(duplicates.atSlot(3) == SignalChain::Stage::Amp, "The new amp should occupy the chosen slot.");
        const auto duplicateOrder = duplicates.processingOrder();
        expect(duplicateOrder[0] == SignalChain::Stage::Amp, "The first amp should process first.");
        expect(duplicateOrder[1] == SignalChain::Stage::Amp, "The second amp should process immediately after the first.");
        duplicates.clear(3);
        expect(duplicates.count(SignalChain::Stage::Amp) == 1, "Clearing a slot should remove only that amp.");
        duplicates.clearAll();
        expect(duplicates.occupiedCount() == 0, "Clear all should empty every chain slot.");
        expect(!duplicates.contains(SignalChain::Stage::Amp), "Clear all should remove every amp.");
        expect(!duplicates.contains(SignalChain::Stage::Cab), "Clear all should remove the cabinet.");
        expect(!duplicates.contains(SignalChain::Stage::Eq), "Clear all should remove the EQ.");

        ProfilerAudioProcessor clearedChain;
        clearedChain.setChainSlotBypassed(2, true);
        clearedChain.clearAllChainBlocks();
        expect(clearedChain.getChainLayout().occupiedCount() == 0,
               "Clear all blocks should empty the processor chain.");
        expect(!clearedChain.isChainSlotBypassed(2),
               "Clearing every block should drop bypass on the removed amp.");
        juce::MemoryBlock clearedState;
        clearedChain.getStateInformation(clearedState);
        ProfilerAudioProcessor clearedRestored;
        clearedRestored.setStateInformation(clearedState.getData(), static_cast<int>(clearedState.getSize()));
        expect(clearedRestored.getChainLayout().occupiedCount() == 0,
               "An emptied chain should survive processor state round-trip.");

        ProfilerAudioProcessor singleAmp;
        prepareProcessor(singleAmp, 44100.0, 256);
        setParameterValue(singleAmp, "gain", 6.0f);
        const auto oneAmpRms = processSineAndMeasureRms(singleAmp);
        ProfilerAudioProcessor doubledAmp;
        auto doubledLayout = doubledAmp.getChainLayout();
        doubledLayout.place(SignalChain::Stage::Amp, 3);
        doubledAmp.setChainLayout(doubledLayout);
        prepareProcessor(doubledAmp, 44100.0, 256);
        doubledAmp.setEditingChainSlot(2);
        setParameterValue(doubledAmp, "gain", 6.0f);
        doubledAmp.setEditingChainSlot(3);
        setParameterValue(doubledAmp, "gain", 6.0f);
        const auto twoAmpRms = processSineAndMeasureRms(doubledAmp);
        expect(twoAmpRms > oneAmpRms * 1.5f, "Each amp block should apply its own gain.");

        ProfilerAudioProcessor reordered;
        reordered.setChainLayout(layout);
        prepareProcessor(reordered, 44100.0, 256);
        setParameterValue(reordered, "gain", 6.0f);
        const auto boostedRms = processSineAndMeasureRms(reordered);
        reordered.releaseResources();
        expect(boostedRms > 0.01f, "Amp gain should still apply after the chain is reordered.");
    }

    void testProcessBlockSmoke() {
        ProfilerAudioProcessor processor;
        prepareProcessor(processor, 44100.0, 128);

        juce::AudioBuffer<float> buffer(2, 128);
        fillBuffer(buffer, 0.1f);
        juce::MidiBuffer midi;

        processor.processBlock(buffer, midi);

        expect(allSamplesFinite(buffer), "Processed samples should stay finite.");
        expect(buffer.getMagnitude(0, buffer.getNumSamples()) > 0.0f,
               "Processor should leave an audible signal for a non-muted input.");
        expect(processor.getRmsLevelInput() > -40.0f, "Input meter should react to incoming audio.");
        processor.releaseResources();
    }

    void testMuteClearsBuffer() {
        ProfilerAudioProcessor processor;
        setParameterValue(processor, "isMute", 1.0f);
        prepareProcessor(processor, 44100.0, 128);

        juce::AudioBuffer<float> buffer(2, 128);
        fillBuffer(buffer, 0.5f);
        juce::MidiBuffer midi;

        processor.processBlock(buffer, midi);

        expectClose(buffer.getMagnitude(0, buffer.getNumSamples()), 0.0f, "muted buffer magnitude");
        expect(processor.getRmsLevelInput() > -20.0f, "Input meter should still see audio while muted.");
        expectClose(processor.getRmsLevelOutput(), -60.0f, "Output meter should go silent while muted");
        processor.releaseResources();
    }

    void testMasterZeroSilencesBuffer() {
        ProfilerAudioProcessor processor;
        setParameterValue(processor, "master", 0.0f);
        prepareProcessor(processor, 44100.0, 256);

        const auto rms = processSineAndMeasureRms(processor);

        expect(rms <= 0.001f, "Master volume at zero should silence the processed output.");
        processor.releaseResources();
    }

    void testNoiseGateZeroBypasses() {
        ProfilerAudioProcessor processor;
        setParameterValue(processor, "noise", 0.0f);
        prepareProcessor(processor, 44100.0, 256);

        const auto rms = processSineAndMeasureRms(processor);

        expect(rms > 0.01f, "Noise gate at zero should bypass and pass signal.");
        processor.releaseResources();
    }

    void testNoiseGateDepthAndDecay() {
        // A tone 13 dB under the gate threshold: a deep gate removes it, a shallow one only lowers it.
        const auto measure = [this](float depth, float decayMs) {
            ProfilerAudioProcessor processor;
            setParameterValue(processor, "noise", 20.0f);
            setParameterValue(processor, "noiseDepth", depth);
            setParameterValue(processor, "noiseDecay", decayMs);
            prepareProcessor(processor, 48000.0, 256);

            juce::AudioBuffer<float> buffer(2, 256);
            juce::MidiBuffer midi;
            float rms = 0.0f;
            for (int block = 0; block < 60; ++block) {
                fillSineBuffer(buffer, 48000.0, 440.0f, 0.003f);
                processor.processBlock(buffer, midi);
                expect(allSamplesFinite(buffer), "Gate output should stay finite.");
                rms = buffer.getRMSLevel(0, 0, buffer.getNumSamples());
            }
            processor.releaseResources();
            return rms;
        };

        const auto shallow = measure(2.0f, 250.0f);
        const auto deep = measure(10.0f, 250.0f);
        expect(shallow > 1.0e-4f, "A 2:1 gate should still pass the quiet tone, rms " + juce::String(shallow, 6));
        expect(deep < shallow * 0.1f,
               "A 10:1 gate should remove the quiet tone, deep " + juce::String(deep, 6) + " shallow " + juce::String(shallow, 6));

        const auto fast = measure(3.0f, 20.0f);
        const auto slow = measure(3.0f, 500.0f);
        expect(std::isfinite(fast) && std::isfinite(slow), "Decay extremes should stay finite.");
    }

    void testGainChangesOutputLevel() {
        ProfilerAudioProcessor unityProcessor;
        prepareProcessor(unityProcessor, 44100.0, 256);
        const auto unityRms = processSineAndMeasureRms(unityProcessor);
        unityProcessor.releaseResources();

        ProfilerAudioProcessor boostedProcessor;
        setParameterValue(boostedProcessor, "gain", 6.0f);
        prepareProcessor(boostedProcessor, 44100.0, 256);
        const auto boostedRms = processSineAndMeasureRms(boostedProcessor);
        boostedProcessor.releaseResources();

        ProfilerAudioProcessor cutProcessor;
        setParameterValue(cutProcessor, "gain", -6.0f);
        prepareProcessor(cutProcessor, 44100.0, 256);
        const auto cutRms = processSineAndMeasureRms(cutProcessor);
        cutProcessor.releaseResources();

        expect(unityRms > 0.01f, "Unity-gain processor should produce measurable signal.");
        expect(boostedRms > unityRms * 1.35f, "Positive gain should increase output RMS.");
        expect(cutRms < unityRms * 0.80f, "Negative gain should decrease output RMS.");
    }

    void testSilentInputStaysSilent() {
        ProfilerAudioProcessor processor;
        prepareProcessor(processor, 48000.0, 512);

        juce::AudioBuffer<float> buffer(2, 512);
        buffer.clear();
        juce::MidiBuffer midi;

        processor.processBlock(buffer, midi);

        expect(allSamplesFinite(buffer), "Silent processed buffer should stay finite.");
        expectClose(buffer.getMagnitude(0, buffer.getNumSamples()), 0.0f, "silent input output magnitude");
        processor.releaseResources();
    }

    void testPrepareBlockSizes() {
        const int blockSizes[] = {1, 16, 128, 512};
        const double sampleRates[] = {44100.0, 48000.0};

        for (const auto sampleRate : sampleRates) {
            for (const auto blockSize : blockSizes) {
                ProfilerAudioProcessor processor;
                prepareProcessor(processor, sampleRate, blockSize);

                juce::AudioBuffer<float> buffer(2, blockSize);
                fillSineBuffer(buffer, sampleRate, 1000.0f, 0.2f);
                juce::MidiBuffer midi;

                processor.processBlock(buffer, midi);
                expect(allSamplesFinite(buffer),
                       "Processed buffer should stay finite for sample rate " + juce::String(sampleRate) +
                           " and block size " + juce::String(blockSize));
                processor.releaseResources();
            }
        }
    }

    void testReleaseAndReprepare() {
        ProfilerAudioProcessor processor;
        prepareProcessor(processor, 44100.0, 128);

        juce::AudioBuffer<float> firstBuffer(2, 128);
        fillSineBuffer(firstBuffer, 44100.0, 1000.0f, 0.2f);
        juce::MidiBuffer midi;
        processor.processBlock(firstBuffer, midi);
        processor.releaseResources();

        prepareProcessor(processor, 48000.0, 64);
        juce::AudioBuffer<float> secondBuffer(2, 64);
        fillSineBuffer(secondBuffer, 48000.0, 1000.0f, 0.2f);
        processor.processBlock(secondBuffer, midi);

        expect(allSamplesFinite(firstBuffer), "First processed buffer should stay finite.");
        expect(allSamplesFinite(secondBuffer), "Reprepared processed buffer should stay finite.");
        expect(secondBuffer.getMagnitude(0, secondBuffer.getNumSamples()) > 0.0f,
               "Reprepared processor should still produce signal.");
        processor.releaseResources();
    }

    void testConditionStaysOnTheAmp() {
        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 256;
        const char* model =
            R"({"in_shape":[null,null,1],"in_skip":0,"layers":[{"type":"dense","activation":"","shape":[null,null,1],"weights":[[[1.0]],[0.0]]}]})";

        auto floorRms = [&](int pedalSlot, int ampSlot) {
            ProfilerAudioProcessor processor;
            expect(loadAmpJson(processor, model), "Unity amp should load.");
            SignalChain::Layout layout;
            clearMovableSlots(layout);
            if (pedalSlot >= 0) {
                layout.place(SignalChain::Stage::Pedal, pedalSlot);
            }
            layout.place(SignalChain::Stage::Amp, ampSlot);
            processor.setChainLayout(layout);
            silenceOtherStages(processor);
            setParameterValue(processor, "isAmpEnabled", 1.0f);
            setParameterValue(processor, "isPedalEnabled", pedalSlot >= 0 ? 1.0f : 0.0f);
            setParameterValue(processor, "pedalModel", 2.0f);
            setParameterValue(processor, "pedalDrive", 0.0f);
            setParameterValue(processor, "pedalLevel", -12.0f);
            setParameterValue(processor, "conditionProfile", 3.0f);
            setParameterValue(processor, "conditionAmount", 100.0f);
            prepareProcessor(processor, sampleRate, blockSize);

            juce::AudioBuffer<float> buffer(2, blockSize);
            juce::MidiBuffer midi;
            double energy = 0.0;
            constexpr int measured = 24;
            for (int block = 0; block < 16 + measured; ++block) {
                buffer.clear();
                processor.processBlock(buffer, midi);
                if (block >= 16) {
                    energy += buffer.getRMSLevel(0, 0, blockSize);
                }
            }
            processor.releaseResources();
            return static_cast<float>(energy / measured);
        };

        const auto ampOnly = floorRms(-1, SignalChain::chainSlotForMovableIndex(0));
        const auto pedalBefore = floorRms(SignalChain::chainSlotForMovableIndex(0), SignalChain::chainSlotForMovableIndex(1));
        const auto pedalAfter = floorRms(SignalChain::chainSlotForMovableIndex(1), SignalChain::chainSlotForMovableIndex(0));

        expect(ampOnly > 0.001f, "Raw condition should be audible on a silent amp. rms " + juce::String(ampOnly, 5));
        expect(pedalBefore > ampOnly * 0.7f,
               "A pedal placed before the amp should not eat the amp floor. before " + juce::String(pedalBefore, 5) +
                   " amp " + juce::String(ampOnly, 5));
        expect(pedalAfter < pedalBefore * 0.6f,
               "A pedal placed after the amp should sit on the conditioned amp. after " + juce::String(pedalAfter, 5) +
                   " before " + juce::String(pedalBefore, 5));
    }

    void testMissingAssetFiles() {
        ProfilerAudioProcessor processor;
        const auto missingFile = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                     .getChildFile("profiler-missing-test-file.wav");

        expect(!missingFile.existsAsFile(), "Missing-file fixture should not exist.");
        expect(!processor.loadIRFile(missingFile), "Missing IR file should be rejected.");
        expect(!processor.isIRLoaded(), "Missing IR file should not mark IR as loaded.");

        expect(!processor.loadAmpFile(missingFile), "Missing amp file should be rejected.");
        expect(!processor.isAmpFileLoaded(), "Missing amp file should not mark amp as loaded.");

        processor.unloadIRFile();
        processor.unloadAmpFile();
        expect(!processor.isIRLoaded(), "Unloaded IR should stay unloaded.");
        expect(!processor.isAmpFileLoaded(), "Unloaded amp should stay unloaded.");
    }

    void silenceOtherStages(ProfilerAudioProcessor& processor) {
        setParameterValue(processor, "isEqEnabled", 0.0f);
        setParameterValue(processor, "isGateEnabled", 0.0f);
        setParameterValue(processor, "isPedalEnabled", 0.0f);
        setParameterValue(processor, "isCabEnabled", 0.0f);
        setParameterValue(processor, "gain", 0.0f);
        setParameterValue(processor, "master", 50.0f);
    }

    bool loadAmpJson(ProfilerAudioProcessor& processor, const char* json) {
        return processor.loadAmpFromMemory(json, std::strlen(json));
    }

    void clearMovableSlots(SignalChain::Layout& layout) {
        for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
            layout.clear(SignalChain::chainSlotForMovableIndex(index));
        }
    }

    bool samplesAreFinite(const juce::AudioBuffer<float>& buffer) {
        for (int channel = 0; channel < buffer.getNumChannels(); ++channel) {
            const auto* samples = buffer.getReadPointer(channel);
            for (int sample = 0; sample < buffer.getNumSamples(); ++sample) {
                if (!std::isfinite(samples[sample]) || std::abs(samples[sample]) > 8.0f) {
                    return false;
                }
            }
        }
        return true;
    }

    void testEffectChain() {
        expect(Fx::parameterCount() > 100, "Effect catalog should expose the studio modules.");
        expect(Fx::moduleFor(SignalChain::Stage::ReverbShimmer) != nullptr, "Shimmer module should exist.");
        expect(Fx::moduleFor(SignalChain::Stage::Amp) == nullptr, "Amp stays outside the effect catalog.");

        SignalChain::Layout shimmer;
        clearMovableSlots(shimmer);
        shimmer.place(SignalChain::Stage::ReverbShimmer, 9);
        const auto restored = SignalChain::Layout::fromPacked(shimmer.packed());
        expect(restored.slotFor(SignalChain::Stage::ReverbShimmer) == 9, "Shimmer should round-trip in slot 9.");
        expect(restored.atSlot(2) == SignalChain::Stage::Empty, "Cleared amp slot should stay empty.");

        constexpr double sampleRate = 44100.0;
        constexpr int blockSize = 256;
        for (int stageValue = static_cast<int>(SignalChain::Stage::PitchHarmonizer);
             stageValue <= static_cast<int>(SignalChain::lastStage);
             ++stageValue) {
            const auto stage = static_cast<SignalChain::Stage>(stageValue);
            ProfilerAudioProcessor processor;
            SignalChain::Layout layout;
            clearMovableSlots(layout);
            layout.place(stage, 1);
            processor.setChainLayout(layout);
            setParameterValue(processor, "isGateEnabled", 0.0f);
            setParameterValue(processor, "master", 50.0f);
            prepareProcessor(processor, sampleRate, blockSize);

            auto renderSine = [&](int blocks) {
                juce::AudioBuffer<float> buffer(2, blockSize);
                juce::MidiBuffer midi;
                for (int block = 0; block < blocks; ++block) {
                    for (int sample = 0; sample < blockSize; ++sample) {
                        const auto value = 0.2f * std::sin(2.0f * juce::MathConstants<float>::pi * 220.0f *
                                                           static_cast<float>(block * blockSize + sample) /
                                                           static_cast<float>(sampleRate));
                        buffer.setSample(0, sample, value);
                        buffer.setSample(1, sample, 0.0f);
                    }
                    processor.processBlock(buffer, midi);
                    if (!samplesAreFinite(buffer)) {
                        return false;
                    }
                }
                return true;
            };

            bool finite = renderSine(8);
            if (const auto* module = Fx::moduleFor(stage)) {
                for (int param = 1; param < module->paramCount; ++param) {
                    const auto& spec = module->params[param];
                    if (spec.type == Fx::ParamType::Bool) {
                        setParameterValue(processor, spec.id, 0.0f);
                    } else if (spec.type == Fx::ParamType::Choice) {
                        setParameterValue(processor, spec.id, 0.0f);
                    } else {
                        setParameterValue(processor, spec.id, spec.minimum);
                    }
                }
                finite = finite && renderSine(4);
                for (int param = 1; param < module->paramCount; ++param) {
                    const auto& spec = module->params[param];
                    if (spec.type == Fx::ParamType::Bool) {
                        setParameterValue(processor, spec.id, 1.0f);
                    } else if (spec.type == Fx::ParamType::Choice) {
                        int lastIndex = 0;
                        if (spec.choices != nullptr) {
                            for (const char* cursor = spec.choices; *cursor != '\0'; ++cursor) {
                                if (*cursor == '|') {
                                    ++lastIndex;
                                }
                            }
                        }
                        setParameterValue(processor, spec.id, static_cast<float>(lastIndex));
                    } else {
                        setParameterValue(processor, spec.id, spec.maximum);
                    }
                }
                finite = finite && renderSine(8);
            }
            processor.releaseResources();
            expect(finite, "Effect stage " + juce::String(stageValue) + " should stay finite.");
        }

        ProfilerAudioProcessor delay;
        SignalChain::Layout delayLayout;
        clearMovableSlots(delayLayout);
        delayLayout.place(SignalChain::Stage::DelayTape, 1);
        delay.setChainLayout(delayLayout);
        setParameterValue(delay, "isGateEnabled", 0.0f);
        setParameterValue(delay, "master", 50.0f);
        setParameterValue(delay, "tapeTime", 80.0f);
        setParameterValue(delay, "tapeFb", 0.0f);
        setParameterValue(delay, "tapeMix", 100.0f);
        setParameterValue(delay, "tapeWow", 0.0f);
        setParameterValue(delay, "tapeSat", 0.0f);
        prepareProcessor(delay, sampleRate, blockSize);

        juce::MidiBuffer midi;
        for (int block = 0; block < 16; ++block) {
            juce::AudioBuffer<float> buffer(2, blockSize);
            buffer.clear();
            delay.processBlock(buffer, midi);
        }

        int peakSample = -1;
        float peak = 0.0f;
        float earlyPeak = 0.0f;
        for (int block = 0; block < 24; ++block) {
            juce::AudioBuffer<float> buffer(2, blockSize);
            buffer.clear();
            if (block == 0) {
                buffer.setSample(0, 0, 1.0f);
            }
            delay.processBlock(buffer, midi);
            for (int sample = 0; sample < blockSize; ++sample) {
                const auto time = block * blockSize + sample;
                const auto magnitude = std::abs(buffer.getSample(0, sample));
                if (time < static_cast<int>(0.02 * sampleRate)) {
                    earlyPeak = std::max(earlyPeak, magnitude);
                }
                if (magnitude > peak) {
                    peak = magnitude;
                    peakSample = time;
                }
            }
        }
        delay.releaseResources();
        expect(earlyPeak < 0.05f, "Wet tape delay should not return the impulse immediately.");
        expect(peak > 0.05f, "Wet tape delay should return the impulse (peak " + juce::String(peak, 4) + ").");
        expect(std::abs(peakSample - static_cast<int>(0.08 * sampleRate)) < static_cast<int>(0.015 * sampleRate),
               "Tape delay peak should land near 80 ms.");

        ProfilerAudioProcessor wet;
        ProfilerAudioProcessor dry;
        SignalChain::Layout plateLayout;
        clearMovableSlots(plateLayout);
        plateLayout.place(SignalChain::Stage::ReverbPlate, 1);
        wet.setChainLayout(plateLayout);
        SignalChain::Layout dryLayout;
        clearMovableSlots(dryLayout);
        dry.setChainLayout(dryLayout);
        for (auto* processor : {&wet, &dry}) {
            setParameterValue(*processor, "isGateEnabled", 0.0f);
            setParameterValue(*processor, "master", 50.0f);
            prepareProcessor(*processor, sampleRate, blockSize);
        }
        setParameterValue(wet, "plateMix", 100.0f);
        setParameterValue(wet, "plateOn", 0.0f);

        float worst = 0.0f;
        for (int block = 0; block < 6; ++block) {
            juce::AudioBuffer<float> wetBuffer(2, blockSize);
            juce::AudioBuffer<float> dryBuffer(2, blockSize);
            for (int sample = 0; sample < blockSize; ++sample) {
                const auto value = 0.15f * std::sin(2.0f * juce::MathConstants<float>::pi * 440.0f *
                                                    static_cast<float>(block * blockSize + sample) / static_cast<float>(sampleRate));
                wetBuffer.setSample(0, sample, value);
                dryBuffer.setSample(0, sample, value);
            }
            wet.processBlock(wetBuffer, midi);
            dry.processBlock(dryBuffer, midi);
            if (block < 2) {
                continue;
            }
            for (int sample = 0; sample < blockSize; ++sample) {
                worst = std::max(worst, std::abs(wetBuffer.getSample(0, sample) - dryBuffer.getSample(0, sample)));
            }
        }
        wet.releaseResources();
        dry.releaseResources();
        expect(worst < 0.002f, "Bypassed plate should match the dry chain after the crossfade.");

        expect(Fx::moduleFor(SignalChain::Stage::DelayTapeExtreme) == nullptr, "Tape Sat should leave the catalog.");
        expect(Fx::moduleFor(SignalChain::Stage::PitchDrop) != nullptr, "Drop pitch shifter should be in the catalog.");
        SignalChain::Layout retired;
        clearMovableSlots(retired);
        retired.slots[0] = SignalChain::Stage::DelayTapeExtreme;
        expect(SignalChain::Layout::fromPacked(retired.packed()).atSlot(SignalChain::chainSlotForMovableIndex(0)) ==
                   SignalChain::Stage::Empty,
               "A saved Tape Sat block should be removed on load.");

        ProfilerAudioProcessor spring;
        SignalChain::Layout springLayout;
        clearMovableSlots(springLayout);
        springLayout.place(SignalChain::Stage::ReverbSpring, 1);
        spring.setChainLayout(springLayout);
        setParameterValue(spring, "isGateEnabled", 0.0f);
        setParameterValue(spring, "master", 50.0f);
        setParameterValue(spring, "springMix", 100.0f);
        setParameterValue(spring, "springBoing", 100.0f);
        setParameterValue(spring, "springDamp", 0.0f);
        setParameterValue(spring, "springDecay", 2.0f);
        prepareProcessor(spring, sampleRate, blockSize);
        float springPeak = 0.0f;
        for (int block = 0; block < 24; ++block) {
            juce::AudioBuffer<float> buffer(2, blockSize);
            for (int sample = 0; sample < blockSize; ++sample) {
                const auto value = 0.2f * std::sin(2.0f * juce::MathConstants<float>::pi * 220.0f *
                                                   static_cast<float>(block * blockSize + sample) /
                                                   static_cast<float>(sampleRate));
                buffer.setSample(0, sample, value);
                buffer.setSample(1, sample, value);
            }
            juce::MidiBuffer springMidi;
            spring.processBlock(buffer, springMidi);
            springPeak = std::max(springPeak, buffer.getMagnitude(0, 0, blockSize));
        }
        spring.releaseResources();
        expect(springPeak < 1.5f, "Spring reverb should not scream over the input.");

        auto renderChainRms = [&](ProfilerAudioProcessor& processor) {
            double energy = 0.0;
            constexpr int blocks = 16;
            for (int block = 0; block < blocks; ++block) {
                juce::AudioBuffer<float> buffer(2, blockSize);
                for (int sample = 0; sample < blockSize; ++sample) {
                    const auto value = 0.1f * std::sin(2.0f * juce::MathConstants<float>::pi * 220.0f *
                                                       static_cast<float>(block * blockSize + sample) /
                                                       static_cast<float>(sampleRate));
                    buffer.setSample(0, sample, value);
                    buffer.setSample(1, sample, value);
                }
                juce::MidiBuffer chainMidi;
                processor.processBlock(buffer, chainMidi);
                if (block >= 8) {
                    energy += static_cast<double>(buffer.getRMSLevel(0, 0, blockSize));
                }
            }
            return static_cast<float>(energy / 8.0);
        };

        const char* doubledModel =
            R"({"in_shape":[null,null,1],"in_skip":0,"layers":[{"type":"dense","activation":"","shape":[null,null,1],"weights":[[[2.0]],[0.0]]}]})";
        ProfilerAudioProcessor amps;
        expect(loadAmpJson(amps, doubledModel), "Doubling amp model should load.");
        SignalChain::Layout ampLayout;
        clearMovableSlots(ampLayout);
        const auto firstAmp = SignalChain::chainSlotForMovableIndex(0);
        const auto secondAmp = SignalChain::chainSlotForMovableIndex(1);
        ampLayout.place(SignalChain::Stage::Amp, firstAmp);
        ampLayout.place(SignalChain::Stage::Amp, secondAmp);
        amps.setChainLayout(ampLayout);
        silenceOtherStages(amps);
        setParameterValue(amps, "isAmpEnabled", 1.0f);
        setParameterValue(amps, "master", 50.0f);
        setParameterValue(amps, "gain", 0.0f);
        prepareProcessor(amps, sampleRate, blockSize);
        expect(amps.getChainLayout().count(SignalChain::Stage::Amp) == 2, "Two amp blocks should sit on the chain.");
        const auto bothAmps = renderChainRms(amps);
        amps.setChainSlotBypassed(firstAmp, true);
        const auto secondAmpOnly = renderChainRms(amps);
        amps.setChainSlotBypassed(firstAmp, false);
        amps.setChainSlotBypassed(secondAmp, true);
        const auto firstAmpOnly = renderChainRms(amps);
        amps.setChainSlotBypassed(firstAmp, true);
        const auto noAmps = renderChainRms(amps);
        amps.releaseResources();
        expect(secondAmpOnly > noAmps * 1.5f, "The amp that was already loaded should keep its model.");
        expect(firstAmpOnly < secondAmpOnly * 0.75f, "A second amp block should not copy the loaded model.");
        expect(std::abs(bothAmps - secondAmpOnly) < secondAmpOnly * 0.4f,
               "The empty amp should not stack a second copy of the same model.");

        ProfilerAudioProcessor tuned;
        SignalChain::Layout tuneLayout;
        clearMovableSlots(tuneLayout);
        tuneLayout.place(SignalChain::Stage::PitchDrop, 1);
        tuneLayout.place(SignalChain::Stage::Tuner, 2);
        tuned.setChainLayout(tuneLayout);
        setParameterValue(tuned, "isGateEnabled", 0.0f);
        setParameterValue(tuned, "master", 50.0f);
        setParameterValue(tuned, "dropSemi", -12.0f);
        setParameterValue(tuned, "dropMix", 100.0f);
        setParameterValue(tuned, "dropLatency", 20.0f);
        setParameterValue(tuned, "tunMode", 0.0f);
        prepareProcessor(tuned, sampleRate, blockSize);
        for (int block = 0; block < 48; ++block) {
            juce::AudioBuffer<float> buffer(2, blockSize);
            for (int sample = 0; sample < blockSize; ++sample) {
                const auto value = 0.25f * std::sin(2.0f * juce::MathConstants<float>::pi * 220.0f *
                                                    static_cast<float>(block * blockSize + sample) /
                                                    static_cast<float>(sampleRate));
                buffer.setSample(0, sample, value);
                buffer.setSample(1, sample, value);
            }
            juce::MidiBuffer tuneMidi;
            tuned.processBlock(buffer, tuneMidi);
        }
        Fx::TunerSnapshot snapshot;
        const auto read = tuned.readTuner(snapshot);
        tuned.releaseResources();
        expect(read && snapshot.count == 1, "Tuner should lock onto the direct input.");
        expect(std::abs(snapshot.midi[0] - 57) <= 1, "Tuner should report the input pitch, not the dropped signal.");
    }

    void testAmpModelResidualAndBypass() {
        constexpr double sampleRate = 44100.0;
        constexpr int blockSize = 256;
        const char* zeroModel =
            R"({"in_shape":[null,null,1],"in_skip":0,"layers":[{"type":"dense","activation":"","shape":[null,null,1],"weights":[[[0.0]],[0.0]]}]})";
        const char* residualModel =
            R"({"in_shape":[null,null,1],"in_skip":1,"layers":[{"type":"dense","activation":"","shape":[null,null,1],"weights":[[[0.0]],[0.0]]}]})";
        const char* attenuatedModel =
            R"({"in_shape":[null,null,1],"in_skip":1,"out_gain":-6.0,"layers":[{"type":"dense","activation":"","shape":[null,null,1],"weights":[[[0.0]],[0.0]]}]})";

        ProfilerAudioProcessor dry;
        silenceOtherStages(dry);
        prepareProcessor(dry, sampleRate, blockSize);
        const auto dryRms = processSineAndMeasureRms(dry, blockSize, 32);
        dry.releaseResources();
        expect(dryRms > 0.05f, "Dry amp path should pass the test tone.");

        ProfilerAudioProcessor replaced;
        silenceOtherStages(replaced);
        expect(loadAmpJson(replaced, zeroModel), "Zero model should load.");
        prepareProcessor(replaced, sampleRate, blockSize);
        const auto replacedRms = processSineAndMeasureRms(replaced, blockSize, 8);
        expect(replacedRms < 0.01f, "A model without in_skip should replace the dry signal.");

        setParameterValue(replaced, "isAmpEnabled", 0.0f);
        const auto bypassedRms = processSineAndMeasureRms(replaced, blockSize, 32);
        expect(std::abs(bypassedRms - dryRms) < dryRms * 0.15f,
               "Disabling the amp should restore the dry signal after the crossfade.");

        setParameterValue(replaced, "isAmpEnabled", 1.0f);
        const auto restoredRms = processSineAndMeasureRms(replaced, blockSize, 8);
        expect(restoredRms < 0.01f, "Re-enabling the amp should settle back to the model within one crossfade.");
        replaced.releaseResources();

        ProfilerAudioProcessor residual;
        silenceOtherStages(residual);
        expect(loadAmpJson(residual, residualModel), "Residual model should load.");
        prepareProcessor(residual, sampleRate, blockSize);
        const auto residualRms = processSineAndMeasureRms(residual, blockSize, 32);
        expect(std::abs(residualRms - dryRms) < dryRms * 0.15f,
               "in_skip should add the dry signal back onto a zero network.");
        residual.releaseResources();

        ProfilerAudioProcessor attenuated;
        silenceOtherStages(attenuated);
        expect(loadAmpJson(attenuated, attenuatedModel), "Attenuated residual model should load.");
        prepareProcessor(attenuated, sampleRate, blockSize);
        const auto attenuatedRms = processSineAndMeasureRms(attenuated, blockSize, 32);
        expect(std::abs(attenuatedRms - dryRms * 0.5f) < dryRms * 0.12f,
               "out_gain should scale the model output in decibels.");
        attenuated.releaseResources();
    }

    juce::String makeWeightArray(int count, std::uint32_t seed) {
        juce::String weights = "[";
        std::uint32_t state = seed;
        for (int index = 0; index < count; ++index) {
            state = state * 1664525u + 1013904223u;
            const float value = (static_cast<float>(state >> 8) / static_cast<float>(1u << 24)) * 0.02f - 0.01f;
            if (index > 0) {
                weights << ",";
            }
            weights << juce::String(value, 8);
        }
        weights << "]";
        return weights;
    }

    juce::String makeA2Submodel(int channels, int weightCount, std::uint32_t seed) {
        juce::String activation = "[";
        juce::String gating = "[";
        juce::String secondary = "[";
        for (int index = 0; index < 23; ++index) {
            if (index > 0) {
                activation << ",";
                gating << ",";
                secondary << ",";
            }
            activation << R"({"type":"LeakyReLU","negative_slope":0.01})";
            gating << R"("none")";
            secondary << "null";
        }
        activation << "]";
        gating << "]";
        secondary << "]";

        juce::String json;
        json << R"({"version":"0.7.0","architecture":"WaveNet","config":{"layers":[{"input_size":1,"condition_size":1,"head":{"out_channels":1,"kernel_size":16,"bias":true},"channels":)"
             << channels
             << R"(,"kernel_sizes":[6,6,6,6,6,6,6,6,6,6,6,6,6,6,15,15,6,6,6,6,6,6,6],"dilations":[1,3,7,17,41,101,239,1,3,7,17,41,101,239,1,13,1,3,7,17,41,101,239],"activation":)"
             << activation << R"(,"bottleneck":)" << channels
             << R"(,"head1x1":{"active":false,"out_channels":1,"groups":1},"layer1x1":{"active":true,"groups":1},"groups_input":1,"groups_input_mixin":1,"conv_pre_film":{"active":false,"shift":true,"groups":1},"conv_post_film":{"active":false,"shift":true,"groups":1},"input_mixin_pre_film":{"active":false,"shift":true,"groups":1},"input_mixin_post_film":{"active":false,"shift":true,"groups":1},"activation_pre_film":{"active":false,"shift":true,"groups":1},"activation_post_film":{"active":false,"shift":true,"groups":1},"layer1x1_post_film":{"active":false,"shift":true,"groups":1},"head1x1_post_film":{"active":false,"shift":true,"groups":1},"gating_mode":)"
             << gating << R"(,"secondary_activation":)" << secondary
             << R"(,"slimmable":null}],"head":null,"head_scale":0.007143978219080087},"weights":)"
             << makeWeightArray(weightCount, seed) << R"(,"sample_rate":48000})";
        return json;
    }

    juce::File writeSyntheticA2Container() {
        const auto dir = juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile("nam_a2");
        dir.createDirectory();
        const auto file = dir.getChildFile("synthetic-a2.nam");
        juce::String json;
        json << R"({"version":"0.7.0","architecture":"SlimmableContainer","config":{"submodels":[{"max_value":0.5,"model":)"
             << makeA2Submodel(3, 1871, 0xA23u) << R"(},{"max_value":1.0,"model":)"
             << makeA2Submodel(8, 12146, 0xA28u) << R"(}]},"weights":[],"sample_rate":48000})";
        expect(file.replaceWithText(json), "Synthetic A2 fixture should write.");
        return file;
    }

    double measureRealtimeRatio(const juce::File& nam,
                                double sampleRate,
                                int blockSize,
                                SpectraAmp::Quality quality = SpectraAmp::Quality::Full) {
        if (!nam.existsAsFile()) {
            logMessage("Missing " + nam.getFullPathName());
            return -1.0;
        }

        ProfilerAudioProcessor processor;
        silenceOtherStages(processor);
        processor.setNeuralQuality(quality);
        expect(processor.loadAmpFile(nam), "Should load " + nam.getFileName());
        prepareProcessor(processor, sampleRate, blockSize);

        juce::AudioBuffer<float> buffer(2, blockSize);
        juce::MidiBuffer midi;
        for (int warm = 0; warm < 8; ++warm) {
            fillSineBuffer(buffer, sampleRate, 1000.0f, 0.25f);
            processor.processBlock(buffer, midi);
        }

        constexpr int kBlocks = 200;
        const auto started = std::chrono::steady_clock::now();
        for (int block = 0; block < kBlocks; ++block) {
            fillSineBuffer(buffer, sampleRate, 1000.0f, 0.25f);
            processor.processBlock(buffer, midi);
            expect(allSamplesFinite(buffer), nam.getFileName() + " should stay finite.");
        }
        const auto elapsed = std::chrono::steady_clock::now() - started;
        const auto audioSeconds = static_cast<double>(kBlocks * blockSize) / sampleRate;
        const auto wallSeconds = std::chrono::duration<double>(elapsed).count();
        const auto ratio = wallSeconds / audioSeconds;
        logMessage(nam.getFileName() + " block " + juce::String(blockSize) + " ratio " + juce::String(ratio, 3));
        processor.releaseResources();
        return ratio;
    }

    void testNamA2Realtime() {
        const auto fixture = writeSyntheticA2Container();
        expect(fixture.existsAsFile(), "Synthetic A2 fixture should exist.");

        double liteBest = 1.0e9;
        for (int attempt = 0; attempt < 3; ++attempt) {
            liteBest = juce::jmin(liteBest, measureRealtimeRatio(fixture, 48000.0, 512, SpectraAmp::Quality::Light));
        }
        expect(liteBest >= 0.0 && liteBest < 0.5,
               "A2-Lite should stay under realtime at 48 kHz / 512, ratio " + juce::String(liteBest, 3));

#if defined(PROFILER_NAM_OPTIMIZED_BUILD)
        double fullBest = 1.0e9;
        for (int attempt = 0; attempt < 3; ++attempt) {
            fullBest = juce::jmin(fullBest, measureRealtimeRatio(fixture, 48000.0, 512, SpectraAmp::Quality::Full));
        }
        expect(fullBest >= 0.0 && fullBest < 1.0,
               "Optimised A2-Full should stay under realtime at 48 kHz / 512, ratio " + juce::String(fullBest, 3));
#else
        logMessage("Skipping A2-Full realtime assert on a Debug build of spectra_nam.");
#endif
    }

    bool readCloneFixture(const juce::String& name, std::vector<float>& samples) {
        const auto file = juce::File(PROFILER_TEST_FIXTURE_DIR).getChildFile("NamClone").getChildFile(name);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        if (reader == nullptr) {
            return false;
        }
        const auto frames = static_cast<int>(reader->lengthInSamples);
        juce::AudioBuffer<float> buffer(1, frames);
        if (!reader->read(&buffer, 0, frames, 0, true, false)) {
            return false;
        }
        samples.assign(buffer.getReadPointer(0), buffer.getReadPointer(0) + frames);
        return true;
    }

    std::vector<float> renderClone(const juce::File& modelFile,
                                   const std::vector<float>& dry,
                                   SpectraAmp::Quality quality) {
        ProfilerAudioProcessor processor;
        silenceOtherStages(processor);
        processor.setNeuralQuality(quality);
        expect(processor.loadAmpFile(modelFile), "The clone should load.");
        // The reference holds the raw model level.
        setParameterValue(processor, "ampLevelMatch", 0.0f);
        constexpr int blockSize = 512;
        prepareProcessor(processor, AmpCapture::kSampleRate, blockSize);

        std::vector<float> predicted(dry.size(), 0.0f);
        juce::AudioBuffer<float> buffer(2, blockSize);
        juce::MidiBuffer midi;
        for (int offset = 0; offset < static_cast<int>(dry.size()); offset += blockSize) {
            const int count = juce::jmin(blockSize, static_cast<int>(dry.size()) - offset);
            buffer.clear();
            buffer.copyFrom(0, 0, dry.data() + offset, count);
            buffer.copyFrom(1, 0, dry.data() + offset, count);
            processor.processBlock(buffer, midi);
            juce::FloatVectorOperations::copy(predicted.data() + offset, buffer.getReadPointer(0), count);
        }
        processor.releaseResources();
        return predicted;
    }

    // Plays a real trained clone and compares it to the NAM trainer's own render of
    // the same file. See Tests/Fixtures/NamClone/README.md.
    void testNamCloneQuality() {
        const auto modelFile =
            juce::File(PROFILER_TEST_FIXTURE_DIR).getChildFile("NamClone").getChildFile("clone.nam");
        expect(modelFile.existsAsFile(), "The clone fixture is missing: " + modelFile.getFullPathName());

        std::vector<float> dry;
        std::vector<float> full;
        std::vector<float> light;
        const bool loaded = readCloneFixture("dry.wav", dry) && readCloneFixture("reference-full.wav", full) &&
                            readCloneFixture("reference-light.wav", light);
        expect(loaded, "The clone fixture audio should load.");
        // Longer than the network's receptive field, so its start-up is not scored.
        constexpr int warmup = 24'000;
        if (!loaded || dry.size() <= warmup || full.size() != dry.size() || light.size() != dry.size()) {
            expect(false, "The clone fixture files should share one length.");
            return;
        }
        const int scored = static_cast<int>(dry.size()) - warmup;

        // The plugin removes DC with a 35 Hz high-pass after the amp. The trainer does not.
        for (auto* reference : {&full, &light}) {
            juce::dsp::IIR::Filter<float> blocker(
                juce::dsp::IIR::Coefficients<float>::makeHighPass(AmpCapture::kSampleRate, 35.0f));
            for (auto& sample : *reference) {
                sample = blocker.processSample(sample);
            }
        }

        const auto check = [&](SpectraAmp::Quality quality, const std::vector<float>& reference, const char* name) {
            const auto predicted = renderClone(modelFile, dry, quality);
            const auto error = AmpCapture::esr(predicted.data() + warmup, reference.data() + warmup, scored);
            const auto vsDry = AmpCapture::esr(predicted.data() + warmup, dry.data() + warmup, scored);
            logMessage(juce::String(name) + " clone ESR " + juce::String(error, 8) + " vs dry " +
                       juce::String(vsDry, 5));
            expect(error < 0.0001, juce::String(name) + " clone should match the trainer, ESR " +
                                       juce::String(error, 8));
            expect(vsDry > 0.2, juce::String(name) + " clone should change the dry signal, ESR " +
                                    juce::String(vsDry, 5));
        };
        check(SpectraAmp::Quality::Full, full, "Full");
        check(SpectraAmp::Quality::Light, light, "Light");
    }

    float renderSineRms(ProfilerAudioProcessor& processor, double sampleRate, int blockSize, int blockCount) {
        juce::AudioBuffer<float> buffer(2, blockSize);
        juce::MidiBuffer midi;
        for (int block = 0; block < blockCount; ++block) {
            fillSineBuffer(buffer, sampleRate, 1000.0f, 0.25f);
            processor.processBlock(buffer, midi);
            expect(allSamplesFinite(buffer), "Spectra amp sine should stay finite.");
        }
        return getMaximumRmsLevel(buffer);
    }

    void testForkGraph() {
        SignalChain::ForkGraph graph;
        int firstId = 0;
        int secondId = 0;
        expect(SignalChain::createBifurcation(graph, 0, 0, 1, &firstId));
        expect(SignalChain::createBifurcation(graph, 0, 2, 4, &secondId));
        expect(!SignalChain::createBifurcation(graph, 0, 1, 2));
        expect(SignalChain::moveMerge(graph, secondId, 6));
        const auto* second = SignalChain::findForkAt(graph, 0, 2);
        expect(second != nullptr && second->mergeGap == 6);
        expect(second->mix == 0.5f);

        const auto created = SignalChain::previewDrop(SignalChain::Layout{}, graph, 0, 5, true);
        expect(created.kind == SignalChain::DropKind::Slot);
        SignalChain::ForkGraph spaced;
        expect(SignalChain::createBifurcation(spaced, 0, 0, 1));
        expect(SignalChain::createBifurcation(spaced, 0, 2, 4));
        const auto openColumn = SignalChain::previewDrop(SignalChain::Layout{}, spaced, 0, 5, true);
        expect(openColumn.kind == SignalChain::DropKind::NewFork);
        const auto blocked = SignalChain::previewDrop(SignalChain::Layout{}, spaced, 0, 1, true);
        expect(blocked.kind == SignalChain::DropKind::Forbidden);
        const auto inside = SignalChain::previewDrop(SignalChain::Layout{}, spaced, 0, 2, true);
        expect(inside.kind == SignalChain::DropKind::Slot);

        SignalChain::Layout layout;
        layout.clearAll();
        layout.place(SignalChain::Stage::Amp, SignalChain::chainSlotForMovableIndex(0));
        layout.place(SignalChain::Stage::Cab, SignalChain::chainSlotForMovableIndex(3));
        SignalChain::BlockRef from;
        from.column = 0;
        SignalChain::BlockRef to;
        to.column = 3;
        expect(SignalChain::moveBlock(layout, graph, from, to));
        expect(layout.atSlot(SignalChain::chainSlotForMovableIndex(0)) == SignalChain::Stage::Cab);
        expect(layout.atSlot(SignalChain::chainSlotForMovableIndex(3)) == SignalChain::Stage::Amp);

        SignalChain::ForkGraph occupied;
        expect(SignalChain::createBifurcation(occupied, 0, 1, 3));
        expect(SignalChain::setForkLaneStage(occupied, 0, SignalChain::Stage::Amp));
        SignalChain::pruneEmptyForks(occupied);
        expect(occupied.forks.size() == 1);
        expect(SignalChain::setForkLaneStage(occupied, 0, SignalChain::Stage::Empty));
        SignalChain::pruneEmptyForks(occupied);
        expect(occupied.forks.empty());

        SignalChain::ForkGraph sharedRow;
        int leftId = 0;
        int rightId = 0;
        expect(SignalChain::createBifurcation(sharedRow, 0, 0, 2, &leftId));
        expect(SignalChain::createBifurcation(sharedRow, 0, 3, 5, &rightId));
        expect(SignalChain::setForkLaneStage(sharedRow, 0, SignalChain::Stage::Amp));
        expect(SignalChain::setForkLaneStage(sharedRow, 1, SignalChain::Stage::Cab));
        expect(SignalChain::setForkLaneStage(sharedRow, 2, SignalChain::Stage::Eq));
        expect(SignalChain::setForkLaneStage(sharedRow, 3, SignalChain::Stage::Pedal));
        expect(SignalChain::removeFork(sharedRow, rightId));
        expect(sharedRow.forks.size() == 1);
        expect(sharedRow.forks.front().id == leftId);
        expect(SignalChain::forkLaneStage(sharedRow, 0) == SignalChain::Stage::Amp);
        expect(SignalChain::forkLaneStage(sharedRow, 1) == SignalChain::Stage::Cab);
        expect(SignalChain::forkLaneStage(sharedRow, 2) == SignalChain::Stage::Empty);

        ProfilerAudioProcessor routedForks;
        SignalChain::ForkGraph persisted = sharedRow;
        int keptId = 0;
        int droppedId = 0;
        expect(SignalChain::createBifurcation(persisted, 0, 3, 5, &droppedId));
        expect(SignalChain::setForkLaneStage(persisted, 2, SignalChain::Stage::Eq));
        keptId = persisted.forks.front().id;
        routedForks.setForkGraph(persisted);
        expect(routedForks.getForkGraph().forks.size() == 2);
        expect(SignalChain::removeFork(persisted, droppedId));
        routedForks.setForkGraph(persisted);
        const auto remaining = routedForks.getForkGraph();
        expect(remaining.forks.size() == 1);
        expect(remaining.forks.front().id == keptId);
        expect(SignalChain::forkLaneStage(remaining, 0) == SignalChain::Stage::Amp);
        expect(SignalChain::forkLaneStage(remaining, 2) == SignalChain::Stage::Empty);
    }

    void testParallelRoute() {
        ProfilerAudioProcessor source;
        SignalChain::ParallelRoute route;
        route.splitAfter = 1;
        route.mergeAfter = 4;
        route.placePathB(SignalChain::Stage::Amp, 0);
        route.placePathB(SignalChain::Stage::Cab, 2);
        source.setParallelRoute(route);

        juce::MemoryBlock state;
        source.getStateInformation(state);
        ProfilerAudioProcessor restored;
        restored.setStateInformation(state.getData(), static_cast<int>(state.getSize()));
        const auto back = restored.getParallelRoute();
        expect(back.active(), "A saved split should restore as an active route.");
        expect(back.splitAfter == 1, "Split point should round-trip.");
        expect(back.mergeAfter == 4, "Merge point should round-trip.");
        expect(back.pathBAt(0) == SignalChain::Stage::Amp, "Path B amp should round-trip.");
        expect(back.pathBAt(2) == SignalChain::Stage::Cab, "Path B cab should round-trip.");

        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 256;
        SignalChain::Layout empty;
        clearMovableSlots(empty);

        ProfilerAudioProcessor dry;
        silenceOtherStages(dry);
        dry.setChainLayout(empty);
        prepareProcessor(dry, sampleRate, blockSize);
        const auto dryRms = renderSineRms(dry, sampleRate, blockSize, 12);
        dry.releaseResources();
        expect(dryRms > 0.05f, "Dry chain should pass the test tone.");

        ProfilerAudioProcessor routed;
        silenceOtherStages(routed);
        expect(loadAmpJson(routed, halfModel), "Half-gain model should load on the parallel path.");
        routed.setChainLayout(empty);
        SignalChain::ParallelRoute fork;
        fork.splitAfter = 0;
        fork.mergeAfter = SignalChain::movableSlotCount - 1;
        fork.placePathB(SignalChain::Stage::Amp, 0);
        routed.setParallelRoute(fork);
        setParameterValue(routed, "isAmpEnabled", 1.0f);
        setParameterValue(routed, "splitMode", 1.0f);
        setParameterValue(routed, "splitRoute", 0.0f);
        prepareProcessor(routed, sampleRate, blockSize);
        const auto mutedBranch = renderSineRms(routed, sampleRate, blockSize, 12);
        setParameterValue(routed, "splitRoute", 1.0f);
        const auto branchOnly = renderSineRms(routed, sampleRate, blockSize, 12);
        routed.releaseResources();

        expect(std::abs(mutedBranch - dryRms) < dryRms * 0.15f,
               "A/B fully toward path A should ignore the path B amp. dry " + juce::String(dryRms, 4) + " muted " +
                   juce::String(mutedBranch, 4));
        expect(std::abs(branchOnly - dryRms * 0.5f) < dryRms * 0.18f,
               "A/B fully toward path B should play the half-gain amp. dry " + juce::String(dryRms, 4) + " branch " +
                   juce::String(branchOnly, 4));

        ProfilerAudioProcessor dual;
        silenceOtherStages(dual);
        expect(loadAmpJson(dual, unityModel), "Unity model should load for the dual-amp route.");
        SignalChain::Layout mainAmp;
        clearMovableSlots(mainAmp);
        mainAmp.place(SignalChain::Stage::Amp, SignalChain::chainSlotForMovableIndex(1));
        dual.setChainLayout(mainAmp);
        SignalChain::ParallelRoute both;
        both.splitAfter = 0;
        both.mergeAfter = 2;
        both.placePathB(SignalChain::Stage::Amp, 0);
        dual.setParallelRoute(both);
        setParameterValue(dual, "isAmpEnabled", 1.0f);
        setParameterValue(dual, "splitMode", 0.0f);
        setParameterValue(dual, "routeBPolarity", 1.0f);
        prepareProcessor(dual, sampleRate, blockSize);
        const auto cancelled = renderSineRms(dual, sampleRate, blockSize, 12);
        setParameterValue(dual, "routeBPolarity", 0.0f);
        const auto summed = renderSineRms(dual, sampleRate, blockSize, 12);
        dual.releaseResources();

        expect(summed > dryRms * 0.8f, "Two unity amps should stay audible. summed " + juce::String(summed, 4));
        expect(cancelled < summed * 0.15f,
               "Inverting path B should cancel the matching amp. cancelled " + juce::String(cancelled, 4) + " summed " +
                   juce::String(summed, 4));
    }

    void testOutputLimiter() {
        constexpr double rate = 48000.0;
        constexpr int blockSize = 256;
        const auto peakWith = [&](float gainDb, float amplitude, bool limiterOn) {
            ProfilerAudioProcessor processor;
            silenceOtherStages(processor);
            setParameterValue(processor, "output", gainDb);
            setParameterValue(processor, "outputLimiter", limiterOn ? 1.0f : 0.0f);
            prepareProcessor(processor, rate, blockSize);
            juce::AudioBuffer<float> buffer(2, blockSize);
            juce::MidiBuffer midi;
            float peak = 0.0f;
            for (int block = 0; block < 12; ++block) {
                fillSineBuffer(buffer, rate, 1000.0f, amplitude);
                processor.processBlock(buffer, midi);
                expect(allSamplesFinite(buffer), "Limiter output should stay finite.");
                peak = buffer.getMagnitude(0, blockSize);
            }
            processor.releaseResources();
            return peak;
        };

        const auto hotOn = peakWith(12.0f, 0.9f, true);
        const auto hotOff = peakWith(12.0f, 0.9f, false);
        expect(hotOn < 1.0f, "The limiter should keep peaks under 0 dBFS, peak " + juce::String(hotOn, 4));
        expect(hotOn > 0.9f, "The soft knee should still pass a loud signal, peak " + juce::String(hotOn, 4));
        expect(hotOff > 1.5f, "With the limiter off, a hot signal should pass above 0 dBFS, peak " + juce::String(hotOff, 4));

        const auto quietOn = peakWith(0.0f, 0.5f, true);
        const auto quietOff = peakWith(0.0f, 0.5f, false);
        expect(std::abs(quietOn - quietOff) < 1.0e-6f, "Below the knee the limiter must not change the signal.");
    }

    void testAmpLevelMatch() {
        constexpr double rate = 48000.0;
        constexpr int blockSize = 256;
        const char* quiet =
            R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[1.0],"sample_rate":48000,"metadata":{"loudness":-30.0}})";
        const char* calibrated =
            R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[1.0],"sample_rate":48000,"metadata":{"loudness":-30.0,"output_level_dbu":12.0}})";
        const float twelveDb = std::pow(10.0f, 12.0f / 20.0f);

        ProfilerAudioProcessor dry;
        silenceOtherStages(dry);
        prepareProcessor(dry, rate, blockSize);
        const auto dryRms = renderSineRms(dry, rate, blockSize, 16);
        dry.releaseResources();

        ProfilerAudioProcessor matched;
        silenceOtherStages(matched);
        expect(loadAmpJson(matched, quiet), "A model with a stored loudness should load.");
        prepareProcessor(matched, rate, blockSize);
        const auto matchedRms = renderSineRms(matched, rate, blockSize, 24);
        expect(std::abs(matchedRms - dryRms * twelveDb) < dryRms * twelveDb * 0.08f,
               "A -30 dB model should be raised 12 dB to the -18 dB target. rms " + juce::String(matchedRms, 4));

        setParameterValue(matched, "ampLevelMatch", 0.0f);
        const auto rawRms = renderSineRms(matched, rate, blockSize, 24);
        expect(std::abs(rawRms - dryRms) < dryRms * 0.08f, "Level match off should keep the raw model level.");
        matched.releaseResources();

        ProfilerAudioProcessor withCalibration;
        silenceOtherStages(withCalibration);
        expect(loadAmpJson(withCalibration, calibrated), "A calibrated model should load.");
        prepareProcessor(withCalibration, rate, blockSize);
        const auto calibratedRms = renderSineRms(withCalibration, rate, blockSize, 24);
        expect(std::abs(calibratedRms - dryRms) < dryRms * 0.08f,
               "An output calibration takes priority over the loudness match.");
        withCalibration.releaseResources();
    }

    void testPedalCloneLevel() {
        constexpr double rate = 48000.0;
        constexpr int blockSize = 256;
        const char* unity =
            R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[1.0],"sample_rate":48000})";

        SignalChain::Layout layout;
        clearMovableSlots(layout);
        layout.place(SignalChain::Stage::Pedal, SignalChain::chainSlotForMovableIndex(0));

        ProfilerAudioProcessor dry;
        silenceOtherStages(dry);
        dry.setChainLayout(layout);
        prepareProcessor(dry, rate, blockSize);
        const auto dryRms = renderSineRms(dry, rate, blockSize, 16);
        dry.releaseResources();
        expect(dryRms > 0.05f, "Dry path should pass the test tone.");

        ProfilerAudioProcessor clone;
        silenceOtherStages(clone);
        clone.setChainLayout(layout);
        expect(clone.loadPedalFromMemory(unity, std::strlen(unity)), "Unity pedal clone should load.");
        setParameterValue(clone, "isPedalEnabled", 1.0f);
        setParameterValue(clone, "pedalLevel", 0.0f);
        prepareProcessor(clone, rate, blockSize);
        const auto unityRms = renderSineRms(clone, rate, blockSize, 16);
        expect(std::abs(unityRms - dryRms) < dryRms * 0.12f,
               "0 dB should keep the clone level. dry " + juce::String(dryRms, 4) + " clone " + juce::String(unityRms, 4));

        setParameterValue(clone, "pedalLevel", 6.0f);
        const auto boosted = renderSineRms(clone, rate, blockSize, 16);
        const auto sixDb = std::pow(10.0f, 6.0f / 20.0f);
        expect(std::abs(boosted - unityRms * sixDb) < unityRms * sixDb * 0.12f,
               "The level knob should raise the clone. unity " + juce::String(unityRms, 4) + " boosted " +
                   juce::String(boosted, 4));

        setParameterValue(clone, "pedalLevel", -24.0f);
        expect(std::abs(getParameterValue(clone, "pedalLevel") - (-24.0f)) < 0.05f, "Pedal level should reach -24 dB.");
        setParameterValue(clone, "pedalLevel", 24.0f);
        expect(std::abs(getParameterValue(clone, "pedalLevel") - 24.0f) < 0.05f, "Pedal level should reach +24 dB.");
        clone.releaseResources();
    }

    void testChainBlocksStayIndependent() {
        constexpr double rate = 48000.0;
        constexpr int blockSize = 256;
        const char* unity =
            R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[1.0],"sample_rate":48000})";
        const char* half =
            R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[0.5],"sample_rate":48000})";
        const auto slotA = SignalChain::chainSlotForMovableIndex(0);
        const auto slotB = SignalChain::chainSlotForMovableIndex(1);

        SignalChain::Layout layout;
        clearMovableSlots(layout);
        layout.place(SignalChain::Stage::Pedal, slotA);
        layout.place(SignalChain::Stage::Pedal, slotB);

        ProfilerAudioProcessor dry;
        silenceOtherStages(dry);
        SignalChain::Layout empty;
        clearMovableSlots(empty);
        dry.setChainLayout(empty);
        prepareProcessor(dry, rate, blockSize);
        const auto dryRms = renderSineRms(dry, rate, blockSize, 16);
        dry.releaseResources();
        expect(dryRms > 0.05f, "Dry path should pass the test tone.");

        ProfilerAudioProcessor clone;
        silenceOtherStages(clone);
        clone.setChainLayout(layout);
        clone.setEditingChainSlot(slotA);
        expect(clone.loadPedalFromMemory(unity, std::strlen(unity)), "The first pedal should load.");
        setParameterValue(clone, "isPedalEnabled", 1.0f);
        setParameterValue(clone, "pedalLevel", 0.0f);
        clone.setEditingChainSlot(slotB);
        expect(clone.loadPedalFromMemory(half, std::strlen(half)), "The second pedal should load its own model.");
        setParameterValue(clone, "isPedalEnabled", 1.0f);
        setParameterValue(clone, "pedalLevel", 0.0f);
        expect(clone.isPedalLoadedAt(slotA), "The first pedal should keep its model.");
        expect(clone.isPedalLoadedAt(slotB), "The second pedal should keep its model.");
        expect(clone.getActivePedalProfileId().isEmpty(), "A memory load has no catalog id to copy across blocks.");
        prepareProcessor(clone, rate, blockSize);
        const auto stacked = renderSineRms(clone, rate, blockSize, 16);
        clone.releaseResources();
        expect(std::abs(stacked - dryRms * 0.5f) < dryRms * 0.18f,
               "Unity then half should halve the dry level, not apply one model twice. dry " + juce::String(dryRms, 4) +
                   " stacked " + juce::String(stacked, 4));

        SignalChain::Layout eqs;
        clearMovableSlots(eqs);
        const auto eqA = SignalChain::chainSlotForMovableIndex(2);
        const auto eqB = SignalChain::chainSlotForMovableIndex(3);
        eqs.place(SignalChain::Stage::Eq, eqA);
        eqs.place(SignalChain::Stage::Eq, eqB);
        ProfilerAudioProcessor eq;
        eq.setChainLayout(eqs);
        eq.setEditingChainSlot(eqA);
        setParameterValue(eq, "bass", 10.0f);
        eq.setEditingChainSlot(eqB);
        setParameterValue(eq, "bass", -8.0f);
        eq.setEditingChainSlot(eqA);
        expect(std::abs(getParameterValue(eq, "bass") - 10.0f) < 0.05f, "The first EQ should keep its own bass.");
        eq.setEditingChainSlot(eqB);
        expect(std::abs(getParameterValue(eq, "bass") - (-8.0f)) < 0.05f, "The second EQ should keep its own bass.");
    }

    static constexpr char unityModel[] =
        R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[1.0],"sample_rate":48000})";
    static constexpr char halfModel[] =
        R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[0.5],"sample_rate":48000})";
    static constexpr char brokenModel[] =
        R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[],"sample_rate":48000})";

    void testInvalidPayload() {
        SpectraAmp amp;
        expect(amp.load(nullptr, 1) == SpectraAmp::LoadStatus::Invalid);
        expect(amp.load(halfModel, 0) == SpectraAmp::LoadStatus::Invalid);
        const std::string tooLarge(32u * 1024u * 1024u + 1u, ' ');
        expect(amp.load(tooLarge.data(), tooLarge.size()) == SpectraAmp::LoadStatus::Invalid);
        expect(!amp.isLoaded());
    }

    void testLegacyModel() {
        SpectraAmp amp;
        constexpr char legacy[] = R"({"in_shape":[null,null,1],"layers":[]})";
        expect(amp.load(legacy, sizeof(legacy) - 1) == SpectraAmp::LoadStatus::NotNeural);
        expect(!amp.isLoaded());
        expect(amp.load(brokenModel, sizeof(brokenModel) - 1) == SpectraAmp::LoadStatus::Invalid);
        expect(!amp.isLoaded());
    }

    void testUnknownArchitecture() {
        SpectraAmp amp;
        constexpr char unknown[] = R"({"version":"0.5.4","architecture":"Unknown","config":{},"weights":[1.0]})";
        expect(amp.load(unknown, sizeof(unknown) - 1) == SpectraAmp::LoadStatus::Invalid);
        expect(!amp.isLoaded());
    }

    void testLoadBeforePrepare() {
        SpectraAmp amp;
        expect(amp.load(halfModel, sizeof(halfModel) - 1) == SpectraAmp::LoadStatus::Loaded);
        const float input = 0.6f;
        float output = -1.0f;
        expect(!amp.render(0, &input, &output, 1));
        expectEquals(output, -1.0f);
        amp.prepare(48000.0, 64);
        expect(amp.render(0, &input, &output, 1));
        expectClose(output, 0.3f, "Prepared model");
    }

    void testReplaceModel() {
        SpectraAmp amp;
        amp.prepare(48000.0, 64);
        const float input = 0.4f;
        float output = 0.0f;
        expect(amp.load(halfModel, sizeof(halfModel) - 1) == SpectraAmp::LoadStatus::Loaded);
        expect(amp.render(0, &input, &output, 1));
        expectClose(output, 0.2f, "First model");
        expect(amp.load(unityModel, sizeof(unityModel) - 1) == SpectraAmp::LoadStatus::Loaded);
        expect(amp.render(0, &input, &output, 1));
        expectClose(output, input, "Replacement model");
    }

    void testRecoverModel() {
        SpectraAmp amp;
        amp.prepare(48000.0, 64);
        expect(amp.load(brokenModel, sizeof(brokenModel) - 1) == SpectraAmp::LoadStatus::Invalid);
        expect(!amp.isLoaded());
        expect(amp.load(halfModel, sizeof(halfModel) - 1) == SpectraAmp::LoadStatus::Loaded);
        const float input = -0.5f;
        float output = 0.0f;
        expect(amp.render(0, &input, &output, 1));
        expectClose(output, -0.25f, "Recovered model");
    }

    void testInstances() {
        SpectraAmp amp;
        amp.prepare(48000.0, 64);
        expect(amp.load(halfModel, sizeof(halfModel) - 1) == SpectraAmp::LoadStatus::Loaded);
        amp.setInstanceCount(2);
        const float input = 0.4f;
        float output = 0.0f;
        expect(!amp.render(-1, &input, &output, 1));
        expect(!amp.render(2, &input, &output, 1));
        expect(amp.render(1, &input, &output, 1));
        expectClose(output, 0.2f, "Second instance");
        amp.setInstanceCount(1);
        expect(!amp.render(1, &input, &output, 1));
        expect(amp.render(0, &input, &output, 1));
    }

    void testOversizedRender() {
        SpectraAmp amp;
        amp.prepare(48000.0, 32);
        expect(amp.load(halfModel, sizeof(halfModel) - 1) == SpectraAmp::LoadStatus::Loaded);
        std::vector<float> input(97, 0.5f);
        input.back() = -0.75f;
        std::vector<float> output(98, -1.0f);
        expect(amp.render(0, input.data(), output.data(), static_cast<int>(input.size())));
        for (std::size_t index = 0; index < input.size(); ++index) {
            expectClose(output[index], input[index] * 0.5f, "Chunked model output");
        }
        expectEquals(output.back(), -1.0f);
    }

    void testInvalidRender() {
        SpectraAmp amp;
        amp.prepare(48000.0, 64);
        expect(amp.load(halfModel, sizeof(halfModel) - 1) == SpectraAmp::LoadStatus::Loaded);
        const float input = 0.5f;
        float output = -1.0f;
        expect(!amp.render(0, nullptr, &output, 1));
        expect(!amp.render(0, &input, nullptr, 1));
        expect(!amp.render(0, &input, &output, 0));
        expect(!amp.render(0, &input, &output, -1));
        expectEquals(output, -1.0f);
    }

    void testModelFile() {
        const juce::TemporaryFile file(juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile("amp.nam"));
        expect(file.getFile().replaceWithText(halfModel));
        ProfilerAudioProcessor processor;
        expect(processor.loadAmpFile(file.getFile()));
        expect(processor.isAmpFileLoaded());
        expect(processor.isAmpModelLoaded());
        expect(processor.getCurrentAmpFile() == file.getFile());
        processor.unloadAmpFile();
        expect(!processor.isAmpFileLoaded());
        expect(!processor.isAmpModelLoaded());
        expect(processor.getCurrentAmpFile() == juce::File{});
    }

    void testInvalidInputs() {
        ProfilerAudioProcessor processor;
        const auto wav = makeDelayedImpulseWav(10);
        expect(processor.loadIrFromMemory(wav.getData(), wav.getSize()));
        const auto invalidWav = makeDelayedImpulseWav(10, true);
        expect(!processor.loadIrFromMemory(invalidWav.getData(), invalidWav.getSize()));
        expect(!processor.loadIrFromMemory("bad", 3));
        expect(processor.isIRLoaded());
        processor.clearAllChainBlocks();
        expect(!processor.loadIrFromMemory("bad", 3));
        expect(processor.loadIrFromMemory(wav.getData(), wav.getSize()));

        const char invalid[] = R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[1e100],"sample_rate":48000})";
        expect(!processor.loadAmpFromMemory(invalid, sizeof(invalid) - 1));
        expect(!processor.loadPedalFromMemory(invalid, sizeof(invalid) - 1));

        setParameterValue(processor, "gain", 4.0f);
        auto state = processor._apvts.copyState();
        state.getChildWithProperty("id", "gain").setProperty("value", "1e100", nullptr);
        state.getChildWithProperty("id", "tempo").setProperty("value", "999", nullptr);
        state.getChildWithProperty("id", "master").setProperty("value", "25", nullptr);
        juce::MemoryBlock bytes;
        juce::AudioProcessor::copyXmlToBinary(*state.createXml(), bytes);
        processor.setStateInformation(bytes.getData(), static_cast<int>(bytes.getSize()));
        expectClose(getParameterValue(processor, "gain"), 4.0f, "Invalid value must preserve gain");
        expectClose(getParameterValue(processor, "tempo"), 300.0f, "Out-of-range tempo must be clamped");
        expectClose(getParameterValue(processor, "master"), 25.0f, "Valid parameters must still be restored");
        processor.storeScene(0);
        auto scene = processor._apvts.state.getChildWithName("Scenes").getChild(0);
        scene.setProperty("gain", 2.0, nullptr);
        expect(processor.recallScene(0));
        expectClose(getParameterValue(processor, "gain"), 4.0f, "Invalid scene value must be ignored");

        const char invalidGain[] = R"({"in_shape":[null,null,1],"in_gain":1e100,"layers":[{"type":"dense","activation":"","shape":[null,null,1],"weights":[[[1.0]],[0.0]]}]})";
        expect(!processor.loadAmpFromMemory(invalidGain, sizeof(invalidGain) - 1));

        const char activationModel[] =
            R"({"in_shape":[null,null,1],"layers":[)"
            R"({"type":"dense","activation":"","shape":[null,null,1],"weights":[[[1.0]],[0.0]]},)"
            R"({"type":"activation","activation":"tanh","shape":[null,null,1],"weights":[]}]})";
        expect(processor.loadAmpFromMemory(activationModel, sizeof(activationModel) - 1),
               "A standalone activation has no weights");
        const auto emptyDense = juce::String(activationModel).replace("[[[1.0]],[0.0]]", "[]");
        expect(!processor.loadAmpFromMemory(emptyDense.toRawUTF8(), emptyDense.getNumBytesAsUTF8()));
    }

    void testInvalidModelReplacement() {
        SpectraAmp amp;
        amp.prepare(48000.0, 64);
        expect(amp.load(halfModel, sizeof(halfModel) - 1) == SpectraAmp::LoadStatus::Loaded);
        expect(amp.load(brokenModel, sizeof(brokenModel) - 1) == SpectraAmp::LoadStatus::Invalid);
        expect(amp.isLoaded(), "The previous model should remain active.");

        const float input = 0.4f;
        float output = 0.0f;
        expect(amp.render(0, &input, &output, 1), "The active model should render a single frame.");
        expectClose(output, 0.2f, "Previous model output");
        amp.setInstanceCount(2);
        expect(amp.render(1, &input, &output, 1), "The previous model must still support new instances.");
        amp.clear();
        expect(!amp.isLoaded(), "Clearing the amp should unload the model.");
        expect(!amp.render(0, &input, &output, 1), "An unloaded amp should leave the signal dry.");
    }

    void testSpectraNeuralAmp() {
        constexpr double matchedRate = 48000.0;
        constexpr double hostRate = 44100.0;
        constexpr int blockSize = 256;
        const char* lstmModel =
            R"({"version":"0.5.4","architecture":"LSTM","config":{"input_size":1,"hidden_size":3,"num_layers":1},"weights":[-0.21677088737487793,-0.6683622002601624,-0.2560940980911255,-0.3588429093360901,0.17952610552310944,0.19445613026618958,-0.01662646047770977,0.5353694558143616,-0.2536540627479553,-0.5132213234901428,-0.020476307719945908,0.08592455089092255,-0.6891753673553467,0.3627359867095947,0.008421811275184155,0.3113192617893219,0.14251480996608734,0.07989779114723206,-0.18211324512958527,0.7118963003158569,0.41084015369415283,-0.6571938395500183,-0.13214066624641418,-0.2698603868484497,0.49387243390083313,-0.3491725027561188,0.6353667974472046,-0.5005152225494385,0.2052856683731079,-0.4301638901233673,-0.15770092606544495,-0.7181791067123413,0.056290093809366226,-0.49049463868141174,0.6623441576957703,0.09029324352741241,0.34005245566368103,0.16416560113430023,0.15520110726356506,-0.4155678153038025,-0.36928507685661316,0.3211132884025574,-0.6769840121269226,-0.1575538069009781,0.05268515646457672,-0.4191459119319916,0.599330484867096,0.21518059074878693,-4.246325492858887,-3.315647840499878,-4.328850746154785,4.496089458465576,5.015639305114746,3.6492037773132324,0.14431169629096985,-0.6633821725845337,0.11673200130462646,-0.1418764889240265,-0.4897872805595398,-0.8689419031143188,-0.06714004278182983,-0.4450395107269287,-0.02142983116209507,-0.15136894583702087,-2.775207996368408,-0.08681213855743408,0.05702732503414154,0.670292317867279,0.31442636251449585,0.30793967843055725],"sample_rate":48000})";

        ProfilerAudioProcessor broken;
        expect(!loadAmpJson(broken, brokenModel), "A neural model with empty weights should be rejected.");
        const char junk[] = "not a model";
        expect(!broken.loadAmpFromMemory(junk, sizeof(junk) - 1), "Garbage bytes should be refused.");
        const char* truncated = "{\"architecture\":\"WaveNet\",\"weights\":[0.1,";
        expect(!broken.loadAmpFromMemory(truncated, std::strlen(truncated)), "A truncated model should be refused.");

        const char* scored =
            R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[0.5],"sample_rate":48000,"metadata":{"spectra_esr":[{"name":"channels_8","esr":0.0049}],"training":{"validation_esr":0.02}}})";
        ProfilerAudioProcessor noted;
        expect(loadAmpJson(noted, scored), "A scored model should load.");
        expect(noted.ampFidelityNote().contains("0.0049"), "The plugin should show the heavy-size ESR.");
        expect(noted.ampFidelityNote().contains("channels_8"), "The plugin should name the measured size.");
        expect(!noted.ampFidelityNote().contains("0.0200"), "The per-size score replaces the packed sum.");

        ProfilerAudioProcessor dry;
        silenceOtherStages(dry);
        prepareProcessor(dry, matchedRate, blockSize);
        const auto dryLatency = dry.getLatencySamples();
        const auto dryRms = renderSineRms(dry, matchedRate, blockSize, 16);
        dry.releaseResources();
        expect(dryRms > 0.05f, "Dry path at the model rate should pass the test tone.");

        ProfilerAudioProcessor matched;
        silenceOtherStages(matched);
        expect(loadAmpJson(matched, halfModel), "Half-gain linear model should load.");
        expect(matched.ampFidelityNote().isEmpty(), "A model without an ESR should not keep a fidelity note.");
        prepareProcessor(matched, matchedRate, blockSize);
        expect(matched.getLatencySamples() == dryLatency,
               "A model running at the host rate should not add latency.");
        const auto matchedRms = renderSineRms(matched, matchedRate, blockSize, 16);
        expect(std::abs(matchedRms - dryRms * 0.5f) < dryRms * 0.12f,
               "A weight of 0.5 should halve the dry level.");

        const char* smallContainer =
            R"({"version":"0.5.4","architecture":"SlimmableContainer","config":{"submodels":[{"max_value":0.5,"model":{"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[0.25],"sample_rate":48000}},{"max_value":1.0,"model":{"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[0.5],"sample_rate":48000}}]},"weights":[],"sample_rate":48000})";
        ProfilerAudioProcessor slim;
        silenceOtherStages(slim);
        slim.setNeuralQuality(SpectraAmp::Quality::Light);
        expect(loadAmpJson(slim, smallContainer), "A slimmable container should load.");
        prepareProcessor(slim, matchedRate, blockSize);
        const auto slimRms = renderSineRms(slim, matchedRate, blockSize, 16);
        expect(std::abs(slimRms - dryRms * 0.25f) < dryRms * 0.12f,
               "Light quality should keep the smallest network.");
        slim.releaseResources();

        ProfilerAudioProcessor slimFull;
        silenceOtherStages(slimFull);
        slimFull.setNeuralQuality(SpectraAmp::Quality::Full);
        expect(loadAmpJson(slimFull, smallContainer), "A slimmable container should load in Full.");
        prepareProcessor(slimFull, matchedRate, blockSize);
        const auto slimFullRms = renderSineRms(slimFull, matchedRate, blockSize, 16);
        expect(std::abs(slimFullRms - dryRms * 0.5f) < dryRms * 0.12f,
               "Full quality should keep the heaviest network.");
        slimFull.releaseResources();

        ProfilerAudioProcessor slimAuto;
        silenceOtherStages(slimAuto);
        slimAuto.setNeuralQuality(SpectraAmp::Quality::Auto);
        expect(loadAmpJson(slimAuto, smallContainer), "A slimmable container should load in Auto.");
        prepareProcessor(slimAuto, matchedRate, blockSize);
        const auto slimAutoRms = renderSineRms(slimAuto, matchedRate, blockSize, 16);
        expect(std::abs(slimAutoRms - dryRms * 0.5f) < dryRms * 0.12f,
               "Auto should keep the heavy Linear network when it fits the realtime budget.");
        slimAuto.releaseResources();

        setParameterValue(matched, "isAmpEnabled", 0.0f);
        const auto bypassedRms = renderSineRms(matched, matchedRate, blockSize, 32);
        expect(std::abs(bypassedRms - dryRms) < dryRms * 0.15f,
               "Disabling the amp should restore the dry signal after the crossfade.");
        matched.releaseResources();

        ProfilerAudioProcessor resampled;
        ProfilerAudioProcessor dryHost;
        silenceOtherStages(resampled);
        silenceOtherStages(dryHost);
        expect(loadAmpJson(resampled, lstmModel), "LSTM fixture should load.");
        prepareProcessor(resampled, hostRate, blockSize);
        prepareProcessor(dryHost, hostRate, blockSize);
        SpectraRateAdapter rateProbe;
        rateProbe.prepare(hostRate, matchedRate, blockSize);
        expect(resampled.getLatencySamples() == dryHost.getLatencySamples() + rateProbe.latencySamples(),
               "A 48 kHz model on a 44.1 kHz host should report the sinc adapter latency.");
        const auto resampledRms = renderSineRms(resampled, hostRate, blockSize, 8);
        expect(resampledRms > 0.0f, "Resampled model should produce a signal.");
        resampled.releaseResources();
        dryHost.releaseResources();

        const char* boostedOutput =
            R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[1.0],"sample_rate":48000,"metadata":{"input_level_dbu":12.0,"output_level_dbu":18.0}})";
        const char* hotterInput =
            R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[1.0],"sample_rate":48000,"metadata":{"input_level_dbu":6.0}})";
        const float sixDb = std::pow(10.0f, 6.0f / 20.0f);

        ProfilerAudioProcessor outputLevel;
        silenceOtherStages(outputLevel);
        expect(loadAmpJson(outputLevel, boostedOutput), "A model with output level metadata should load.");
        prepareProcessor(outputLevel, matchedRate, blockSize);
        const auto boostedRms = renderSineRms(outputLevel, matchedRate, blockSize, 16);
        expect(std::abs(boostedRms - dryRms * sixDb) < dryRms * 0.08f,
               "An output level 6 dB above the 12 dBu reference should raise the sine by 6 dB.");
        float earlyRms = 0.0f;
        float lateRms = 0.0f;
        {
            juce::AudioBuffer<float> buffer(2, blockSize);
            juce::MidiBuffer midi;
            for (int block = 0; block < 16; ++block) {
                fillSineBuffer(buffer, matchedRate, 1000.0f, 0.25f);
                outputLevel.processBlock(buffer, midi);
                if (block == 8) {
                    earlyRms = getMaximumRmsLevel(buffer);
                }
                if (block == 15) {
                    lateRms = getMaximumRmsLevel(buffer);
                }
            }
        }
        expect(std::abs(earlyRms - lateRms) < juce::jmax(1.0e-4f, lateRms * 0.02f),
               "A warmed linear model should hold its level from block to block.");
        outputLevel.releaseResources();

        ProfilerAudioProcessor inputLevel;
        silenceOtherStages(inputLevel);
        expect(loadAmpJson(inputLevel, hotterInput), "A model with input level metadata should load.");
        prepareProcessor(inputLevel, matchedRate, blockSize);
        const auto hotterRms = renderSineRms(inputLevel, matchedRate, blockSize, 16);
        expect(std::abs(hotterRms - dryRms * sixDb) < dryRms * 0.08f,
               "An input level 6 dB below the 12 dBu reference should raise the sine by 6 dB.");
        inputLevel.releaseResources();

        ProfilerAudioProcessor prewarmed;
        silenceOtherStages(prewarmed);
        expect(loadAmpJson(prewarmed, lstmModel), "LSTM fixture should load for the prewarm check.");
        prepareProcessor(prewarmed, matchedRate, blockSize);
        float firstSilence = 0.0f;
        float settledSilence = 0.0f;
        {
            juce::AudioBuffer<float> buffer(2, blockSize);
            juce::MidiBuffer midi;
            buffer.clear();
            prewarmed.processBlock(buffer, midi);
            firstSilence = buffer.getMagnitude(0, 0, blockSize);
            for (int block = 0; block < 188; ++block) {
                buffer.clear();
                prewarmed.processBlock(buffer, midi);
            }
            settledSilence = buffer.getMagnitude(0, 0, blockSize);
        }
        expect(std::abs(firstSilence - settledSilence) <= juce::jmax(1.0e-3f, 0.05f * juce::jmax(firstSilence, settledSilence)),
               "The first silent block should already match the LSTM state after another second. first " +
                   juce::String(firstSilence, 5) + " settled " + juce::String(settledSilence, 5));
        prewarmed.releaseResources();

        expectRateAdapterPassesBand(rateProbe);
        expectRateAdapterRejectsAlias();
        bool rejectedOversizedBlock = false;
        try {
            rateProbe.prepare(hostRate, matchedRate, std::numeric_limits<int>::max());
        } catch (const std::invalid_argument&) {
            rejectedOversizedBlock = true;
        }
        expect(rejectedOversizedBlock, "The rate adapter should reject block sizes that overflow its queue capacity.");
        bool rejectedInvalidRate = false;
        try {
            rateProbe.prepare(0.0, matchedRate, blockSize);
        } catch (const std::invalid_argument&) {
            rejectedInvalidRate = true;
        }
        expect(rejectedInvalidRate, "The rate adapter should reject a zero sample rate before resampling.");
    }

    void expectRateAdapterPassesBand(SpectraRateAdapter& adapter) {
        constexpr double hostRate = 44100.0;
        constexpr int blockSize = 256;
        constexpr int blocks = 160;
        const int lag = adapter.latencySamples();
        std::vector<float> input(static_cast<std::size_t>(blockSize) * blocks, 0.0f);
        std::vector<float> output(input.size(), 0.0f);
        const auto identity = [](const float* in, float* out, int frames) {
            std::memcpy(out, in, sizeof(float) * static_cast<std::size_t>(frames));
        };
        for (int block = 0; block < blocks; ++block) {
            for (int sample = 0; sample < blockSize; ++sample) {
                const int index = block * blockSize + sample;
                const auto phase = juce::MathConstants<double>::twoPi * 1000.0 * index / hostRate;
                input[static_cast<std::size_t>(index)] = 0.25f * static_cast<float>(std::sin(phase));
            }
            const auto offset = static_cast<std::size_t>(block) * blockSize;
            adapter.process(input.data() + offset, output.data() + offset, blockSize, identity);
        }

        const auto score = [&](int delay) {
            double dot = 0.0;
            double energyIn = 0.0;
            double energyOut = 0.0;
            for (int index = delay; index < static_cast<int>(input.size()); ++index) {
                const float in = input[static_cast<std::size_t>(index - delay)];
                const float out = output[static_cast<std::size_t>(index)];
                dot += static_cast<double>(in) * out;
                energyIn += static_cast<double>(in) * in;
                energyOut += static_cast<double>(out) * out;
            }
            return energyIn > 0.0 && energyOut > 0.0 ? dot / std::sqrt(energyIn * energyOut) : 0.0;
        };
        const double aligned = score(lag);
        expect(aligned > 0.98, "A 1 kHz sine should survive the sinc round trip at the reported latency.");
        expect(adapter.droppedSamples() == 0, "The sinc adapter should not drop samples over a one-second tone.");
        expect(adapter.underruns() == 0, "The sinc adapter should not underrun over a one-second tone.");
    }

    juce::MemoryBlock makeDelayedImpulseWav(int delaySamples, bool nonFinite = false) {
        std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream>();
        auto* rawStream = static_cast<juce::MemoryOutputStream*>(stream.get());
        juce::WavAudioFormat format;
        auto writer = format.createWriterFor(stream,
                                             juce::AudioFormatWriterOptions{}
                                                 .withSampleRate(48000.0)
                                                 .withNumChannels(1)
                                                 .withBitsPerSample(nonFinite ? 32 : 16));
        if (writer == nullptr) {
            return {};
        }

        juce::AudioBuffer<float> samples(1, delaySamples + 32);
        samples.clear();
        samples.setSample(0, 0, nonFinite ? std::numeric_limits<float>::quiet_NaN() : 0.25f);
        samples.setSample(0, delaySamples, 1.0f);
        const auto wrote = writer->writeFromAudioSampleBuffer(samples, 0, samples.getNumSamples());
        writer->flush();
        auto block = rawStream->getMemoryBlock();
        writer.reset();
        if (!wrote) {
            return {};
        }
        return block;
    }

    void testCabinetIrReachesSignal() {
        constexpr double sampleRate = 48000.0;
        constexpr int blockSize = 256;
        constexpr int delaySamples = 80;
        const auto wav = makeDelayedImpulseWav(delaySamples);
        expect(wav.getSize() > 0, "Delayed impulse wav should be written.");

        ProfilerAudioProcessor processor;
        setParameterValue(processor, "isEqEnabled", 0.0f);
        setParameterValue(processor, "isGateEnabled", 0.0f);
        setParameterValue(processor, "isPedalEnabled", 0.0f);
        setParameterValue(processor, "isAmpEnabled", 0.0f);
        setParameterValue(processor, "isCabEnabled", 1.0f);
        setParameterValue(processor, "gain", 0.0f);
        setParameterValue(processor, "master", 50.0f);
        prepareProcessor(processor, sampleRate, blockSize);
        expect(processor.loadIrFromMemory(wav.getData(), wav.getSize()), "Cabinet IR should load.");

        juce::AudioBuffer<float> buffer(2, blockSize);
        juce::MidiBuffer midi;
        buffer.clear();
        processor.processBlock(buffer, midi);
        juce::Thread::sleep(150);
        for (int block = 0; block < 40; ++block) {
            buffer.clear();
            processor.processBlock(buffer, midi);
        }

        buffer.clear();
        buffer.setSample(0, 0, 0.8f);
        buffer.setSample(1, 0, 0.8f);
        processor.processBlock(buffer, midi);

        int peakIndex = 0;
        float peak = 0.0f;
        for (int sample = 0; sample < blockSize; ++sample) {
            const float value = std::abs(buffer.getSample(0, sample));
            if (value > peak) {
                peak = value;
                peakIndex = sample;
            }
        }
        expect(std::abs(buffer.getSample(0, 0)) < 0.05f,
               "A loaded cabinet IR should hold most of the impulse back. sample0 " + juce::String(buffer.getSample(0, 0), 4));
        expect(peakIndex >= delaySamples - 8 && peakIndex <= delaySamples + 24,
               "The cabinet impulse should land near the IR delay. peak " + juce::String(peak, 4) + " at " + juce::String(peakIndex));
        expect(peak > 0.02f, "The cabinet IR should produce a peak. peak " + juce::String(peak, 4));

        setParameterValue(processor, "isCabEnabled", 0.0f);
        for (int block = 0; block < 4; ++block) {
            buffer.clear();
            processor.processBlock(buffer, midi);
        }
        buffer.clear();
        buffer.setSample(0, 0, 0.8f);
        buffer.setSample(1, 0, 0.8f);
        processor.processBlock(buffer, midi);
        expect(std::abs(buffer.getSample(0, 0) - 0.8f) < 0.08f,
               "Bypassing the cabinet should pass the impulse straight through.");
        processor.releaseResources();
    }

    void expectRateAdapterRejectsAlias() {
        constexpr double hostRate = 96000.0;
        constexpr int blockSize = 256;
        constexpr int blocks = 64;
        SpectraRateAdapter adapter;
        adapter.prepare(hostRate, 48000.0, blockSize);
        const auto identity = [](const float* in, float* out, int frames) {
            std::memcpy(out, in, sizeof(float) * static_cast<std::size_t>(frames));
        };
        float peak = 0.0f;
        std::vector<float> input(static_cast<std::size_t>(blockSize), 0.0f);
        std::vector<float> output(static_cast<std::size_t>(blockSize), 0.0f);
        const int skip = adapter.latencySamples() + blockSize;
        for (int block = 0; block < blocks; ++block) {
            for (int sample = 0; sample < blockSize; ++sample) {
                const int index = block * blockSize + sample;
                const auto phase = juce::MathConstants<double>::twoPi * 30000.0 * index / hostRate;
                input[static_cast<std::size_t>(sample)] = 0.25f * static_cast<float>(std::sin(phase));
            }
            adapter.process(input.data(), output.data(), blockSize, identity);
            if (block * blockSize < skip) {
                continue;
            }
            for (float sample : output) {
                peak = std::max(peak, std::abs(sample));
            }
        }
        expect(peak < 0.05f,
               "A 30 kHz sine heading into a 48 kHz model should be rejected. peak " + juce::String(peak, 5));
        expect(adapter.droppedSamples() == 0, "Alias check should not drop samples.");
    }
};

AudioProcessorUnitTests audioProcessorUnitTests;

}  // namespace
}  // namespace profiler_tests
