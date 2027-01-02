#include <JuceHeader.h>

#include <cmath>
#include <vector>

#include "AmpCapture.h"
#include "PluginProcessor.h"
#include "TestRunner.h"

namespace profiler_tests {
namespace {

std::vector<float> makeReamp(int frames) {
    juce::Random random(7);
    std::vector<float> signal(static_cast<std::size_t>(frames), 0.0f);
    for (int sample = 0; sample < AmpCapture::kValidationFrames; ++sample) {
        signal[static_cast<std::size_t>(sample)] = 0.3f * (random.nextFloat() * 2.0f - 1.0f);
    }
    for (const auto blip : AmpCapture::kBlips) {
        signal[static_cast<std::size_t>(blip)] = 1.0f;
    }
    for (int sample = AmpCapture::kBlips.back() + AmpCapture::kLookback; sample < frames; ++sample) {
        signal[static_cast<std::size_t>(sample)] = 0.3f * (random.nextFloat() * 2.0f - 1.0f);
    }
    if (frames == AmpCapture::kStandardFrames) {
        std::copy_n(signal.begin(), AmpCapture::kValidationFrames,
                    signal.end() - AmpCapture::kValidationFrames);
    }
    return signal;
}

// A filtered, saturated, noisy return that arrives `delay` samples late.
std::vector<float> makeReturn(const std::vector<float>& sent, int delay) {
    juce::Random random(11);
    std::vector<float> recorded(sent.size() + AmpCapture::kTailFrames, 0.0f);
    float state = 0.0f;
    const auto offset = static_cast<std::size_t>(delay);
    for (std::size_t sample = 0; sample < recorded.size(); ++sample) {
        const auto source = sample >= offset && sample - offset < sent.size() ? sent[sample - offset] : 0.0f;
        state = 0.7f * state + 0.3f * std::tanh(2.0f * source);
        recorded[sample] = 0.5f * state + 1.0e-4f * (random.nextFloat() * 2.0f - 1.0f);
    }
    return recorded;
}

class AmpCaptureUnitTests : public juce::UnitTest {
   public:
    AmpCaptureUnitTests()
        : juce::UnitTest("AmpCapture", "Profiler") {}

