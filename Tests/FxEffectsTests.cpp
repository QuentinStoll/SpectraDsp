#include <JuceHeader.h>

#include <cmath>
#include <vector>

#include "Fx/FxCatalog.h"
#include "Fx/FxDsp.h"
#include "Fx/FxRack.h"
#include "TestRunner.h"

// Delays, reverbs, modulation and pitch: the levels they add, the tails they keep
// when switched off, and what each one is meant to do to a note.
namespace profiler_tests {
namespace {

constexpr double kRate = 48000.0;

struct EffectsHost : juce::AudioProcessor {
    EffectsHost()
        : juce::AudioProcessor(BusesProperties()), apvts(*this, nullptr, "FxEffects", layout()) {}
    static juce::AudioProcessorValueTreeState::ParameterLayout layout() {
        juce::AudioProcessorValueTreeState::ParameterLayout result;
        Fx::addParameters(result);
        return result;
    }
    const juce::String getName() const override { return "FxEffects"; }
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

void defaults(EffectsHost& host, const Fx::ModuleSpec& module) {
    for (int index = 0; index < module.paramCount; ++index) {
        auto* parameter = host.apvts.getParameter(module.params[index].id);
        parameter->setValueNotifyingHost(parameter->getDefaultValue());
    }
}

std::vector<float> sine(double hz, double seconds, double amplitude) {
    std::vector<float> samples((size_t)(kRate * seconds));
    for (size_t index = 0; index < samples.size(); ++index) {
        samples[index] = (float)(amplitude * std::sin(juce::MathConstants<double>::twoPi * hz * (double)index / kRate));
    }
    return samples;
}

// Plucked strings: notes and chords, peak -10 dBFS.
std::vector<float> guitar(double seconds) {
    std::vector<float> out((size_t)(kRate * seconds), 0.0f);
    juce::Random random(3);
    const float notes[] = {82.41f, 110.0f, 146.83f, 196.0f, 246.94f, 329.63f};
    for (int step = 0, time = 0; time < (int)out.size(); ++step, time += (int)(kRate * 0.45)) {
        const float hz = notes[step % 6] * (step % 3 == 0 ? 2.0f : 1.0f);
        const int length = juce::jmax(2, (int)std::round(kRate / hz));
        std::vector<float> line((size_t)length);
        for (auto& value : line) {
            value = random.nextFloat() * 2.0f - 1.0f;
        }
        float previous = 0.0f;
        for (int sample = time, index = 0; sample < (int)out.size() && sample < time + (int)(kRate * 2.5); ++sample) {
            const float current = line[(size_t)index];
            line[(size_t)index] = 0.996f * 0.5f * (current + previous);
            previous = current;
            out[(size_t)sample] += current * 0.5f;
            index = (index + 1) % length;
        }
    }
    float peak = 1.0e-9f;
    for (auto value : out) {
        peak = std::max(peak, std::abs(value));
    }
    for (auto& value : out) {
        value *= 0.3f / peak;
    }
    return out;
}

double rms(const std::vector<float>& samples, size_t from, size_t to) {
    double sum = 0.0;
    to = std::min(to, samples.size());
    for (size_t index = from; index < to; ++index) {
        sum += (double)samples[index] * samples[index];
    }
    return std::sqrt(sum / (double)std::max<size_t>(1, to - from));
}

double decibels(double value) {
    return 20.0 * std::log10(std::max(1.0e-12, value));
}

// Level of one frequency in the second half, as a sine amplitude.
double amplitudeAt(const std::vector<float>& samples, double hz) {
    const size_t from = samples.size() / 2;
    const double coeff = 2.0 * std::cos(juce::MathConstants<double>::twoPi * hz / kRate);
    double q1 = 0.0;
    double q2 = 0.0;
    for (size_t index = from; index < samples.size(); ++index) {
        const double q0 = coeff * q1 - q2 + samples[index];
        q2 = q1;
        q1 = q0;
    }
    return 2.0 * std::sqrt(std::max(0.0, q1 * q1 + q2 * q2 - coeff * q1 * q2)) / (double)(samples.size() - from);
}

class FxEffectsUnitTests : public juce::UnitTest {
   public:
    FxEffectsUnitTests()
        : juce::UnitTest("FxEffects", "Profiler") {}

