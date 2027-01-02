#include <JuceHeader.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include "Fx/PedalDrive.h"
#include "TestRunner.h"

// Drive pedals: level matched to the dry guitar, clean highs at full gain, no
// click when a knob or the model changes, and the trait each model is named for.
namespace profiler_tests {
namespace {

constexpr double kRate = 48000.0;

std::vector<float> sine(double hz, double seconds, float amplitude) {
    std::vector<float> samples((size_t)(kRate * seconds));
    for (size_t index = 0; index < samples.size(); ++index) {
        samples[index] = (float)(amplitude * std::sin(juce::MathConstants<double>::twoPi * hz * (double)index / kRate));
    }
    return samples;
}

// Plucked chords and single notes, peak -10 dBFS.
std::vector<float> guitar(double seconds) {
    std::vector<float> out((size_t)(kRate * seconds), 0.0f);
    juce::Random random(21);
    const float notes[] = {82.41f, 110.0f, 146.83f, 196.0f, 246.94f, 329.63f};
    auto pluck = [&](int start, float hz, float amplitude) {
        const int length = juce::jmax(2, (int)std::round(kRate / hz));
        std::vector<float> line((size_t)length);
        for (auto& value : line) {
            value = random.nextFloat() * 2.0f - 1.0f;
        }
        int index = 0;
        float previous = 0.0f;
        for (int sample = start; sample < (int)out.size() && sample < start + (int)(kRate * 2.5); ++sample) {
            const float current = line[(size_t)index];
            line[(size_t)index] = 0.996f * 0.5f * (current + previous);
            previous = current;
            out[(size_t)sample] += current * amplitude;
            index = (index + 1) % length;
        }
    };
    for (int step = 0, time = 0; time < (int)out.size(); ++step, time += (int)(kRate * 0.45)) {
        if ((step / 4) % 2 == 0) {
            pluck(time, notes[step % 6] * (step % 3 == 0 ? 2.0f : 1.0f), 0.5f);
        } else {
            for (int string = 0; string < 6; ++string) {
                pluck(time + string * (int)(kRate * 0.012), notes[string], 0.25f);
            }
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

double rms(const std::vector<float>& samples, size_t from) {
    double sum = 0.0;
    for (size_t index = from; index < samples.size(); ++index) {
        sum += (double)samples[index] * samples[index];
    }
    return std::sqrt(sum / (double)std::max<size_t>(1, samples.size() - from));
}

double decibels(double value) {
    return 20.0 * std::log10(std::max(1.0e-12, value));
}

template <typename Knobs>
void run(PedalDrive& pedal, std::vector<float>& samples, int model, Knobs&& knobs) {
    for (int offset = 0; offset < (int)samples.size(); offset += 256) {
        float drive = 5.0f;
        float tone = 50.0f;
        int current = model;
        knobs(offset / kRate, drive, tone, current);
        pedal.process(samples.data() + offset, std::min(256, (int)samples.size() - offset), current, drive, tone, 0.0f);
    }
}

double goertzel(const std::vector<float>& samples, double hz, size_t from) {
    const double coeff = 2.0 * std::cos(juce::MathConstants<double>::twoPi * hz / kRate);
    double q1 = 0.0;
    double q2 = 0.0;
    for (size_t index = from; index < samples.size(); ++index) {
        const double q0 = coeff * q1 - q2 + samples[index];
        q2 = q1;
        q1 = q0;
    }
    return std::sqrt(std::max(0.0, q1 * q1 + q2 * q2 - coeff * q1 * q2));
}

// Peak above 10 kHz in 64-sample windows between two times.
double highBandPeak(const std::vector<float>& samples, double from, double to) {
    juce::dsp::IIR::Filter<float> a(juce::dsp::IIR::Coefficients<float>::makeHighPass(kRate, 10000.0f, 0.5412f));
    juce::dsp::IIR::Filter<float> b(juce::dsp::IIR::Coefficients<float>::makeHighPass(kRate, 10000.0f, 1.3066f));
    double peak = 0.0;
    double window = 0.0;
    for (size_t index = 0; index < samples.size(); ++index) {
        const float high = b.processSample(a.processSample(samples[index]));
        window += (double)high * high;
        if (index % 64 == 63) {
            const double t = (double)index / kRate;
            if (t >= from && t < to) {
                peak = std::max(peak, std::sqrt(window / 64.0));
            }
            window = 0.0;
        }
    }
    return peak;
}

class FxPedalUnitTests : public juce::UnitTest {
   public:
    FxPedalUnitTests()
        : juce::UnitTest("FxPedal", "Profiler") {}

    void runTest() override {
        runCase("every drive plays at the dry level", [this] { testLevels(); });
        runCase("drives stay clean in the highs at full gain", [this] { testAliasing(); });
        runCase("drive knobs and model changes do not click", [this] { testClicks(); });
        runCase("each drive keeps its character", [this] { testCharacter(); });
        runCase("drives survive a hot signal", [this] { testHotInput(); });
        runCase("drive model indices stay in range", [this] { testModelBounds(); });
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

    void testModelBounds() {
        const auto input = sine(440.0, 0.05, 0.25f);
        const auto render = [&](int model) {
            PedalDrive pedal;
            pedal.prepare(kRate, 128);
            auto output = input;
            pedal.process(output.data(), static_cast<int>(output.size()), model, 5.0f, 65.0f, 0.0f);
            return output;
        };
        expect(render(-1) == render(0), "Negative indices select the first pedal.");
        expect(render(PedalDrive::kModelCount) == render(PedalDrive::kModelCount - 1), "Excessive indices select the last pedal.");
    }

    void testLevels() {
        const auto dry = guitar(6.0);
        for (int model = 0; model < PedalDrive::kModelCount; ++model) {
            PedalDrive pedal;
            pedal.prepare(kRate, 512);
            auto wet = dry;
            // The boost is unity with drive at 0; the others at drive 5.
            run(pedal, wet, model, [model](double, float& drive, float&, int&) { drive = model == PedalDrive::kBoost ? 0.0f : 5.0f; });
            const double difference = decibels(rms(wet, (size_t)kRate)) - decibels(rms(dry, (size_t)kRate));
            expect(std::abs(difference) < 1.5, juce::String(PedalDrive::info(model).name) + " plays " + juce::String(difference, 1) + " dB from the dry guitar");
        }
    }

    void testAliasing() {
        // A 2.5 kHz sine at full drive: everything that is not one of its harmonics folded back.
        constexpr int size = 1 << 14;
        for (int model = 0; model < PedalDrive::kModelCount; ++model) {
            PedalDrive pedal;
            pedal.prepare(kRate, 512);
            auto samples = sine(2500.0, 1.0, 0.3f);
            run(pedal, samples, model, [](double, float& drive, float& tone, int&) {
                drive = 10.0f;
                tone = 100.0f;
            });
            std::vector<float> buffer((size_t)size * 2, 0.0f);
            for (int index = 0; index < size; ++index) {
                const double phase = juce::MathConstants<double>::twoPi * index / size;
                const double window = 0.35875 - 0.48829 * std::cos(phase) + 0.14128 * std::cos(2.0 * phase) - 0.01168 * std::cos(3.0 * phase);
                buffer[(size_t)index] = samples[samples.size() - size + (size_t)index] * (float)window;
            }
            juce::dsp::FFT fft(14);
            fft.performFrequencyOnlyForwardTransform(buffer.data());
            double harmonic = 0.0;
            double folded = 0.0;
            for (int bin = 1; bin < size / 2; ++bin) {
                const double hz = bin * kRate / size;
                const double nearest = std::round(hz / 2500.0) * 2500.0;
                const double energy = (double)buffer[(size_t)bin] * buffer[(size_t)bin];
                if (nearest > 0.0 && std::abs(hz - nearest) < 30.0) {
                    harmonic += energy;
                } else if (hz > 40.0) {
                    folded += energy;
                }
            }
            const double ratio = 10.0 * std::log10(folded / std::max(1.0e-20, harmonic));
            expect(ratio < -60.0, juce::String(PedalDrive::info(model).name) + " folds back " + juce::String(ratio, 1) + " dB at full drive");
        }
    }

    void testClicks() {
        for (int model = 0; model < PedalDrive::kModelCount; ++model) {
            for (int knob = 0; knob < 3; ++knob) {
                PedalDrive pedal;
                pedal.prepare(kRate, 512);
                auto samples = sine(220.0, 3.2, 0.15f);
                const int other = (model + 3) % PedalDrive::kModelCount;
                run(pedal, samples, model, [knob, other](double t, float& drive, float& tone, int& current) {
                    float turn = 0.0f;
                    if (t >= 1.2 && t < 1.5) {
                        turn = (float)((t - 1.2) / 0.3);
                    } else if (t >= 1.5 && t < 2.2) {
                        turn = 1.0f;
                    } else if (t >= 2.2 && t < 2.5) {
                        turn = (float)(1.0 - (t - 2.2) / 0.3);
                    }
                    if (knob == 0) {
                        drive = turn * 10.0f;
                    } else if (knob == 1) {
                        tone = turn * 100.0f;
                    } else if (t >= 1.2 && t < 2.2) {
                        current = other;
                    }
                });
                const double resting = std::max({highBandPeak(samples, 0.7, 1.2), highBandPeak(samples, 1.7, 2.2), highBandPeak(samples, 2.7, 3.2), 3.0e-5});
                const double turning = std::max(highBandPeak(samples, 1.2, 1.7), highBandPeak(samples, 2.2, 2.7));
                const double rise = decibels(turning) - decibels(resting);
                const char* names[] = {"drive", "tone", "model change"};
                expect(rise <= 6.0 || decibels(turning) <= -75.0,
                       juce::String(PedalDrive::info(model).name) + " clicks on " + names[knob] + ": +" + juce::String(rise, 1) + " dB above 10 kHz");
            }
        }
    }

    void testCharacter() {
        auto harmonics = [](int model, double& second, double& third) {
            PedalDrive pedal;
            pedal.prepare(kRate, 512);
            auto samples = sine(220.0, 1.0, 0.15f);
            run(pedal, samples, model, [](double, float&, float&, int&) {});
            const size_t from = samples.size() / 2;
            const double first = goertzel(samples, 220.0, from);
            second = decibels(goertzel(samples, 440.0, from) / first);
            third = decibels(goertzel(samples, 660.0, from) / first);
        };
        double second = 0.0;
        double third = 0.0;
        // Germanium circuits are lopsided: strong even harmonics.
        for (int model : {PedalDrive::kFuzz, PedalDrive::kTreble}) {
            harmonics(model, second, third);
            expect(second > -32.0, juce::String(PedalDrive::info(model).name) + " should be asymmetric. H2 " + juce::String(second, 1) + " dB");
        }
        // Symmetric clippers: odd harmonics far above even ones.
        for (int model : {PedalDrive::kMuff, PedalDrive::kRodent, PedalDrive::kDistortion}) {
            harmonics(model, second, third);
            expect(third - second > 40.0, juce::String(PedalDrive::info(model).name) + " should be symmetric. H3-H2 " + juce::String(third - second, 1) + " dB");
        }

        // Low-signal response: the screamer keeps its lows under a mid hump, the
        // chainsaw lifts lows and upper mids, the treble booster thins the lows.
        auto response = [](int model, double hz) {
            PedalDrive pedal;
            pedal.prepare(kRate, 512);
            auto samples = sine(hz, 1.0, 0.003f);
            run(pedal, samples, model, [](double, float& drive, float&, int&) { drive = 2.0f; });
            return decibels(goertzel(samples, hz, samples.size() / 2) / goertzel(sine(hz, 1.0, 0.003f), hz, samples.size() / 2));
        };
        expect(response(PedalDrive::kScreamer, 900.0) - response(PedalDrive::kScreamer, 100.0) > 6.0, "Screamer should have its mid hump.");
        expect(response(PedalDrive::kChainsaw, 1400.0) - response(PedalDrive::kChainsaw, 500.0) > 6.0, "Chainsaw should lift its upper mids.");
        expect(response(PedalDrive::kTreble, 2500.0) - response(PedalDrive::kTreble, 150.0) > 10.0, "Treble booster should favour the highs.");
    }

    void testHotInput() {
        for (int model = 0; model < PedalDrive::kModelCount; ++model) {
            PedalDrive pedal;
            pedal.prepare(kRate, 512);
            auto samples = guitar(3.0);
            for (auto& value : samples) {
                value *= 3.0f;
            }
            run(pedal, samples, model, [](double, float& drive, float& tone, int&) {
                drive = 10.0f;
                tone = 100.0f;
            });
            float peak = 0.0f;
            bool finite = true;
            for (auto value : samples) {
                finite = finite && std::isfinite(value);
                peak = std::max(peak, std::abs(value));
            }
            expect(finite && peak < 4.0f && peak > 0.01f,
                   juce::String(PedalDrive::info(model).name) + " with a hot input: peak " + juce::String(peak, 2));
        }
    }
};

FxPedalUnitTests fxPedalUnitTests;

}  // namespace
}  // namespace profiler_tests
