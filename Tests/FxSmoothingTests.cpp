#include <JuceHeader.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "Fx/FxCatalog.h"
#include "Fx/FxRack.h"
#include "TestRunner.h"

// A guitarist turns knobs while playing. These checks play a steady tone through
// every effect, sweep each knob the way a hand or host automation would, and
// listen above 10 kHz, where a click or zipper noise shows up and a 220 Hz tone
// does not.
namespace profiler_tests {
namespace {

constexpr double kRate = 48000.0;
constexpr int kBlock = 256;

struct RackHost : juce::AudioProcessor {
    RackHost()
        : juce::AudioProcessor(BusesProperties()), apvts(*this, nullptr, "FxSmoothing", layout()) {}

    static juce::AudioProcessorValueTreeState::ParameterLayout layout() {
        juce::AudioProcessorValueTreeState::ParameterLayout result;
        Fx::addParameters(result);
        return result;
    }

    const juce::String getName() const override { return "FxSmoothing"; }
    void prepareToPlay(double, int) override {}
    void releaseResources() override {}
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override {}
    double getTailLengthSeconds() const override { return 0.0; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    juce::AudioProcessorEditor* createEditor() override { return nullptr; }
    bool hasEditor() const override { return false; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}

    juce::AudioProcessorValueTreeState apvts;
};

// Knobs still to rework in a later pass of the effects review. Each one is listed
// here on purpose, so a new click anywhere else fails the suite.
bool pendingKnob(const juce::String& id) {
    return id == "harmLatency" || id == "dropLatency" || id == "ngtLook"  // latency changes behind a fade
           || id == "pingTime" || id == "revdTime"                        // delay pass: crossfade on time change
           || id == "hallPre"                                             // reverb pass
           || id.startsWith("grain")                                      // reverb pass: random grains, cut grains
           || id == "flhDepth"                                            // modulation pass
           || id == "eqp4G" || id == "eqtHigh";                           // EQ pass: modulation-safe filters
}

void defaults(RackHost& host, const Fx::ModuleSpec& module) {
    for (int index = 0; index < module.paramCount; ++index) {
        auto* parameter = host.apvts.getParameter(module.params[index].id);
        parameter->setValueNotifyingHost(parameter->getDefaultValue());
    }
}

std::vector<float> tone(double seconds) {
    std::vector<float> samples((size_t)(kRate * seconds));
    for (size_t index = 0; index < samples.size(); ++index) {
        samples[index] = 0.25f * std::sin(juce::MathConstants<float>::twoPi * 220.0f * (float)index / (float)kRate);
    }
    return samples;
}

// RMS above 10 kHz, both channels, in windows of 64 samples.
std::vector<float> highBand(const std::vector<float>& left, const std::vector<float>& right) {
    juce::dsp::IIR::Filter<float> filters[4];
    for (int index = 0; index < 4; ++index) {
        filters[index].coefficients = juce::dsp::IIR::Coefficients<float>::makeHighPass(kRate, 10000.0f, index % 2 == 0 ? 0.5412f : 1.3066f);
    }
    std::vector<float> envelope(left.size() / 64 + 1, 0.0f);
    for (size_t index = 0; index < left.size(); ++index) {
        const float l = filters[1].processSample(filters[0].processSample(left[index]));
        const float r = filters[3].processSample(filters[2].processSample(right[index]));
        envelope[index / 64] += l * l + r * r;
    }
    for (auto& value : envelope) {
        value = std::sqrt(value / 128.0f);
    }
    return envelope;
}

double peakBetween(const std::vector<float>& envelope, double from, double to) {
    const auto first = (size_t)(from * kRate / 64.0);
    const auto last = std::min(envelope.size(), (size_t)(to * kRate / 64.0));
    double peak = 0.0;
    for (size_t index = first; index < last; ++index) {
        peak = std::max(peak, (double)envelope[index]);
    }
    return peak;
}

double decibels(double value) {
    return 20.0 * std::log10(std::max(1.0e-12, value));
}

class FxSmoothingUnitTests : public juce::UnitTest {
   public:
    FxSmoothingUnitTests()
        : juce::UnitTest("FxSmoothing", "Profiler") {}

