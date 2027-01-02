#include <JuceHeader.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

#include "SpectraRateAdapter.h"
#include "TestRunner.h"

namespace profiler_tests {
namespace {

void identity(const float* input, float* output, int frames) {
    std::copy_n(input, frames, output);
}

class RateAdapterTests : public juce::UnitTest {
   public:
    RateAdapterTests()
        : juce::UnitTest("RateAdapter", "Profiler") {}

    void runTest() override {
        runCase("rate adapter rejects invalid sample rates", [this] { testInvalidRates(); });
        runCase("rate adapter rejects overflowing block sizes", [this] { testInvalidSizes(); });
        runCase("rate adapter preserves silence across rate changes", [this] { testSilence(); });
        runCase("rate adapter reports the impulse latency", [this] { testImpulse(); });
        runCase("rate adapter preserves irregular block boundaries", [this] { testPartitions(); });
        runCase("rate adapter clears history when reconfigured", [this] { testReprepare(); });
        runCase("rate adapter bounds callbacks and applies model gain", [this] { testCallback(); });
        runCase("rate adapter ignores invalid buffers and empty blocks", [this] { testInvalidBuffers(); });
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

    void expectInvalid(double hostRate, double modelRate, int frames) {
        SpectraRateAdapter adapter;
        try {
            adapter.prepare(hostRate, modelRate, frames);
            expect(false, "Invalid configuration should throw.");
        } catch (const std::invalid_argument&) {
            expect(true);
        }
    }

    void testInvalidRates() {
        for (const double invalid : {0.0, -1.0, std::numeric_limits<double>::infinity(),
                                     std::numeric_limits<double>::quiet_NaN()}) {
            expectInvalid(invalid, 48000.0, 64);
            expectInvalid(48000.0, invalid, 64);
        }
    }

    void testInvalidSizes() {
        expectInvalid(48000.0, 48000.0, std::numeric_limits<int>::max());
        expectInvalid(1.0, 48000.0, 48000);
    }

    void expectContinuous(const SpectraRateAdapter& adapter) {
        expectEquals(adapter.droppedSamples(), 0);
        expectEquals(adapter.underruns(), 0);
    }

    void testSilence() {
        const std::vector<float> input(4096, 0.0f);
        for (const double hostRate : {32000.0, 44100.0, 48000.0, 96000.0, 192000.0}) {
            SpectraRateAdapter adapter;
            adapter.prepare(hostRate, 48000.0, 128);
            std::vector<float> output(input.size(), 1.0f);
            adapter.process(input.data(), output.data(), static_cast<int>(input.size()), identity);
            expect(output == input, "Silence should remain silent at " + juce::String(hostRate));
            expectContinuous(adapter);
        }
    }

    void testImpulse() {
        std::vector<float> input(1024, 0.0f);
        input.front() = 1.0f;
        for (const double hostRate : {32000.0, 44100.0, 48000.0, 96000.0, 192000.0}) {
            SpectraRateAdapter adapter;
            adapter.prepare(hostRate, 48000.0, 128);
            std::vector<float> output(input.size(), 0.0f);
            adapter.process(input.data(), output.data(), static_cast<int>(input.size()), identity);
            const auto peak = std::max_element(output.begin(), output.end(), [](float a, float b) {
                return std::abs(a) < std::abs(b);
            });
            expect(std::abs(*peak) > 0.1f);
            expectEquals(static_cast<int>(peak - output.begin()), adapter.latencySamples());
            expectContinuous(adapter);

            SpectraRateAdapter singleFrame;
            singleFrame.prepare(hostRate, 48000.0, 1);
            std::vector<float> singleOutput(input.size());
            singleFrame.process(input.data(), singleOutput.data(), static_cast<int>(input.size()), identity);
            expectEquals(singleFrame.latencySamples(), adapter.latencySamples());
            expect(singleOutput == output, "Latency and impulse response should be independent of block size.");
            expectContinuous(singleFrame);
        }
    }

    void testPartitions() {
        std::vector<float> input(4097);
        juce::Random random(31);
        for (auto& sample : input) {
            sample = random.nextFloat() - 0.5f;
        }
        SpectraRateAdapter whole;
        SpectraRateAdapter split;
        whole.prepare(44100.0, 48000.0, 128);
        split.prepare(44100.0, 48000.0, 128);
        std::vector<float> expected(input.size());
        std::vector<float> actual(input.size());
        whole.process(input.data(), expected.data(), static_cast<int>(input.size()), identity);
        for (int offset = 0; offset < static_cast<int>(input.size());) {
            const int frames = std::min(random.nextInt(127) + 1, static_cast<int>(input.size()) - offset);
            split.process(input.data() + offset, actual.data() + offset, frames, identity);
            offset += frames;
        }
        expectContinuous(whole);
        expectContinuous(split);
        expect(actual == expected, "Splitting the stream should preserve every sample.");
    }

    void testReprepare() {
        SpectraRateAdapter adapter;
        adapter.prepare(44100.0, 48000.0, 128);
        std::vector<float> input(512, 0.5f);
        std::vector<float> output(input.size());
        adapter.process(input.data(), output.data(), 512, identity);
        expect(output.back() > 0.4f);
        adapter.prepare(96000.0, 48000.0, 64);
        std::fill(input.begin(), input.end(), 0.0f);
        adapter.process(input.data(), output.data(), 512, identity);
        expect(output == input);
        expectContinuous(adapter);
    }

    void testCallback() {
        SpectraRateAdapter adapter;
        adapter.prepare(32000.0, 48000.0, 64);
        std::vector<float> input(1025, 0.5f);
        std::vector<float> output(input.size());
        int largest = 0;
        adapter.process(input.data(), output.data(), static_cast<int>(input.size()),
                        [&](const float* in, float* out, int frames) {
                            largest = std::max(largest, frames);
                            for (int i = 0; i < frames; ++i) {
                                out[i] = in[i] * 0.5f;
                            }
                        });
        expect(largest > 0 && largest <= adapter.maxCallbackFrames());
        expectWithinAbsoluteError(output.back(), 0.25f, 0.001f);
        expectContinuous(adapter);
    }

    void testInvalidBuffers() {
        SpectraRateAdapter adapter;
        adapter.prepare(48000.0, 44100.0, 128);
        int calls = 0;
        const auto count = [&](const float*, float*, int) { ++calls; };
        const float input = 0.5f;
        float output = -1.0f;
        adapter.process(nullptr, &output, 1, count);
        adapter.process(&input, nullptr, 1, count);
        adapter.process(&input, &output, 0, count);
        adapter.process(&input, &output, -1, count);
        expectEquals(calls, 0);
        expectEquals(output, -1.0f);
        expectContinuous(adapter);
    }
};

RateAdapterTests rateAdapterTests;

}  // namespace
}  // namespace profiler_tests