    void runTest() override {
        runCase("amp capture finds the blip latency", [this] {
            testFindsLatency();
        });

        runCase("amp capture keeps the click when a later burst is louder", [this] {
            testClickIgnoresLaterBurst();
        });

        runCase("amp capture follows the click peak past a ragged edge", [this] {
            testRaggedClickEdge();
        });

        runCase("amp capture ignores a slightly louder sample later in the click", [this] {
            testClickPlateau();
        });

        runCase("amp capture rejects a silent return", [this] {
            testSilentReturn();
        });

        runCase("amp capture handles length and clipping limits", [this] {
            testCaptureLimits();
        });

        runCase("amp capture finds a click buried in pedal hiss", [this] {
            testNoisyPedal();
        });

        runCase("amp capture checks the replicate and writes a nam output", [this] {
            testReplicateAndOutput();
        });

        runCase("amp capture separates a clock slip from a tone change", [this] {
            testEndDrift();
        });

        runCase("amp capture hashes the bundled signal", [this] {
            testBundledSignalHash();
        });

        runCase("amp capture accepts a hiss residual and rejects a tone change", [this] {
            testHissResidual();
        });

        runCase("amp capture retries after the audio device becomes available", [this] {
            testUnavailableDevice();
        });

        runCase("amp capture records a standalone loopback", [this] {
            testStandaloneLoopback();
        });
        runCase("amp capture accepts zero latency", [this] { testZeroLatency(); });
        runCase("amp capture rejects a missing second click", [this] { testMissingClick(); });
        runCase("amp capture pads a shifted recording with silence", [this] { testAlignTail(); });
        runCase("amp capture clamps negative shifts", [this] { testAlignNegative(); });
        runCase("amp capture handles empty and exhausted recordings", [this] { testAlignEmpty(); });
        runCase("amp capture measures relative squared error", [this] { testEsr(); });
        runCase("amp capture handles zero reference energy", [this] { testSilentEsr(); });
        runCase("amp capture normalizes a negative peak without changing polarity", [this] { testNormalize(); });
        runCase("amp capture preserves clipped and nearly silent takes", [this] { testPreserveExtremes(); });
        runCase("amp capture rejects unreadable wav files", [this] { testUnreadable(); });
        runCase("amp capture rejects an incorrect wav sample rate", [this] { testWrongRate(); });
        runCase("amp capture rejects a wav one frame too short", [this] { testShortWav(); });
        runCase("amp capture loads a minimum length wav", [this] { testMinimumWav(); });
        runCase("amp capture reports an unwritable destination", [this] { testWriteFailure(); });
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

    void testZeroLatency() {
        const auto sent = makeReamp(AmpCapture::kRoundTripFrames);
        const auto result = AmpCapture::analyse(sent, makeReturn(sent, 0));
        expect(result.detected);
        expectEquals(result.latency, 0);
        expectEquals(result.shift, 0);
    }

    void testMissingClick() {
        const auto sent = makeReamp(AmpCapture::kRoundTripFrames);
        auto recorded = makeReturn(sent, 300);
        const auto second = AmpCapture::kBlips.back();
        std::fill(recorded.begin() + second - AmpCapture::kLookahead,
                  recorded.begin() + second + AmpCapture::kLookback, 0.0f);
        const auto result = AmpCapture::analyse(sent, recorded);
        expect(!result.detected);
        expectEquals(result.blipLatency[0], 300);
        expectEquals(result.blipLatency[1], -1);
        expect(!result.replicateChecked);
    }

    void testAlignTail() {
        const auto aligned = AmpCapture::align({1.0f, -0.5f, 0.25f}, 1, 4);
        expect(aligned == std::vector<float>{-0.5f, 0.25f, 0.0f, 0.0f});
    }

    void testAlignNegative() {
        expect(AmpCapture::align({0.5f, 0.25f, 1.0f}, -2, 2) == std::vector<float>{0.5f, 0.25f});
        expect(AmpCapture::align({1.0f}, 0, -1).empty());
    }

    void testAlignEmpty() {
        expect(AmpCapture::align({}, 0, 3) == std::vector<float>(3, 0.0f));
        expect(AmpCapture::align({1.0f}, 1, 2) == std::vector<float>(2, 0.0f));
        expect(AmpCapture::align({1.0f}, 25, 0).empty());
    }

    void testEsr() {
        const float reference[] = {1.0f, -1.0f, 0.5f};
        const float attenuated[] = {0.5f, -0.5f, 0.25f};
        expectWithinAbsoluteError(AmpCapture::esr(reference, reference, 3), 0.0, 1.0e-12);
        expectWithinAbsoluteError(AmpCapture::esr(reference, attenuated, 3), 0.25, 1.0e-12);
        expectWithinAbsoluteError(AmpCapture::esr(attenuated, reference, 3), 1.0, 1.0e-12);
    }

    void testSilentEsr() {
        const float silent[] = {0.0f, 0.0f};
        const float signal[] = {1.0f, -1.0f};
        expectEquals(AmpCapture::esr(silent, signal, 2), 1.0);
        expectEquals(AmpCapture::esr(silent, silent, 2), 1.0);
        expectEquals(AmpCapture::esr(signal, silent, 0), 1.0);
    }

    void testNormalize() {
        std::vector<float> take{-0.25f, 0.125f, 0.0f};
        AmpCapture::finishTake(take, {});
        const auto peak = juce::Decibels::decibelsToGain(AmpCapture::kTrainingPeakDb);
        expectWithinAbsoluteError(take[0], -peak, 1.0e-6f);
        expectWithinAbsoluteError(take[1], peak * 0.5f, 1.0e-6f);
        expectEquals(take[2], 0.0f);
    }

    void testPreserveExtremes() {
        for (const float peak : {0.0f, 1.0e-9f, -0.999f, 1.0f}) {
            std::vector<float> take{peak, peak * 0.5f};
            const auto original = take;
            AmpCapture::finishTake(take, {});
            expect(take == original, "The take should retain its original level.");
        }
    }

    void testUnreadable() {
        const juce::TemporaryFile file(juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile("reamp.wav"));
        std::vector<float> samples{1.0f};
        juce::String error;
        expect(!AmpCapture::loadReamp(file.getFile(), samples, &error));
        expect(samples.empty());
        expect(error.isNotEmpty());
        expect(file.getFile().replaceWithText("invalid wav"));
        samples.push_back(1.0f);
        error.clear();
        expect(!AmpCapture::loadReamp(file.getFile(), samples, &error));
        expect(samples.empty());
        expect(error.isNotEmpty());
    }

    void testWrongRate() {
        const juce::TemporaryFile file(juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile("reamp.wav"));
        std::unique_ptr<juce::OutputStream> stream = file.getFile().createOutputStream();
        juce::WavAudioFormat format;
        auto writer = format.createWriterFor(stream, juce::AudioFormatWriterOptions{}.withSampleRate(44100.0));
        if (writer == nullptr) {
            expect(false, "Could not create the 44.1 kHz fixture.");
            return;
        }
        juce::AudioBuffer<float> signal(1, AmpCapture::kRoundTripFrames);
        signal.clear();
        expect(writer->writeFromAudioSampleBuffer(signal, 0, signal.getNumSamples()));
        writer.reset();
        std::vector<float> samples{1.0f};
        juce::String error;
        expect(!AmpCapture::loadReamp(file.getFile(), samples, &error));
        expect(samples.empty());
        expect(error.contains("48"));
    }

    void testShortWav() {
        const juce::TemporaryFile file(juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile("reamp.wav"));
        const std::vector<float> signal(AmpCapture::kRoundTripFrames - 1, 0.0f);
        juce::String error;
        expect(AmpCapture::writeWav(file.getFile(), signal, &error), error);
        std::vector<float> samples{1.0f};
        expect(!AmpCapture::loadReamp(file.getFile(), samples, &error));
        expect(samples.empty());
        expect(error.isNotEmpty());
    }

    void testMinimumWav() {
        const juce::TemporaryFile file(juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile("reamp.wav"));
        std::vector<float> signal(AmpCapture::kRoundTripFrames, 0.0f);
        signal.front() = -0.5f;
        signal.back() = 0.25f;
        juce::String error;
        expect(AmpCapture::writeWav(file.getFile(), signal, &error), error);
        std::vector<float> samples;
        expect(AmpCapture::loadReamp(file.getFile(), samples, &error), error);
        expectEquals(static_cast<int>(samples.size()), AmpCapture::kRoundTripFrames);
        if (!samples.empty()) {
            expectWithinAbsoluteError(samples.front(), signal.front(), 1.0e-6f);
            expectWithinAbsoluteError(samples.back(), signal.back(), 1.0e-6f);
        }
    }

    void testWriteFailure() {
        const juce::TemporaryFile file(juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile("reamp.wav"));
        expect(file.getFile().replaceWithText("parent is a file"));
        juce::String error;
        expect(!AmpCapture::writeWav(file.getFile().getChildFile("output.wav"), {0.5f}, &error));
        expect(error.isNotEmpty());
        expectEquals(file.getFile().loadFileAsString(), juce::String("parent is a file"));
    }

    void testFindsLatency() {
        const auto sent = makeReamp(AmpCapture::kRoundTripFrames);
        const auto analysis = AmpCapture::analyse(sent, makeReturn(sent, 777));
        expect(analysis.detected, "The blips should trigger above the noise.");
        expectEquals(analysis.latency, 777);
        expectEquals(analysis.shift, 776);
        expectEquals(analysis.blipLatency[0], 777);
        expectEquals(analysis.blipLatency[1], 777);
        expect(!analysis.clipped, "A half-scale return should not clip.");
        expect(!analysis.replicateChecked, "The round trip test is too short for the replicate check.");
    }

    void testCaptureLimits() {
        auto sent = makeReamp(AmpCapture::kRoundTripFrames);
        auto recorded = makeReturn(sent, 777);
        sent.pop_back();
        expect(!AmpCapture::analyse(sent, recorded).detected, "A send one frame short should be rejected.");
        sent.push_back(0.0f);

        const auto minReturn = static_cast<std::size_t>(AmpCapture::kBlips.back() + AmpCapture::kLookback);
        recorded.resize(minReturn - 1);
        expect(!AmpCapture::analyse(sent, recorded).detected, "A return one frame short should be rejected.");
        recorded.push_back(0.998f);
        const auto below = AmpCapture::analyse(sent, recorded);
        expect(below.detected, "The minimum lengths should allow detection.");
        expect(!below.clipped, "A peak below the clipping threshold should pass.");

        recorded.back() = -0.999f;
        const auto atLimit = AmpCapture::analyse(sent, recorded);
        expect(atLimit.clipped, "A negative peak at the clipping threshold should be flagged.");
        expectEquals(atLimit.latency, 777);
    }

    void testClickIgnoresLaterBurst() {
        const auto sent = makeReamp(AmpCapture::kRoundTripFrames);
        auto recorded = makeReturn(sent, 777);
        const auto burstAt = static_cast<std::size_t>(AmpCapture::kBlips[1] + 777 + 4000);
        for (int sample = 0; sample < 200; ++sample) {
            const auto index = burstAt + static_cast<std::size_t>(sample);
            if (index < recorded.size()) {
                recorded[index] = 1.0f;
            }
        }
        const auto analysis = AmpCapture::analyse(sent, recorded);
        expect(analysis.detected, "A loud chirp after the click should not hide it.");
        expectEquals(analysis.blipLatency[0], 777);
        expectEquals(analysis.blipLatency[1], 777);
    }

    void testRaggedClickEdge() {
        const auto sent = makeReamp(AmpCapture::kRoundTripFrames);
        auto recorded = makeReturn(sent, 777);
        const auto click = static_cast<std::size_t>(AmpCapture::kBlips[1] + 777);
        for (int sample = 1; sample <= 150; ++sample) {
            recorded[click - static_cast<std::size_t>(sample)] = 0.02f;
        }
        const auto analysis = AmpCapture::analyse(sent, recorded);
        expect(analysis.detected, "A noisy edge before one click should not hide it.");
        expectEquals(analysis.blipLatency[0], 777);
        expectEquals(analysis.blipLatency[1], 777);
    }

    void testClickPlateau() {
        const auto sent = makeReamp(AmpCapture::kRoundTripFrames);
        auto recorded = makeReturn(sent, 777);
        for (const auto blip : AmpCapture::kBlips) {
            const auto click = static_cast<std::size_t>(blip + 777);
            recorded[click + 30] = std::abs(recorded[click]) + 0.05f;
        }
        const auto analysis = AmpCapture::analyse(sent, recorded);
        expect(analysis.detected, "A hair louder sample later in the click should not move it.");
        expectEquals(analysis.blipLatency[0], 777);
        expectEquals(analysis.blipLatency[1], 777);
    }

    void testNoisyPedal() {
        const auto sent = makeReamp(AmpCapture::kRoundTripFrames);
        constexpr int delay = 777;
        juce::Random random(3);
        std::vector<float> recorded(sent.size() + AmpCapture::kTailFrames, 0.0f);
        for (auto& sample : recorded) {
            sample = 0.05f * (random.nextFloat() * 2.0f - 1.0f);
        }
        for (int sample = AmpCapture::kNoiseStart; sample < AmpCapture::kNoiseEnd; sample += 180) {
            recorded[static_cast<std::size_t>(sample)] = 0.3f;
        }
        for (const auto blip : AmpCapture::kBlips) {
            for (int tap = 200; tap < AmpCapture::kLookback; tap += 400) {
                recorded[static_cast<std::size_t>(blip + delay + tap)] = 0.3f;
            }
            for (int tap = 0; tap < 40; ++tap) {
                recorded[static_cast<std::size_t>(blip + delay + tap)] = 0.2f;
            }
        }

        const auto analysis = AmpCapture::analyse(sent, recorded);
        expect(analysis.detected, "A short click should come out of loud pedal hiss.");
        expect(std::abs(analysis.blipLatency[0] - delay) <= 8,
               "The first click should land near the delay, got " + juce::String(analysis.blipLatency[0]));
        expect(std::abs(analysis.blipLatency[1] - delay) <= 8,
               "The second click should land near the delay, got " + juce::String(analysis.blipLatency[1]));

        for (auto& sample : recorded) {
            sample = 0.08f * (random.nextFloat() * 2.0f - 1.0f);
        }
        const auto hissOnly = AmpCapture::analyse(sent, recorded);
        expect(!hissOnly.detected, "Hiss without a click is not a latency.");
    }

    void testSilentReturn() {
        const auto sent = makeReamp(AmpCapture::kRoundTripFrames);
        const std::vector<float> recorded(sent.size() + AmpCapture::kTailFrames, 0.0f);
        const auto analysis = AmpCapture::analyse(sent, recorded);
        expect(!analysis.detected, "A silent return has no latency.");
        expectEquals(analysis.returnPeak, 0.0f);
    }

    void testReplicateAndOutput() {
        const auto sent = makeReamp(AmpCapture::kStandardFrames);
        auto recorded = makeReturn(sent, 300);
        auto analysis = AmpCapture::analyse(sent, recorded);
        expect(analysis.detected, "The full capture should find the blips.");
        expectEquals(analysis.latency, 300);
        expect(analysis.replicateChecked, "The standard signal has two validation passes.");
        expect(analysis.replicateEsr < 1.0e-4, "Identical passes should match, got " + juce::String(analysis.replicateEsr));

        const auto aligned = AmpCapture::align(recorded, analysis.shift, AmpCapture::kStandardFrames);
        expectEquals(static_cast<int>(aligned.size()), AmpCapture::kStandardFrames);
        expect(std::abs(aligned[AmpCapture::kBlips[0]]) < 1.0e-3f, "One sample of margin stays before the response.");
        expect(aligned[AmpCapture::kBlips[0] + 1] > 0.05f, "The response starts right after the margin.");

        const auto file = juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile("amp-capture-output.wav");
        file.getParentDirectory().createDirectory();
        juce::String error;
        expect(AmpCapture::writeWav(file, aligned, &error), error);
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(file));
        expect(reader != nullptr, "The output should read back.");
        if (reader != nullptr) {
            expectEquals(static_cast<int>(reader->lengthInSamples), AmpCapture::kStandardFrames);
            expectEquals(static_cast<int>(reader->numChannels), 1);
            expectEquals(static_cast<int>(reader->bitsPerSample), 24);
            expectEquals(reader->sampleRate, AmpCapture::kSampleRate);
        }
        reader.reset();
        file.deleteFile();

        const auto tailStart = recorded.size() - AmpCapture::kTailFrames - AmpCapture::kValidationFrames;
        for (auto sample = tailStart; sample < recorded.size(); ++sample) {
            recorded[sample] *= 0.8f;
        }
        analysis = AmpCapture::analyse(sent, recorded);
        expect(analysis.replicateEsr > AmpCapture::kReplicateEsrLimit,
               "A level change between passes should fail, got " + juce::String(analysis.replicateEsr));
    }