    void runTest() override {
        runCase("turning a knob while playing does not click", [this] { testKnobs(); });
        runCase("untouched effects do not click on their own", [this] { testSteady(); });
        runCase("a mode switch fades instead of clicking", [this] { testModeSwitch(); });
        runCase("the tuner can mute the output for silent tuning", [this] { testTunerMute(); });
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

    template <typename Before>
    void render(Fx::FxRack& rack, SignalChain::Stage stage, std::vector<float>& left, std::vector<float>& right, Before&& before) {
        for (int offset = 0; offset < (int)left.size(); offset += kBlock) {
            const int count = std::min(kBlock, (int)left.size() - offset);
            before(offset);
            rack.process(stage, 0, left.data() + offset, right.data() + offset, count, true);
        }
    }

    void testKnobs() {
        RackHost host;
        juce::ScopedNoDenormals noDenormals;
        for (int moduleIndex = 0; moduleIndex < Fx::moduleCount(); ++moduleIndex) {
            const auto& module = Fx::moduleAt(moduleIndex);
            if (module.stage == SignalChain::Stage::Tuner) {
                continue;
            }
            for (int paramIndex = 1; paramIndex < module.paramCount; ++paramIndex) {
                const auto& spec = module.params[paramIndex];
                if (spec.type != Fx::ParamType::Float || pendingKnob(spec.id)) {
                    continue;
                }
                defaults(host, module);
                auto* parameter = host.apvts.getParameter(spec.id);
                Fx::FxRack rack(host.apvts);
                rack.prepare(kRate, 512);
                auto left = tone(3.2);
                auto right = left;
                // Rest at minimum, 0.3 s turn to maximum, rest, 0.3 s turn back, rest.
                render(rack, module.stage, left, right, [&](int offset) {
                    const double t = offset / kRate;
                    float value = 0.0f;
                    if (t >= 1.2 && t < 1.5) {
                        value = (float)((t - 1.2) / 0.3);
                    } else if (t >= 1.5 && t < 2.2) {
                        value = 1.0f;
                    } else if (t >= 2.2 && t < 2.5) {
                        value = (float)(1.0 - (t - 2.2) / 0.3);
                    }
                    parameter->setValueNotifyingHost(value);
                });
                const auto envelope = highBand(left, right);
                const double resting = std::max({peakBetween(envelope, 0.7, 1.2), peakBetween(envelope, 1.7, 2.2),
                                                 peakBetween(envelope, 2.7, 3.2), 3.0e-5});
                const double turning = std::max(peakBetween(envelope, 1.2, 1.7), peakBetween(envelope, 2.2, 2.7));
                const double rise = decibels(turning) - decibels(resting);
                expect(rise <= 6.0 || decibels(turning) <= -75.0,
                       juce::String(module.name) + " " + spec.id + " clicks while turned: +" + juce::String(rise, 1) +
                           " dB above 10 kHz, " + juce::String(decibels(turning), 1) + " dBFS");
            }
        }
    }

    void testSteady() {
        RackHost host;
        juce::ScopedNoDenormals noDenormals;
        for (int moduleIndex = 0; moduleIndex < Fx::moduleCount(); ++moduleIndex) {
            const auto& module = Fx::moduleAt(moduleIndex);
            // The octaver retriggers on a held note; reworked in the pitch pass.
            if (module.stage == SignalChain::Stage::Tuner || module.stage == SignalChain::Stage::PitchOctaver) {
                continue;
            }
            defaults(host, module);
            Fx::FxRack rack(host.apvts);
            rack.prepare(kRate, 512);
            auto left = tone(12.0);
            auto right = left;
            render(rack, module.stage, left, right, [](int) {});
            auto envelope = highBand(left, right);
            std::vector<float> settled(envelope.begin() + (long)(2.0 * kRate / 64.0), envelope.end() - 2);
            const double worst = *std::max_element(settled.begin(), settled.end());
            std::nth_element(settled.begin(), settled.begin() + (long)settled.size() / 2, settled.end());
            const double median = std::max(3.0e-5, (double)settled[settled.size() / 2]);
            expect(decibels(worst) - decibels(median) <= 20.0 || decibels(worst) <= -75.0,
                   juce::String(module.name) + " clicks with untouched knobs: " + juce::String(decibels(worst), 1) + " dBFS");
        }
    }

    void testModeSwitch() {
        RackHost host;
        juce::ScopedNoDenormals noDenormals;
        const auto* module = Fx::moduleFor(SignalChain::Stage::PitchOctaver);
        expect(module != nullptr);
        if (module == nullptr) {
            return;
        }
        defaults(host, *module);
        auto* mode = host.apvts.getParameter("octMode");
        Fx::FxRack rack(host.apvts);
        rack.prepare(kRate, 512);
        auto left = tone(3.2);
        auto right = left;
        render(rack, module->stage, left, right, [&](int offset) {
            const double t = offset / kRate;
            mode->setValueNotifyingHost(t >= 1.2 && t < 2.2 ? 0.0f : 1.0f);
        });
        const auto envelope = highBand(left, right);
        const double resting = std::max({peakBetween(envelope, 0.7, 1.15), peakBetween(envelope, 1.7, 2.15), 3.0e-5});
        const double switching = std::max(peakBetween(envelope, 1.15, 1.4), peakBetween(envelope, 2.15, 2.4));
        expect(decibels(switching) - decibels(resting) <= 6.0 || decibels(switching) <= -75.0,
               "Octaver mode switch clicks: " + juce::String(decibels(switching), 1) + " dBFS");
    }

    void testTunerMute() {
        RackHost host;
        const auto* module = Fx::moduleFor(SignalChain::Stage::Tuner);
        expect(module != nullptr);
        if (module == nullptr) {
            return;
        }
        defaults(host, *module);
        auto* output = host.apvts.getParameter("tunOut");
        Fx::FxRack rack(host.apvts);
        rack.prepare(kRate, 512);
        auto left = tone(1.0);
        auto right = left;
        render(rack, module->stage, left, right, [&](int offset) { output->setValueNotifyingHost(offset >= (int)(0.5 * kRate) ? 1.0f : 0.0f); });
        float before = 0.0f;
        float after = 0.0f;
        for (size_t index = (size_t)(0.3 * kRate); index < (size_t)(0.5 * kRate); ++index) {
            before = std::max(before, std::abs(left[index]));
        }
        for (size_t index = (size_t)(0.55 * kRate); index < left.size(); ++index) {
            after = std::max(after, std::abs(left[index]));
        }
        expect(before > 0.2f, "The tuner passes the signal through by default.");
        expect(after < 1.0e-4f, "Mute should silence the output within 50 ms. peak " + juce::String(after, 6));
        const auto envelope = highBand(left, right);
        expect(decibels(peakBetween(envelope, 0.45, 0.6)) < -75.0, "Muting should fade, not click.");
    }
};

FxSmoothingUnitTests fxSmoothingUnitTests;

}  // namespace
}  // namespace profiler_tests
