#include <JuceHeader.h>

#include <cmath>
#include <vector>

#include "Fx/FxDsp.h"
#include "TestRunner.h"

// Stage tuner: a plucked string from the low B of a five-string bass to the top
// of a guitar neck, a strummed chord, the A4 reference and the silent mode.
namespace profiler_tests {
namespace {

std::vector<float> pluck(double rate, double hz, double seconds, int partials, double gain) {
    std::vector<float> samples((size_t)(rate * seconds));
    for (size_t index = 0; index < samples.size(); ++index) {
        const double t = (double)index / rate;
        double value = 0.0;
        for (int harmonic = 1; harmonic <= partials; ++harmonic) {
            value += std::sin(juce::MathConstants<double>::twoPi * hz * harmonic * t) / harmonic * std::exp(-t * (0.6 + 0.4 * harmonic));
        }
        samples[index] = (float)(gain * value);
    }
    return samples;
}

class FxTunerUnitTests : public juce::UnitTest {
   public:
    FxTunerUnitTests()
        : juce::UnitTest("FxTuner", "Profiler") {}

    void runTest() override {
        runCase("tuner reads a plucked string within one cent", [this] { testMono(); });
        runCase("tuner reads every string of a strum", [this] { testPoly(); });
        runCase("tuner follows the A4 reference", [this] { testReference(); });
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

    // Mean cents error between 0.3 s and 1.5 s, and the time of the first reading within 3 cents.
    void measure(double rate, double hz, float reference, double& error, double& firstSeconds) {
        auto left = pluck(rate, hz, 2.0, 8, 0.3);
        auto right = left;
        FxDsp::Tuner tuner;
        tuner.prepare(rate, 512);
        FxDsp::TunerSettings settings;
        settings.reference = reference;
        double sum = 0.0;
        int count = 0;
        firstSeconds = -1.0;
        const double truth = 1200.0 * std::log2(hz / reference);
        for (int offset = 0; offset < (int)left.size(); offset += 256) {
            Fx::TunerSnapshot snapshot;
            tuner.process(0, left.data() + offset, right.data() + offset, std::min(256, (int)left.size() - offset), settings, snapshot);
            if (snapshot.count < 1 || snapshot.held) {
                continue;
            }
            const double reading = ((double)snapshot.midi[0] - 69.0) * 100.0 + (double)snapshot.cents[0];
            const double t = offset / rate;
            if (firstSeconds < 0.0 && std::abs(reading - truth) < 3.0) {
                firstSeconds = t;
            }
            if (t > 0.3 && t < 1.5) {
                sum += reading - truth;
                ++count;
            }
        }
        error = count > 0 ? sum / count : 1000.0;
    }

    void testMono() {
        const double notes[] = {30.87, 41.2, 55.0, 82.41, 110.0, 196.0, 329.63, 659.26, 1318.51};
        for (double rate : {44100.0, 48000.0, 96000.0}) {
            for (double note : notes) {
                for (double detune : {0.0, 13.0, -27.0}) {
                    const double hz = note * std::pow(2.0, detune / 1200.0);
                    double error = 0.0;
                    double first = 0.0;
                    measure(rate, hz, 440.0f, error, first);
                    expect(std::abs(error) < 1.0, juce::String(hz, 2) + " Hz at " + juce::String(rate, 0) + " Hz reads " + juce::String(error, 2) + " cents off");
                    expect(first >= 0.0 && first < 0.15, juce::String(hz, 2) + " Hz takes " + juce::String(first * 1000.0, 0) + " ms to settle");
                }
            }
        }
    }

    void testPoly() {
        constexpr double rate = 48000.0;
        const double strings[] = {82.41, 110.0, 146.83, 196.0, 246.94, 329.63};
        const double detunes[] = {-12.0, 7.0, 0.0, -4.0, 15.0, -9.0};
        std::vector<float> left((size_t)(rate * 1.2), 0.0f);
        for (int string = 0; string < 6; ++string) {
            const auto note = pluck(rate, strings[string] * std::pow(2.0, detunes[string] / 1200.0), 1.2, 6, 0.08);
            for (size_t index = 0; index < left.size(); ++index) {
                left[index] += note[index];
            }
        }
        auto right = left;
        FxDsp::Tuner tuner;
        tuner.prepare(rate, 512);
        FxDsp::TunerSettings settings;
        settings.mode = 1;
        Fx::TunerSnapshot last;
        for (int offset = 0; offset < (int)left.size(); offset += 256) {
            Fx::TunerSnapshot snapshot;
            tuner.process(0, left.data() + offset, right.data() + offset, 256, settings, snapshot);
            last = snapshot;
        }
        expectEquals(last.count, 6);
        for (int string = 0; string < juce::jmin(6, last.count); ++string) {
            expect(std::abs(last.cents[string] - detunes[string]) < 1.0,
                   "String " + juce::String(string + 1) + " reads " + juce::String(last.cents[string], 1) + " cents, plays " + juce::String(detunes[string], 0));
        }
    }

    void testReference() {
        // A string at 432 Hz is in tune against A4 = 432 and 31.8 cents flat against 440.
        double error = 0.0;
        double first = 0.0;
        measure(48000.0, 432.0, 432.0f, error, first);
        expect(std::abs(error) < 1.0, "432 Hz against A4 = 432 reads " + juce::String(error, 2) + " cents");
        measure(48000.0, 432.0, 440.0f, error, first);
        expect(std::abs(error) < 1.0, "432 Hz against A4 = 440 is off by " + juce::String(error, 2) + " cents from -31.8");
    }
};

FxTunerUnitTests fxTunerUnitTests;

}  // namespace
}  // namespace profiler_tests