    void testBundledSignalHash() {
        const auto temp = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("spectra-md5-abc.bin");
        temp.replaceWithData("abc", 3);
        expectEquals(AmpCapture::md5Hex(temp), juce::String("900150983cd24fb0d6963f7d28e17f72"));
        temp.deleteFile();

        const auto bundled = juce::File(__FILE__)
                                 .getParentDirectory()
                                 .getParentDirectory()
                                 .getChildFile("Source")
                                 .getChildFile("Assets")
                                 .getChildFile("capture")
                                 .getChildFile("spectra-capture.wav");
        expect(bundled.existsAsFile(), "The bundled capture signal should be in the repo.");
        expectEquals(AmpCapture::md5Hex(bundled), juce::String("36cd1af62985c2fac3e654333e36431e"));
    }

    void testEndDrift() {
        const auto sent = makeReamp(AmpCapture::kStandardFrames);
        auto recorded = makeReturn(sent, 300);
        constexpr int drift = 40;
        const auto region = static_cast<std::size_t>(AmpCapture::kStandardFrames - AmpCapture::kValidationFrames + 300);
        std::vector<float> chunk(recorded.begin() + static_cast<std::ptrdiff_t>(region),
                                 recorded.begin() + static_cast<std::ptrdiff_t>(region + AmpCapture::kValidationFrames));
        for (int sample = 0; sample < AmpCapture::kValidationFrames; ++sample) {
            const auto destination = region + static_cast<std::size_t>(drift + sample);
            if (destination < recorded.size()) {
                recorded[destination] = chunk[static_cast<std::size_t>(sample)];
            }
        }

        const auto analysis = AmpCapture::analyse(sent, recorded);
        expect(analysis.replicateEsr > AmpCapture::kReplicateEsrLimit, "A slipped end should fail the raw compare.");
        expect(std::abs(analysis.endDrift - drift) <= 2, "The slip should be measured, got " + juce::String(analysis.endDrift));
        expect(analysis.alignedEsr < AmpCapture::kReplicateEsrLimit,
               "Realigning the end should show the tone did not change, ESR " + juce::String(analysis.alignedEsr));
        expect(analysis.issue == AmpCapture::TakeIssue::Latency, "A clock slip is refused.");
        auto kept = AmpCapture::align(recorded, analysis.shift, AmpCapture::kStandardFrames);
        AmpCapture::finishTake(kept, analysis);
        const auto after = AmpCapture::esr(kept.data(),
                                           kept.data() + (AmpCapture::kStandardFrames - AmpCapture::kValidationFrames),
                                           AmpCapture::kValidationFrames);
        expect(after >= AmpCapture::kReplicateEsrLimit, "Refusing the slip leaves the end unaligned.");
    }