    void runTest() override {
        runCase("switching an effect on keeps the level", [this] { testLevels(); });
        runCase("delays and reverbs ring out when switched off", [this] { testTrails(); });
        runCase("the reverse delay plays notes backwards at pitch", [this] { testReverse(); });
        runCase("granular grains play at the recorded pitch", [this] { testGranular(); });
        runCase("the octaver adds both octaves at any sample rate", [this] { testOctaver(); });
        runCase("the hard flanger stays bounded at full resonance", [this] { testFlanger(); });
        runCase("reverbs last as long as their Decay setting", [this] { testDecay(); });
        runCase("compressor and gate meters follow the signal", [this] { testMeters(); });
        runCase("the FX loop sends, returns and blends", [this] { testFxLoop(); });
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

    std::pair<std::vector<float>, std::vector<float>> play(EffectsHost& host, const Fx::ModuleSpec& module, const std::vector<float>& input,
                                                           double rate, std::function<void(double)> before = {}) {
        Fx::FxRack rack(host.apvts);
        rack.prepare(rate, 512);
        auto left = input;
        auto right = input;
        for (int offset = 0; offset < (int)left.size(); offset += 256) {
            if (before) {
                before(offset / rate);
            }
            rack.process(module.stage, 0, left.data() + offset, right.data() + offset, std::min(256, (int)left.size() - offset), true);
        }
        return {left, right};
    }

    void testLevels() {
        EffectsHost host;
        const auto dry = guitar(8.0);
        for (int index = 0; index < Fx::moduleCount(); ++index) {
            const auto& module = Fx::moduleAt(index);
            if (module.stage == SignalChain::Stage::Tuner) {
                continue;
            }
            defaults(host, module);
            const auto [left, right] = play(host, module, dry, kRate);
            const double added = decibels(0.5 * (rms(left, (size_t)kRate, left.size()) + rms(right, (size_t)kRate, right.size()))) - decibels(rms(dry, (size_t)kRate, dry.size()));
            expect(added > -2.0 && added < 2.5, juce::String(module.name) + " changes the level by " + juce::String(added, 1) + " dB when switched on");
        }
    }

    void testTrails() {
        EffectsHost host;
        const SignalChain::Stage stages[] = {SignalChain::Stage::ReverbHall, SignalChain::Stage::ReverbPlate, SignalChain::Stage::DelayPingPong,
                                             SignalChain::Stage::DelayTape, SignalChain::Stage::DelayDark};
        for (auto stage : stages) {
            const auto* module = Fx::moduleFor(stage);
            defaults(host, *module);
            auto* bypass = host.apvts.getParameter(module->bypassId());
            // One second of a note, then the note and the effect stop together.
            auto input = sine(330.0, 1.0, 0.3);
            input.resize((size_t)(kRate * 2.5), 0.0f);
            const auto [left, right] = play(host, *module, input, kRate, [bypass](double t) { bypass->setValueNotifyingHost(t < 1.0 ? 1.0f : 0.0f); });
            const double tail = decibels(rms(left, (size_t)(kRate * 1.25), (size_t)(kRate * 1.35)));
            const double later = decibels(rms(left, (size_t)(kRate * 2.4), left.size()));
            expect(tail > -45.0, juce::String(module->name) + " tail after switching off: " + juce::String(tail, 1) + " dBFS");
            expect(later < tail, juce::String(module->name) + " tail should keep fading.");
            bypass->setValueNotifyingHost(1.0f);
        }
    }

    void testReverse() {
        FxDsp::ReverseDelay reverse;
        reverse.prepare(kRate, 512);
        auto left = sine(440.0, 3.0, 0.3);
        auto right = left;
        FxDsp::ReverseDelaySettings settings;
        settings.mix = 100.0f;
        settings.mode = 1;
        for (int offset = 0; offset < (int)left.size(); offset += 256) {
            reverse.process(0, left.data() + offset, right.data() + offset, std::min(256, (int)left.size() - offset), settings);
        }
        // A sine played backwards is the same sine: nearly all the energy stays at 440 Hz.
        const double atPitch = amplitudeAt(left, 440.0) / std::sqrt(2.0);
        const double total = rms(left, left.size() / 2, left.size());
        expect(atPitch / total > 0.9, "Reverse should keep the note's pitch. share " + juce::String(atPitch / total, 3));
    }

    void testGranular() {
        FxDsp::GranularReverb granular;
        granular.prepare(kRate, 512);
        auto left = sine(440.0, 3.0, 0.3);
        auto right = left;
        FxDsp::GranularSettings settings;
        settings.mix = 100.0f;
        settings.feedback = 0.0f;
        for (int offset = 0; offset < (int)left.size(); offset += 256) {
            granular.process(0, left.data() + offset, right.data() + offset, std::min(256, (int)left.size() - offset), settings);
        }
        expect(amplitudeAt(left, 440.0) > 20.0 * amplitudeAt(left, 880.0), "Grains should play at 440 Hz, not an octave up.");
    }

    void testOctaver() {
        for (double rate : {44100.0, 48000.0, 96000.0}) {
            FxDsp::Octaver octaver;
            octaver.prepare(rate, 512);
            std::vector<float> left((size_t)(rate * 2.0));
            for (size_t index = 0; index < left.size(); ++index) {
                left[index] = (float)(0.2 * std::sin(juce::MathConstants<double>::twoPi * 110.0 * (double)index / rate));
            }
            auto right = left;
            FxDsp::OctaverSettings settings;
            settings.mix1 = 100.0f;
            settings.mix2 = 100.0f;
            for (int offset = 0; offset < (int)left.size(); offset += 256) {
                octaver.process(0, left.data() + offset, right.data() + offset, std::min(256, (int)left.size() - offset), settings);
            }
            auto at = [&](double hz) {
                const size_t from = left.size() / 2;
                const double coeff = 2.0 * std::cos(juce::MathConstants<double>::twoPi * hz / rate);
                double q1 = 0.0;
                double q2 = 0.0;
                for (size_t index = from; index < left.size(); ++index) {
                    const double q0 = coeff * q1 - q2 + left[index];
                    q2 = q1;
                    q1 = q0;
                }
                return 2.0 * std::sqrt(std::max(0.0, q1 * q1 + q2 * q2 - coeff * q1 * q2)) / (double)(left.size() - from);
            };
            const double note = decibels(at(110.0));
            const double down1 = decibels(at(55.0)) - note;
            const double down2 = decibels(at(27.5)) - note;
            const juce::String where = " at " + juce::String(rate, 0) + " Hz";
            expect(down1 > -8.0 && down1 < 8.0, "Octave down should play about as loud as the note" + where + ": " + juce::String(down1, 1) + " dB");
            expect(down2 > -8.0 && down2 < 8.0, "Two octaves down should play about as loud as the note" + where + ": " + juce::String(down2, 1) + " dB");
        }
    }

    void testFlanger() {
        EffectsHost host;
        const auto* module = Fx::moduleFor(SignalChain::Stage::FlangerHard);
        defaults(host, *module);
        for (int index = 1; index < module->paramCount; ++index) {
            if (module->params[index].type == Fx::ParamType::Float) {
                host.apvts.getParameter(module->params[index].id)->setValueNotifyingHost(1.0f);
            }
        }
        auto input = guitar(6.0);
        for (auto& value : input) {
            value *= 1.8f;
        }
        const auto [left, right] = play(host, *module, input, kRate);
        float peak = 0.0f;
        for (size_t index = 0; index < left.size(); ++index) {
            peak = std::max({peak, std::abs(left[index]), std::abs(right[index])});
        }
        expect(peak < 3.0f, "Full resonance should not run away. peak " + juce::String(peak, 2));
    }

    // Time to lose 60 dB after a short burst, from the Schroeder curve (T30 doubled).
    template <typename Reverb, typename Settings>
    double decayTime(Reverb& reverb, Settings settings) {
        reverb.prepare(kRate, 512);
        std::vector<float> left((size_t)(kRate * 10.0), 0.0f);
        juce::Random random(4);
        for (int index = 0; index < (int)(kRate * 0.2); ++index) {
            left[(size_t)index] = random.nextFloat() * 0.6f - 0.3f;
        }
        auto right = left;
        for (int offset = 0; offset < (int)left.size(); offset += 256) {
            reverb.process(0, left.data() + offset, right.data() + offset, std::min(256, (int)left.size() - offset), settings);
        }
        std::vector<double> remaining(left.size());
        double sum = 0.0;
        for (size_t index = left.size(); index-- > 0;) {
            sum += (double)left[index] * left[index] + (double)right[index] * right[index];
            remaining[index] = sum;
        }
        const size_t start = (size_t)(kRate * 0.2);
        double at5 = -1.0;
        for (size_t index = start; index < left.size(); ++index) {
            const double level = 10.0 * std::log10(remaining[index] / remaining[start]);
            if (at5 < 0.0 && level < -5.0) {
                at5 = (double)(index - start) / kRate;
            }
            if (level < -35.0) {
                return ((double)(index - start) / kRate - at5) * 2.0;
            }
        }
        return -1.0;
    }

    void testDecay() {
        for (float decay : {1.0f, 2.0f}) {
            FxDsp::PlateReverb plate;
            FxDsp::PlateSettings plateSettings;
            plateSettings.mix = 100.0f;
            plateSettings.decay = decay;
            plateSettings.predelayMs = 0.0f;
            const double plateTime = decayTime(plate, plateSettings);
            expect(plateTime > decay * 0.7 && plateTime < decay * 1.15, "Plate set to " + juce::String(decay, 1) + " s lasts " + juce::String(plateTime, 2) + " s");

            FxDsp::SpringReverb spring;
            FxDsp::SpringSettings springSettings;
            springSettings.mix = 100.0f;
            springSettings.decay = decay;
            const double springTime = decayTime(spring, springSettings);
            expect(springTime > decay * 0.7 && springTime < decay * 1.15, "Spring set to " + juce::String(decay, 1) + " s lasts " + juce::String(springTime, 2) + " s");
        }
        FxDsp::HallReverb hall;
        FxDsp::HallSettings hallSettings;
        hallSettings.mix = 100.0f;
        hallSettings.decay = 3.0f;
        hallSettings.predelayMs = 0.0f;
        const double hallTime = decayTime(hall, hallSettings);
        expect(hallTime > 2.1 && hallTime < 3.45, "Hall set to 3 s lasts " + juce::String(hallTime, 2) + " s");
    }

    void testMeters() {
        EffectsHost host;
        const auto* compressor = Fx::moduleFor(SignalChain::Stage::CompBlack);
        defaults(host, *compressor);
        Fx::FxRack rack(host.apvts);
        rack.prepare(kRate, 512);
        auto loud = sine(220.0, 0.5, 0.5);
        auto right = loud;
        for (int offset = 0; offset < (int)loud.size(); offset += 256) {
            rack.process(compressor->stage, 0, loud.data() + offset, right.data() + offset, std::min(256, (int)loud.size() - offset), true);
        }
        float level = 0.0f;
        float reduction = 0.0f;
        expect(rack.readMeter(compressor->stage, level, reduction), "The compressor meter should be live.");
        // -6 dBFS into a -18 dB threshold at 6:1: about 10 dB of reduction.
        expect(level > -9.0f && level < -3.0f, "Detector level " + juce::String(level, 1) + " dB");
        expect(reduction > 7.0f && reduction < 13.0f, "Gain reduction " + juce::String(reduction, 1) + " dB");

        const auto* gate = Fx::moduleFor(SignalChain::Stage::NoiseGate);
        defaults(host, *gate);
        auto quiet = sine(220.0, 0.5, 0.001);
        auto quietRight = quiet;
        for (int offset = 0; offset < (int)quiet.size(); offset += 256) {
            rack.process(gate->stage, 0, quiet.data() + offset, quietRight.data() + offset, std::min(256, (int)quiet.size() - offset), true);
        }
        expect(rack.readMeter(gate->stage, level, reduction) || level <= -79.0f);
        expect(reduction > 30.0f, "A signal under the threshold should be gated. reduction " + juce::String(reduction, 1) + " dB");
    }

    void testFxLoop() {
        EffectsHost host;
        const auto* loop = Fx::moduleFor(SignalChain::Stage::FxLoop);
        defaults(host, *loop);
        Fx::FxRack rack(host.apvts);
        rack.prepare(kRate, 512);
        constexpr int n = 512;
        std::vector<float> sendL(n), sendR(n), back(n, 0.25f);
        auto run = [&](float input, bool withReturn) {
            std::vector<float> left(n, input), right(n, input);
            // Let the block's fade-in settle first.
            for (int pass = 0; pass < 20; ++pass) {
                std::fill(left.begin(), left.end(), input);
                std::fill(right.begin(), right.end(), input);
                std::fill(sendL.begin(), sendL.end(), 0.0f);
                rack.setFxLoopIo(sendL.data(), sendR.data(), withReturn ? back.data() : nullptr, nullptr, n);
                rack.process(loop->stage, 0, left.data(), right.data(), n, true);
            }
            return std::pair<float, float>{left.back(), right.back()};
        };
        auto [outL, outR] = run(0.5f, true);
        expect(std::abs(sendL.back() - 0.5f) < 1.0e-4f && std::abs(sendR.back() - 0.5f) < 1.0e-4f, "The send carries the signal at 0 dB.");
        expect(std::abs(outL - 0.25f) < 1.0e-4f && std::abs(outR - 0.25f) < 1.0e-4f, "In series the output is the return.");
        host.apvts.getParameter("fxlMix")->setValueNotifyingHost(0.5f);
        host.apvts.getParameter("fxlSend")->setValueNotifyingHost(host.apvts.getParameter("fxlSend")->convertTo0to1(-6.0f));
        auto [halfL, halfR] = run(0.5f, true);
        expect(std::abs(halfL - 0.375f) < 1.0e-3f, "Half mix blends dry and return: " + juce::String(halfL, 4));
        expect(std::abs(sendL.back() - 0.5f * juce::Decibels::decibelsToGain(-6.0f)) < 1.0e-3f, "The send level trims the send.");
        auto [dryL, dryR] = run(0.5f, false);
        expect(std::abs(dryL - 0.5f) < 1.0e-4f, "Without a return the dry signal passes.");
        float level = 0.0f;
        float returned = 0.0f;
        rack.readMeter(loop->stage, level, returned);
        expect(level > -20.0f && returned <= -79.0f, "Meters show the send and no return: " + juce::String(level, 1) + " / " + juce::String(returned, 1));
    }
};

FxEffectsUnitTests fxEffectsUnitTests;

}  // namespace
}  // namespace profiler_tests
