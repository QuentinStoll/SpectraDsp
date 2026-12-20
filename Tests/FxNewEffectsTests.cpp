#include <JuceHeader.h>

#include <cmath>
#include <vector>

#include "Fx/FxCatalog.h"
#include "Fx/FxExtra.h"
#include "Fx/FxRack.h"
#include "SignalChainLayout.h"
#include "TestRunner.h"

// Tremolo, wah, vibe, analog delay, volume, utility, metronome and looper:
// what each one is meant to do, at any sample rate, without a click.
namespace profiler_tests {
namespace {

constexpr double kRate = 48000.0;

std::vector<float> tone(double hz, double seconds, double amplitude, double rate = kRate) {
    std::vector<float> samples((size_t)(rate * seconds));
    for (size_t index = 0; index < samples.size(); ++index) {
        samples[index] = (float)(amplitude * std::sin(juce::MathConstants<double>::twoPi * hz * (double)index / rate));
    }
    return samples;
}

// A chord of harmonics, like a sustained guitar note.
std::vector<float> note(double seconds, double rate = kRate) {
    std::vector<float> samples((size_t)(rate * seconds));
    for (size_t index = 0; index < samples.size(); ++index) {
        double value = 0.0;
        for (int harmonic = 1; harmonic <= 8; ++harmonic) {
            value += std::sin(juce::MathConstants<double>::twoPi * 110.0 * harmonic * (double)index / rate) / harmonic;
        }
        samples[index] = (float)(0.15 * value);
    }
    return samples;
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

// Largest jump between neighbouring samples once the slope of the signal is removed.
double worstStep(const std::vector<float>& samples, size_t from, size_t to) {
    double worst = 0.0;
    for (size_t index = std::max<size_t>(from, 2); index < std::min(to, samples.size()); ++index) {
        const double curvature = samples[index] - 2.0 * samples[index - 1] + samples[index - 2];
        worst = std::max(worst, std::abs(curvature));
    }
    return worst;
}

class FxNewEffectsUnitTests : public juce::UnitTest {
   public:
    FxNewEffectsUnitTests()
        : juce::UnitTest("FxNewEffects", "Profiler") {}

    void runTest() override {
        runCase("tremolo modes keep the level and modulate by the depth", [this] { testTremolo(); });
        runCase("wah sweeps its peak and keeps its level at any sample rate", [this] { testWah(); });
        runCase("vibe notches move with the lamp", [this] { testVibe(); });
        runCase("phaser notches sit around the centre frequency", [this] { testPhaserNotches(); });
        runCase("analog delay echoes on time and darkens with length", [this] { testAnalog(); });
        runCase("volume pedal and utility gains", [this] { testVolumeAndUtility(); });
        runCase("metronome clicks on the tempo with an accent", [this] { testMetronome(); });
        runCase("looper records, plays without a seam, overdubs and undoes", [this] { testLooper(); });
        runCase("layouts with the new blocks survive a save", [this] { testLayout(); });
        runCase("every mode of the new blocks plays clean", [this] { testEveryMode(); });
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

    void testTremolo() {
        for (int mode = 0; mode < 4; ++mode) {
            FxDsp::Tremolo tremolo;
            tremolo.prepare(kRate, 512);
            auto left = note(4.0);
            auto right = left;
            const auto dry = left;
            FxDsp::TremoloSettings settings;
            settings.mode = mode;
            settings.depth = 100.0f;
            settings.rate = 4.0f;
            tremolo.process(0, left.data(), right.data(), (int)left.size(), settings);
            const double change = decibels(0.5 * (rms(left, 48000, left.size()) + rms(right, 48000, right.size()))) - decibels(rms(dry, 48000, dry.size()));
            expect(std::abs(change) < 1.5, "Tremolo mode " + juce::String(mode) + " changes the level by " + juce::String(change, 1) + " dB");
            if (mode == 0 || mode == 2) {
                // Envelope over 10 ms windows: full depth goes close to silence.
                double lowest = 1.0;
                double highest = 0.0;
                for (size_t from = 48000; from + 480 < left.size(); from += 480) {
                    const double level = rms(left, from, from + 480);
                    lowest = std::min(lowest, level);
                    highest = std::max(highest, level);
                }
                expect(decibels(highest) - decibels(lowest) > 20.0, "Full depth should swing more than 20 dB, mode " + juce::String(mode));
            }
            if (mode == 3) {
                // Pan: when the left is loud the right is quiet.
                const double l = rms(left, 48000 + 3000, 48000 + 3000 + 480);
                const double r = rms(right, 48000 + 3000, 48000 + 3000 + 480);
                expect(std::abs(decibels(l) - decibels(r)) > 10.0, "Pan should move the note between the sides.");
            }
        }
    }

    double wahPeakHz(int model, float position, double rate) {
        FxDsp::Wah wah;
        wah.prepare(rate, 512);
        FxDsp::WahSettings settings;
        settings.mode = 0;
        settings.model = model;
        settings.position = position;
        // Response to a sweep of single tones: the loudest one marks the peak.
        double best = 0.0;
        double bestHz = 0.0;
        for (double hz = 200.0; hz < 5000.0; hz *= 1.06) {
            wah.reset();
            auto left = tone(hz, 0.15, 0.05, rate);
            auto right = left;
            wah.process(0, left.data(), right.data(), (int)left.size(), settings);
            const double level = rms(left, left.size() / 2, left.size());
            if (level > best) {
                best = level;
                bestHz = hz;
            }
        }
        return bestHz;
    }

    void testWah() {
        for (int model = 0; model < 3; ++model) {
            const double heel = wahPeakHz(model, 0.0f, kRate);
            const double toe = wahPeakHz(model, 100.0f, kRate);
            expect(heel < 600.0 && toe > 1400.0,
                   "Wah model " + juce::String(model) + " sweeps from " + juce::String(heel, 0) + " to " + juce::String(toe, 0) + " Hz");
        }
        // Same note, same setting, any sample rate.
        double reference = 0.0;
        for (double rate : {48000.0, 44100.0, 96000.0, 192000.0}) {
            FxDsp::Wah wah;
            wah.prepare(rate, 512);
            auto left = note(2.0, rate);
            auto right = left;
            FxDsp::WahSettings settings;
            wah.process(0, left.data(), right.data(), (int)left.size(), settings);
            const double level = decibels(rms(left, left.size() / 2, left.size()));
            if (rate == 48000.0) {
                reference = level;
            }
            expect(std::abs(level - reference) < 1.0, "Wah level at " + juce::String(rate, 0) + " Hz differs by " + juce::String(level - reference, 1) + " dB");
            expect(worstStep(left, (size_t)rate / 2, left.size()) < 0.05, "Envelope wah should sweep without steps.");
        }
    }

    void testVibe() {
        FxDsp::Vibe vibe;
        vibe.prepare(kRate, 512);
        auto left = tone(700.0, 3.0, 0.2);
        auto right = left;
        FxDsp::VibeSettings settings;
        settings.rate = 2.0f;
        settings.intensity = 100.0f;
        vibe.process(0, left.data(), right.data(), (int)left.size(), settings);
        // In chorus mode a notch sweeps through the tone: its level swings.
        double lowest = 1.0;
        double highest = 0.0;
        for (size_t from = 48000; from + 960 < left.size(); from += 960) {
            const double level = rms(left, from, from + 960);
            lowest = std::min(lowest, level);
            highest = std::max(highest, level);
        }
        expect(decibels(highest) - decibels(lowest) > 10.0, "Vibe notch should sweep through 700 Hz: swing " + juce::String(decibels(highest) - decibels(lowest), 1) + " dB, highest " + juce::String(highest, 4) + " first " + juce::String(left[50000], 4));
        expect(worstStep(left, 48000, left.size()) < 0.02, "Vibe should not click.");
    }

    double phaserLevel(double hz) {
        FxDsp::Phaser4 phaser;
        phaser.prepare(kRate, 512);
        auto left = tone(hz, 0.5, 0.1);
        auto right = left;
        FxDsp::Phaser4Settings settings;
        settings.depth = 0.0f;
        settings.rate = 0.1f;
        settings.mix = 100.0f;
        settings.centerHz = 900.0f;
        phaser.process(0, left.data(), right.data(), (int)left.size(), settings);
        return decibels(rms(left, left.size() / 2, left.size()));
    }

    void testPhaserNotches() {
        // Four stages turning at 900 Hz: the sum is back in phase at 900 Hz and
        // cancels about 1.3 octaves below and above.
        const double peak = phaserLevel(900.0);
        const double lowNotch = std::min({phaserLevel(330.0), phaserLevel(370.0), phaserLevel(420.0)});
        expect(peak - lowNotch > 10.0, "Phaser notch below the centre: " + juce::String(peak - lowNotch, 1) + " dB deep");
    }

    void testAnalog() {
        FxDsp::AnalogDelay delay;
        delay.prepare(kRate, 512);
        std::vector<float> left((size_t)kRate, 0.0f);
        left[100] = 1.0f;
        auto right = left;
        FxDsp::AnalogDelaySettings settings;
        settings.timeMs = 250.0f;
        settings.mix = 100.0f;
        settings.modulation = 0.0f;
        settings.feedback = 0.0f;
        delay.process(0, left.data(), right.data(), (int)left.size(), settings);
        size_t loudest = 0;
        for (size_t index = 0; index < left.size(); ++index) {
            if (std::abs(left[index]) > std::abs(left[loudest])) {
                loudest = index;
            }
        }
        const double arrival = (double)((int)loudest - 100) / kRate * 1000.0;
        expect(std::abs(arrival - 250.0) < 2.0, "Echo arrives after " + juce::String(arrival, 1) + " ms");
        expect(FxDsp::AnalogDelay::bandwidthHz(600.0f) < FxDsp::AnalogDelay::bandwidthHz(100.0f), "Longer delays are darker.");

        // Feedback past 100 % blooms but stays bounded.
        FxDsp::AnalogDelay oscillating;
        oscillating.prepare(kRate, 512);
        auto loud = tone(220.0, 6.0, 0.5);
        auto loudRight = loud;
        settings.feedback = 110.0f;
        settings.timeMs = 120.0f;
        oscillating.process(0, loud.data(), loudRight.data(), (int)loud.size(), settings);
        float peak = 0.0f;
        for (auto value : loud) {
            peak = std::max(peak, std::abs(value));
        }
        expect(std::isfinite(peak) && peak < 4.0f, "Self-oscillation stays bounded, peak " + juce::String(peak, 2));
    }

    void testVolumeAndUtility() {
        FxDsp::VolumeSettings volume;
        volume.level = 0.0f;
        expect(FxDsp::VolumePedal::gainFor(volume) == 0.0f, "Heel down is silence.");
        volume.level = 100.0f;
        expect(std::abs(FxDsp::VolumePedal::gainFor(volume) - 1.0f) < 1.0e-6f, "Toe down is unity.");
        volume.level = 50.0f;
        const double half = decibels(FxDsp::VolumePedal::gainFor(volume));
        expect(half < -12.0 && half > -22.0, "Half travel on the audio taper: " + juce::String(half, 1) + " dB");
        volume.minimum = 50.0f;
        volume.level = 0.0f;
        expect(FxDsp::VolumePedal::gainFor(volume) > 0.1f, "Minimum keeps some signal at the heel.");

        FxDsp::Utility utility;
        utility.prepare(kRate, 512);
        std::vector<float> left(4800, 0.5f);
        auto right = left;
        FxDsp::UtilitySettings settings;
        settings.pan = -100.0f;
        settings.gainDb = -6.0f;
        utility.process(0, left.data(), right.data(), (int)left.size(), settings);
        expect(std::abs(right.back()) < 1.0e-4f, "Hard left leaves the right silent.");
        expect(std::abs(left.back() - 0.5f * std::sqrt(2.0f) * juce::Decibels::decibelsToGain(-6.0f)) < 1.0e-3f, "Constant power pan with 0 dB centre.");
        std::vector<float> l2{0.5f, 0.5f};
        std::vector<float> r2{0.1f, 0.1f};
        FxDsp::Utility mono;
        mono.prepare(kRate, 512);
        FxDsp::UtilitySettings monoSettings;
        monoSettings.mono = true;
        mono.process(0, l2.data(), r2.data(), 2, monoSettings);
        expect(std::abs(l2[1] - r2[1]) < 1.0e-6f, "Mono sums both sides.");
    }

    void testMetronome() {
        FxDsp::Metronome metronome;
        metronome.prepare(kRate, 512);
        std::vector<float> left((size_t)(kRate * 2.1), 0.0f);
        auto right = left;
        FxDsp::MetronomeSettings settings;
        settings.bpm = 120.0;
        settings.beatsPerBar = 4;
        settings.levelDb = -6.0f;
        for (int offset = 0; offset < (int)left.size(); offset += 256) {
            metronome.process(left.data() + offset, right.data() + offset, std::min(256, (int)left.size() - offset), settings);
        }
        // Onsets: the first loud sample after silence.
        std::vector<int> onsets;
        for (int index = 1; index < (int)left.size(); ++index) {
            if (std::abs(left[(size_t)index]) > 0.01f && (onsets.empty() || index - onsets.back() > 4000)) {
                onsets.push_back(index);
            }
        }
        expect(onsets.size() == 5, "Five clicks in 2.1 s at 120 BPM, heard " + juce::String((int)onsets.size()));
        for (size_t index = 1; index < onsets.size(); ++index) {
            expect(std::abs(onsets[index] - onsets[index - 1] - 24000) <= 2, "Beats are 500 ms apart.");
        }
        if (onsets.size() >= 2) {
            const double accent = rms(left, (size_t)onsets[0], (size_t)onsets[0] + 400);
            const double plain = rms(left, (size_t)onsets[1], (size_t)onsets[1] + 400);
            expect(decibels(accent) - decibels(plain) > 2.0, "The first beat of the bar is accented.");
        }
    }

    void testLooper() {
        FxDsp::Looper looper;
        looper.setWanted(true);
        looper.prepare(kRate, 512);
        FxDsp::LooperSettings settings;
        // A held note whose period does not divide the loop: the seam must still be smooth.
        const auto held = tone(261.63, 1.5, 0.3);
        const std::vector<float> before(held.begin(), held.begin() + (long)(kRate * 0.5));
        const std::vector<float> phrase(held.begin() + (long)(kRate * 0.5), held.end());
        auto silence = std::vector<float>((size_t)(kRate * 3.0), 0.0f);
        std::vector<float> outLeft;
        auto run = [&](std::vector<float> input) {
            auto right = input;
            for (int offset = 0; offset < (int)input.size(); offset += 256) {
                looper.process(input.data() + offset, right.data() + offset, std::min(256, (int)input.size() - offset), settings);
            }
            outLeft.insert(outLeft.end(), input.begin(), input.end());
            return input;
        };
        run(before);
        looper.command(FxDsp::LooperCommand::RecordPlayDub);
        run(phrase);
        looper.command(FxDsp::LooperCommand::RecordPlayDub);
        const auto played = run(silence);
        FxDsp::LooperSnapshot snapshot;
        looper.snapshot(snapshot);
        expect(snapshot.state == FxDsp::LooperState::Playing, "After the second press the loop plays.");
        expect(std::abs(snapshot.lengthSeconds - 1.0f) < 0.01f, "Loop length " + juce::String(snapshot.lengthSeconds, 3) + " s");
        expect(rms(played, 0, played.size()) > 0.15, "The loop plays the phrase back.");
        // The tone curvature is about 0.3 * (2 pi f / fs)^2; a seam would be far above.
        const double smooth = 0.3 * std::pow(juce::MathConstants<double>::twoPi * 261.63 / kRate, 2.0);
        expect(worstStep(played, 2, played.size()) < smooth * 4.0, "No click at the loop seam: " + juce::String(worstStep(played, 2, played.size()), 5));

        // Overdub a fifth, then undo it.
        looper.command(FxDsp::LooperCommand::RecordPlayDub);
        run(tone(392.0, 1.0, 0.3));
        looper.command(FxDsp::LooperCommand::RecordPlayDub);
        const auto layered = run(std::vector<float>((size_t)kRate, 0.0f));
        expect(rms(layered, 0, layered.size()) > rms(played, 0, (size_t)kRate) * 1.2, "Overdub adds the second note.");
        looper.snapshot(snapshot);
        expect(snapshot.canUndo, "An overdub can be undone.");
        looper.command(FxDsp::LooperCommand::Undo);
        run(std::vector<float>((size_t)(kRate * 0.1), 0.0f));
        const auto undone = run(std::vector<float>((size_t)kRate, 0.0f));
        expect(std::abs(decibels(rms(undone, 0, undone.size())) - decibels(rms(played, 0, (size_t)kRate))) < 0.5, "Undo returns to the first take.");

        // Reverse, then clear.
        settings.reverse = true;
        const auto backwards = run(std::vector<float>((size_t)kRate, 0.0f));
        expect(rms(backwards, 0, backwards.size()) > 0.15, "Reverse still plays the loop.");
        settings.reverse = false;
        looper.command(FxDsp::LooperCommand::Clear);
        run(std::vector<float>((size_t)(kRate * 0.1), 0.0f));
        const auto cleared = run(std::vector<float>((size_t)kRate, 0.0f));
        looper.snapshot(snapshot);
        expect(snapshot.state == FxDsp::LooperState::Empty && rms(cleared, 0, cleared.size()) < 1.0e-6, "Clear empties the looper.");
        for (auto value : outLeft) {
            if (!std::isfinite(value)) {
                expect(false, "Looper output must stay finite.");
                break;
            }
        }
    }

    static bool clean(const std::vector<float>& samples) {
        for (auto value : samples) {
            if (!std::isfinite(value) || std::abs(value) > 4.0f) {
                return false;
            }
        }
        return true;
    }

    void testEveryMode() {
        // Wah: auto and envelope sweeps, every model, a pedal sweep.
        for (int model = 0; model < 3; ++model) {
            for (int mode = 0; mode < 3; ++mode) {
                FxDsp::Wah wah;
                wah.prepare(kRate, 512);
                auto left = note(1.0);
                auto right = left;
                FxDsp::WahSettings settings;
                settings.mode = mode;
                settings.model = model;
                settings.resonance = 100.0f;
                wah.process(0, left.data(), right.data(), (int)left.size(), settings);
                expect(clean(left) && wah.position(0) >= 0.0f && wah.position(0) <= 1.0f, "Wah model " + juce::String(model) + " mode " + juce::String(mode));
            }
        }
        // Vibe: vibrato and synced.
        {
            FxDsp::Vibe vibe;
            vibe.prepare(kRate, 512);
            auto left = note(1.0);
            auto right = left;
            FxDsp::VibeSettings settings;
            settings.mode = 1;
            settings.sync = true;
            settings.bpm = 140.0;
            vibe.process(0, left.data(), right.data(), (int)left.size(), settings);
            expect(clean(left), "Vibe vibrato, synced.");
            vibe.reset();
        }
        // Tremolo synced, every note value.
        for (int division = 0; division < 7; ++division) {
            FxDsp::Tremolo tremolo;
            tremolo.prepare(kRate, 512);
            FxDsp::TremoloSettings settings;
            settings.sync = true;
            settings.division = division;
            settings.bpm = 100.0;
            const float expected = (float)(100.0 / 60.0) / FxDsp::noteBeats(division);
            expect(std::abs(tremolo.rateHz(settings) - juce::jlimit(0.1f, 20.0f, expected)) < 1.0e-3f, "Tremolo follows the tempo.");
        }
        // Analog delay synced: dotted eighths at 120 BPM are 375 ms; long notes are halved into range.
        {
            FxDsp::AnalogDelaySettings settings;
            settings.sync = true;
            settings.division = 6;
            settings.bpm = 120.0;
            expect(std::abs(FxDsp::AnalogDelay::effectiveTimeMs(settings) - 375.0f) < 0.01f, "Dotted eighth at 120 BPM.");
            settings.division = 0;
            settings.bpm = 60.0;
            expect(FxDsp::AnalogDelay::effectiveTimeMs(settings) <= 600.0f, "Half notes at 60 BPM fold into the BBD range.");
        }
        // Utility: polarity and width.
        {
            FxDsp::Utility utility;
            utility.prepare(kRate, 512);
            std::vector<float> left(2048, 0.5f);
            std::vector<float> right(2048, 0.5f);
            FxDsp::UtilitySettings settings;
            settings.invert = 3;
            settings.width = 200.0f;
            utility.process(0, left.data(), right.data(), (int)left.size(), settings);
            expect(left.back() < 0.0f && right.back() < 0.0f, "Both sides inverted.");
            utility.reset();
        }
        // Metronome: every sound, odd bars, without an accent, following the host.
        for (int sound = 0; sound < 3; ++sound) {
            FxDsp::Metronome metronome;
            metronome.prepare(kRate, 512);
            std::vector<float> left((size_t)kRate, 0.0f);
            auto right = left;
            FxDsp::MetronomeSettings settings;
            settings.sound = sound;
            settings.beatsPerBar = 3;
            settings.accent = sound != 1;
            settings.bpm = 180.0;
            settings.hostBeatValid = sound == 2;
            settings.hostBeat = 7.0;
            metronome.process(left.data(), right.data(), (int)left.size(), settings);
            float peak = 0.0f;
            for (auto value : left) {
                peak = std::max(peak, std::abs(value));
            }
            expect(clean(left) && peak > 0.01f, "Metronome sound " + juce::String(sound) + " is heard.");
            expect(metronome.beat() >= 0 && metronome.beat() < 3 && metronome.beatPhase() >= 0.0f, "Beat and phase for the display.");
        }
        // Looper at half speed, stopped and played again, and cleared while recording.
        {
            FxDsp::Looper looper;
            looper.setWanted(true);
            looper.prepare(kRate, 512);
            FxDsp::LooperSettings settings;
            auto run = [&](float level, double seconds) {
                std::vector<float> left((size_t)(kRate * seconds), level);
                auto right = left;
                for (int offset = 0; offset < (int)left.size(); offset += 512) {
                    looper.process(left.data() + offset, right.data() + offset, std::min(512, (int)left.size() - offset), settings);
                }
                return left;
            };
            looper.commandNow(FxDsp::LooperCommand::RecordPlayDub);
            looper.commandNow(FxDsp::LooperCommand::Clear);
            FxDsp::LooperSnapshot snapshot;
            looper.snapshot(snapshot);
            expect(snapshot.state == FxDsp::LooperState::Empty, "Clear while recording drops the take.");
            looper.command(FxDsp::LooperCommand::RecordPlayDub);
            run(0.2f, 0.5);
            looper.command(FxDsp::LooperCommand::Play);
            run(0.0f, 0.1);
            settings.half = true;
            looper.command(FxDsp::LooperCommand::RecordPlayDub);
            run(0.1f, 0.5);
            looper.command(FxDsp::LooperCommand::RecordPlayDub);
            const auto played = run(0.0f, 0.5);
            expect(clean(played), "Half speed overdub stays clean.");
            looper.command(FxDsp::LooperCommand::Stop);
            run(0.0f, 0.05);
            looper.snapshot(snapshot);
            expect(snapshot.state == FxDsp::LooperState::Stopped, "Stop.");
            looper.command(FxDsp::LooperCommand::Undo);
            looper.command(FxDsp::LooperCommand::Play);
            run(0.0f, 0.2);
            looper.snapshot(snapshot);
            expect(snapshot.state == FxDsp::LooperState::Playing && snapshot.maxSeconds > 50.0f, "Play again after a stop.");
            looper.reset();
            looper.snapshot(snapshot);
            expect(snapshot.state == FxDsp::LooperState::Empty, "Reset empties the looper.");
            // A press too short to be a loop is dropped.
            looper.command(FxDsp::LooperCommand::RecordPlayDub);
            run(0.1f, 0.01);
            looper.command(FxDsp::LooperCommand::Stop);
            run(0.0f, 0.01);
            looper.snapshot(snapshot);
            expect(snapshot.state == FxDsp::LooperState::Empty, "A ten millisecond loop is not kept.");
        }
        // Volume pedal on the linear taper glides to its level.
        {
            FxDsp::VolumePedal volume;
            volume.prepare(kRate, 512);
            std::vector<float> left(4800, 1.0f);
            auto right = left;
            FxDsp::VolumeSettings settings;
            settings.taper = 1;
            settings.level = 50.0f;
            volume.process(0, left.data(), right.data(), (int)left.size(), settings);
            expect(std::abs(left.back() - 0.5f) < 1.0e-3f, "Linear taper: half travel is half the level.");
        }
    }

    void testLayout() {
        SignalChain::Layout layout;
        layout.clearAll();
        layout.place(SignalChain::Stage::Wah, 1);
        layout.place(SignalChain::Stage::Amp, 2);
        layout.place(SignalChain::Stage::Looper, 14);
        layout.place(SignalChain::Stage::Tremolo, 9);
        const auto restored = SignalChain::Layout::fromPacked(layout.packed(), layout.packedExtra());
        expect(restored.atSlot(1) == SignalChain::Stage::Wah && restored.atSlot(14) == SignalChain::Stage::Looper &&
                   restored.atSlot(9) == SignalChain::Stage::Tremolo,
               "Stages above 31 keep their slots.");
        expect((layout.packed() >> 60) == 2, "Layouts with the new blocks are written as version 2.");
        SignalChain::Layout classic;
        expect((classic.packed() >> 60) == 1 && classic.packedExtra() == 0, "Older layouts keep the version 1 format.");

        SignalChain::ParallelRoute route;
        route.splitAfter = 0;
        route.mergeAfter = 3;
        route.placePathB(SignalChain::Stage::Vibe, 0);
        route.placePathB(SignalChain::Stage::DelayAnalog, 1);
        const auto back = SignalChain::ParallelRoute::fromPacked(route.packedHeader(), route.packedPathB());
        expect(back.pathBAt(0) == SignalChain::Stage::Vibe && back.pathBAt(1) == SignalChain::Stage::DelayAnalog, "Path B keeps the new blocks.");
    }
};

FxNewEffectsUnitTests fxNewEffectsUnitTests;
}  // namespace
}  // namespace profiler_tests