    void testHissResidual() {
        const auto sent = makeReamp(AmpCapture::kStandardFrames);
        auto recorded = makeReturn(sent, 300);
        juce::Random random(19);
        for (auto& sample : recorded) {
            sample += 0.015f * (random.nextFloat() * 2.0f - 1.0f);
        }
        auto analysis = AmpCapture::analyse(sent, recorded);
        expect(analysis.replicateEsr > AmpCapture::kReplicateEsrLimit,
               "Hiss should miss the fixed 0.01 bar, got " + juce::String(analysis.replicateEsr));
        expect(analysis.issue == AmpCapture::TakeIssue::None,
               "A leftover the size of the hiss is still the same pedal.");
        expect(analysis.hissWarning, "A hiss residual should warn instead of passing silently.");

        recorded = makeReturn(sent, 300);
        const auto end = static_cast<std::size_t>(AmpCapture::kStandardFrames - AmpCapture::kValidationFrames + 300);
        for (int sample = 0; sample < AmpCapture::kValidationFrames; ++sample) {
            const auto index = end + static_cast<std::size_t>(sample);
            if (index < recorded.size()) {
                recorded[index] += 0.2f * std::sin(0.07 * sample);
            }
        }
        analysis = AmpCapture::analyse(sent, recorded);
        expect(analysis.issue == AmpCapture::TakeIssue::Changed,
               "A different waveform at the end is not hiss.");
        expect(!analysis.hissWarning, "A real tone change is not a hiss warning.");
    }

    void testUnavailableDevice() {
        juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Standalone);
        ProfilerAudioProcessor processor;
        juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Undefined);

        // Before the first device callback, JUCE has no sample rate.
        expect(processor.getSampleRate() == 0.0);
        const auto reamp = makeReamp(AmpCapture::kRoundTripFrames);
        juce::String error;
        expect(!processor.beginAmpCapture(reamp, &error), "Capture should wait for an audio device.");
        expect(error.contains("48 kHz"), "The error should specify the required rate: " + error);
        expect(!processor.isAmpCaptureRunning(), "A failed start should leave the session idle.");
        expect(!processor.ampCaptureFinished(), "A failed start should not produce a take.");

        constexpr int blockSize = 512;
        processor.setRateAndBufferSizeDetails(AmpCapture::kSampleRate, blockSize);
        processor.prepareToPlay(AmpCapture::kSampleRate, blockSize);
        error.clear();
        expect(processor.beginAmpCapture(reamp, &error), error);
        juce::AudioBuffer<float> buffer(2, blockSize);
        buffer.clear();
        juce::MidiBuffer midi;
        processor.processBlock(buffer, midi);
        expect(processor.getAmpCaptureProgress() > 0.0f, "The first audio block should advance the capture.");
        processor.stopAmpCapture();
        processor.processBlock(buffer, midi);
        expect(processor.releaseStoppedAmpCapture());
        expect(!processor.isAmpCaptureRunning());
    }

    void testStandaloneLoopback() {
        {
            ProfilerAudioProcessor plugin;
            juce::String error;
            expect(!plugin.beginAmpCapture(makeReamp(AmpCapture::kRoundTripFrames), &error),
                   "Hosts own the device, so capture stays in the standalone.");
        }

        juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Standalone);
        ProfilerAudioProcessor processor;
        juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Undefined);
        constexpr int blockSize = 512;
        constexpr std::size_t loopDelay = 1500;

        juce::String error;
        processor.setRateAndBufferSizeDetails(44100.0, blockSize);
        processor.prepareToPlay(44100.0, blockSize);
        expect(!processor.beginAmpCapture(makeReamp(AmpCapture::kRoundTripFrames), &error),
               "The NAM signal needs a 48 kHz device.");

        processor.setRateAndBufferSizeDetails(AmpCapture::kSampleRate, blockSize);
        processor.prepareToPlay(AmpCapture::kSampleRate, blockSize);
        const auto reamp = makeReamp(AmpCapture::kRoundTripFrames);
        expect(processor.beginAmpCapture(reamp, &error), error);

        std::vector<float> played;
        juce::AudioBuffer<float> buffer(2, blockSize);
        juce::MidiBuffer midi;
        for (int block = 0; block < 2000 && !processor.ampCaptureFinished(); ++block) {
            for (int sample = 0; sample < blockSize; ++sample) {
                const auto time = played.size() + static_cast<std::size_t>(sample);
                const auto value = time >= loopDelay ? 0.5f * played[time - loopDelay] : 0.0f;
                buffer.setSample(0, sample, value);
                buffer.setSample(1, sample, value);
            }
            processor.processBlock(buffer, midi);
            played.insert(played.end(), buffer.getReadPointer(0), buffer.getReadPointer(0) + blockSize);
        }
        expect(processor.ampCaptureFinished(), "The capture should end after the reamp and its tail.");

        std::vector<float> sent;
        std::vector<float> recorded;
        expect(processor.takeAmpCapture(sent, recorded), "The finished capture should hand over its audio.");
        expectEquals(static_cast<int>(recorded.size()), AmpCapture::kRoundTripFrames + AmpCapture::kTailFrames);
        const auto analysis = AmpCapture::analyse(sent, recorded);
        expect(analysis.detected, "The loopback blips should come back.");
        expectEquals(analysis.latency, static_cast<int>(loopDelay));

        buffer.clear();
        for (int sample = 0; sample < blockSize; ++sample) {
            buffer.setSample(0, sample, 0.25f);
        }
        processor.processBlock(buffer, midi);
        expect(!processor.isAmpCaptureRunning(), "The processor should return to normal playback.");

        expect(processor.beginAmpCapture(reamp, &error), error);
        processor.stopAmpCapture();
        processor.processBlock(buffer, midi);
        expect(processor.releaseStoppedAmpCapture(), "Stop is acknowledged by the audio thread.");
        expect(!processor.isAmpCaptureRunning(), "A stopped capture frees the session.");
    }
};

static AmpCaptureUnitTests ampCaptureUnitTests;

}  // namespace
}  // namespace profiler_tests
