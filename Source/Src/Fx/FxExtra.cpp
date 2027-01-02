#include "Fx/FxExtra.h"

#include <algorithm>
#include <cmath>

namespace FxDsp {
namespace {
constexpr float kTwoPi = juce::MathConstants<float>::twoPi;
constexpr float kHalfPi = juce::MathConstants<float>::halfPi;

// Level trims, measured so switching the effect on keeps the level of a played note.
constexpr float kWahTrim = 0.62f;
constexpr float kVibeChorusTrim = 1.5f;
constexpr float kAnalogWetTrim = 1.0f;

int voiceIndex(int voice) noexcept {
    return voice >= 0 && voice < kVoices ? voice : -1;
}

float onePoleCoef(float seconds, double sampleRate) noexcept {
    return 1.0f - std::exp(-1.0f / (juce::jmax(1.0e-5f, seconds) * (float)sampleRate));
}

double advance(double phase, double step) noexcept {
    phase += step;
    return phase - std::floor(phase);
}

// Sine pushed towards a square: shape 0 is a sine, 100 almost a square with soft edges.
// tanh(h x) / tanh(h) tends to x as h shrinks, so the shape moves without a jump.
float shapedSine(double phase, float hardness, float norm) noexcept {
    return std::tanh(hardness * std::sin(kTwoPi * (float)phase)) * norm;
}
}  // namespace

float noteBeats(int division) noexcept {
    static constexpr float beats[] = {2.0f, 1.0f, 0.5f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f, 0.75f};
    return beats[juce::jlimit(0, 6, division)];
}

void SweepFilter::set(float hz, float q, double sampleRate) noexcept {
    const float clamped = juce::jlimit(10.0f, (float)(sampleRate * 0.45), hz);
    g = std::tan(juce::MathConstants<float>::pi * clamped / (float)sampleRate);
    k = 1.0f / juce::jlimit(0.1f, 40.0f, q);
    a1 = 1.0f / (1.0f + g * (g + k));
    a2 = g * a1;
    a3 = g * a2;
}

void SweepFilter::tick(float x) noexcept {
    const float v3 = x - ic2;
    const float v1 = a1 * ic1 + a2 * v3;
    const float v2 = ic2 + a2 * ic1 + a3 * v3;
    ic1 = 2.0f * v1 - ic1;
    ic2 = 2.0f * v2 - ic2;
    low = v2;
    band = v1;
    high = x - k * v1 - v2;
}

//==============================================================================
void Tremolo::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    reset();
}

void Tremolo::reset() {
    for (auto& voice : voices) {
        voice.phase = 0.0;
        voice.ldr = 0.0f;
        voice.splitHz = 0.0f;
        for (auto& filter : voice.split) {
            filter.clear();
        }
    }
}

float Tremolo::rateHz(const TremoloSettings& settings) const noexcept {
    if (settings.sync) {
        return juce::jlimit(0.1f, 20.0f, (float)(juce::jmax(20.0, settings.bpm) / 60.0) / noteBeats(settings.division));
    }
    return juce::jlimit(0.1f, 20.0f, settings.rate);
}

void Tremolo::process(int voiceNumber, float* left, float* right, int numSamples, const TremoloSettings& settings) {
    const int index = voiceIndex(voiceNumber);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const double step = rateHz(settings) / sampleRate;
    const float depth = juce::jlimit(0.0f, 1.0f, settings.depth * 0.01f);
    const float hardness = 0.05f + juce::jlimit(0.0f, 100.0f, settings.shape) * 0.09f;
    const float norm = 1.0f / std::tanh(hardness);
    // Keeps the average loudness of a held note where it was without the tremolo.
    // The lamp spends longer dark than lit (mean 0.6), so the opto mode needs more.
    const float mean = settings.mode == 2 ? 0.6f : 0.5f;
    const float spread = settings.mode == 2 ? 0.1f : 0.125f;
    const float level = 1.0f / std::sqrt(juce::square(1.0f - mean * depth) + depth * depth * spread);
    const int mode = juce::jlimit(0, 3, settings.mode);
    if (mode == 1 && voice.splitHz <= 0.0f) {
        voice.splitHz = 650.0f;
        for (auto& filter : voice.split) {
            filter.setLowpass(sampleRate, voice.splitHz, 0.6f);
        }
    }
    // A lamp on a light-dependent resistor: it darkens fast and recovers slowly.
    const float ldrOn = onePoleCoef(0.004f, sampleRate);
    const float ldrOff = onePoleCoef(0.045f, sampleRate);
    for (int sample = 0; sample < numSamples; ++sample) {
        voice.phase = advance(voice.phase, step);
        const float wave = shapedSine(voice.phase, hardness, norm);
        const float u = 0.5f + 0.5f * wave;
        switch (mode) {
            case 1: {
                // Harmonic: lows and highs swing in opposite directions, like the brown amps.
                const float lowGain = (1.0f - depth * u) * level;
                const float highGain = (1.0f - depth * (1.0f - u)) * level;
                const float lowLeft = voice.split[0].process(left[sample]);
                const float lowRight = voice.split[1].process(right[sample]);
                left[sample] = safeSample(lowLeft * lowGain + (left[sample] - lowLeft) * highGain);
                right[sample] = safeSample(lowRight * lowGain + (right[sample] - lowRight) * highGain);
                break;
            }
            case 2: {
                voice.ldr += (u > voice.ldr ? ldrOn : ldrOff) * (u - voice.ldr);
                const float gain = (1.0f - depth * voice.ldr) * level;
                left[sample] = safeSample(left[sample] * gain);
                right[sample] = safeSample(right[sample] * gain);
                break;
            }
            case 3: {
                const float angle = kHalfPi * 0.5f + (u - 0.5f) * depth * kHalfPi;
                const float mid = 0.5f * (left[sample] + right[sample]);
                const float side = 0.5f * (left[sample] - right[sample]);
                left[sample] = safeSample((mid + side) * juce::MathConstants<float>::sqrt2 * std::cos(angle));
                right[sample] = safeSample((mid - side) * juce::MathConstants<float>::sqrt2 * std::sin(angle));
                break;
            }
            default: {
                const float gain = (1.0f - depth * u) * level;
                left[sample] = safeSample(left[sample] * gain);
                right[sample] = safeSample(right[sample] * gain);
                break;
            }
        }
    }
}

//==============================================================================
namespace {
struct WahModel {
    float lowHz;
    float highHz;
    float q;
    float drive;
};
constexpr WahModel kWahModels[] = {
    {380.0f, 2300.0f, 5.0f, 0.0f},   // Classic: the American pedal
    {450.0f, 1650.0f, 6.5f, 1.0f},   // Vintage: narrower, vocal, a little hairy
    {260.0f, 3300.0f, 3.6f, 0.0f}};  // Wide: long sweep for funk and bass
}  // namespace

void Wah::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    for (auto& voice : voices) {
        for (auto& filter : voice.inputHp) {
            filter.setHighpass(sampleRate, 70.0f, 0.707f);
        }
    }
    reset();
}

void Wah::reset() {
    for (auto& voice : voices) {
        for (auto& filter : voice.filter) {
            filter.clear();
        }
        for (auto& filter : voice.inputHp) {
            filter.clear();
        }
        voice.phase = 0.0;
        voice.envelope = 0.0f;
        voice.sweep = 0.5f;
        voice.shown.store(0.5f, std::memory_order_relaxed);
    }
}

float Wah::position(int voiceNumber) const noexcept {
    const int index = voiceIndex(voiceNumber);
    return index < 0 ? 0.5f : voices[(size_t)index].shown.load(std::memory_order_relaxed);
}

void Wah::process(int voiceNumber, float* left, float* right, int numSamples, const WahSettings& settings) {
    const int index = voiceIndex(voiceNumber);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const auto& model = kWahModels[juce::jlimit(0, 2, settings.model)];
    const float q = juce::jlimit(1.2f, 14.0f, model.q * std::exp2((juce::jlimit(0.0f, 100.0f, settings.resonance) - 50.0f) / 50.0f));
    const float span = std::log2(model.highHz / model.lowHz);
    const int mode = juce::jlimit(0, 2, settings.mode);
    const double step = juce::jlimit(0.05f, 10.0f, settings.rate) / sampleRate;
    const float sweepCoef = onePoleCoef(0.006f, sampleRate);
    const float attack = onePoleCoef(0.003f, sampleRate);
    const float release = onePoleCoef(0.12f, sampleRate);
    // Sensitivity sets how quiet a note still opens the filter: -18 dB at 0, -58 dB at 100.
    const float floorDb = -18.0f - 0.4f * juce::jlimit(0.0f, 100.0f, settings.sensitivity);
    const float pedal = juce::jlimit(0.0f, 1.0f, settings.position * 0.01f);
    // A resonant low-pass sounds louder as Q rises; keep the level of a note even.
    const float trim = kWahTrim * std::sqrt(5.0f / q);
    for (int sample = 0; sample < numSamples; ++sample) {
        float target = pedal;
        if (mode == 1) {
            voice.phase = advance(voice.phase, step);
            target = 0.05f + 0.9f * (0.5f - 0.5f * std::cos(kTwoPi * (float)voice.phase));
        } else if (mode == 2) {
            const float level = 0.5f * (std::abs(left[sample]) + std::abs(right[sample]));
            voice.envelope += (level > voice.envelope ? attack : release) * (level - voice.envelope);
            const float db = 20.0f * std::log10(voice.envelope + 1.0e-6f);
            target = std::sqrt(juce::jlimit(0.0f, 1.0f, (db - floorDb) / 30.0f));
        }
        voice.sweep += sweepCoef * (target - voice.sweep);
        const float hz = model.lowHz * std::exp2(span * voice.sweep);
        voice.filter[0].set(hz, q, sampleRate);
        voice.filter[1].g = voice.filter[0].g;
        voice.filter[1].k = voice.filter[0].k;
        voice.filter[1].a1 = voice.filter[0].a1;
        voice.filter[1].a2 = voice.filter[0].a2;
        voice.filter[1].a3 = voice.filter[0].a3;
        float* channels[2] = {left, right};
        for (int channel = 0; channel < 2; ++channel) {
            float x = voice.inputHp[channel].process(channels[channel][sample]);
            if (model.drive > 0.0f) {
                x = std::tanh(1.8f * x) / 1.8f;
            }
            auto& filter = voice.filter[channel];
            filter.tick(x);
            // Mostly the resonant low-pass of the inductor circuit, with a touch of band-pass bite.
            channels[channel][sample] = safeSample((filter.low + 0.35f * filter.band * filter.k * q) * trim);
        }
    }
    voice.shown.store(voice.sweep, std::memory_order_relaxed);
}

//==============================================================================
namespace {
// Four phase stages spread like the original's capacitors (15 nF, 220 nF, 470 pF,
// 4.7 nF behind the same cells): the lowest one is a near-constant inversion, the
// others sweep the main notch from about 600 Hz to 4 kHz.
constexpr float kVibeStageHz[4] = {9.0f, 130.0f, 410.0f, 4100.0f};
}  // namespace

void Vibe::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    for (auto& voice : voices) {
        for (int channel = 0; channel < 2; ++channel) {
            voice.lowCut[channel].setHighpass(sampleRate, 45.0f, 0.707f);
            voice.highCut[channel].setLowpass(sampleRate, 9000.0f, 0.707f);
        }
    }
    reset();
}

void Vibe::reset() {
    for (auto& voice : voices) {
        for (auto& channel : voice.stages) {
            for (auto& stage : channel) {
                stage.clear();
            }
        }
        for (int channel = 0; channel < 2; ++channel) {
            voice.lowCut[channel].clear();
            voice.highCut[channel].clear();
        }
        voice.phase = 0.0;
        voice.lamp = 0.0f;
    }
}

void Vibe::process(int voiceNumber, float* left, float* right, int numSamples, const VibeSettings& settings) {
    const int index = voiceIndex(voiceNumber);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    float rate = juce::jlimit(0.2f, 12.0f, settings.rate);
    if (settings.sync) {
        rate = juce::jlimit(0.2f, 12.0f, (float)(juce::jmax(20.0, settings.bpm) / 60.0) / noteBeats(settings.division));
    }
    const double step = rate / sampleRate;
    const float span = 0.6f + 2.2f * juce::jlimit(0.0f, 100.0f, settings.intensity) * 0.01f;
    const bool chorus = settings.mode == 0;
    // The bulb heats faster than it cools: the sweep lingers at the bottom, the throb.
    const float heat = onePoleCoef(0.006f, sampleRate);
    const float cool = onePoleCoef(0.022f, sampleRate);
    const float nyquistGuard = (float)(sampleRate * 0.45);
    for (int sample = 0; sample < numSamples; ++sample) {
        voice.phase = advance(voice.phase, step);
        const float drive = juce::jmax(0.0f, 0.5f + 0.5f * std::sin(kTwoPi * (float)voice.phase));
        const float target = std::pow(drive, 1.8f);
        voice.lamp += (target > voice.lamp ? heat : cool) * (target - voice.lamp);
        const float multiplier = std::exp2(span * (voice.lamp - 0.5f));
        float wet[2] = {voice.lowCut[0].process(left[sample]), voice.lowCut[1].process(right[sample])};
        for (int stage = 0; stage < 4; ++stage) {
            auto& first = voice.stages[0][stage];
            first.setFrequency(juce::jmin(nyquistGuard, kVibeStageHz[stage] * multiplier), sampleRate);
            voice.stages[1][stage].coefficient = first.coefficient;
            wet[0] = first.process(wet[0]);
            wet[1] = voice.stages[1][stage].process(wet[1]);
        }
        wet[0] = voice.highCut[0].process(wet[0]);
        wet[1] = voice.highCut[1].process(wet[1]);
        if (chorus) {
            left[sample] = safeSample(0.5f * (left[sample] + wet[0]) * kVibeChorusTrim);
            right[sample] = safeSample(0.5f * (right[sample] + wet[1]) * kVibeChorusTrim);
        } else {
            left[sample] = safeSample(wet[0]);
            right[sample] = safeSample(wet[1]);
        }
    }
}

//==============================================================================
float AnalogDelay::effectiveTimeMs(const AnalogDelaySettings& settings) noexcept {
    if (settings.sync) {
        float ms = (float)(60000.0 * noteBeats(settings.division) / juce::jmax(20.0, settings.bpm));
        while (ms > 600.0f) {
            ms *= 0.5f;
        }
        return juce::jlimit(20.0f, 600.0f, ms);
    }
    return juce::jlimit(20.0f, 600.0f, settings.timeMs);
}

float AnalogDelay::bandwidthHz(float timeMs) noexcept {
    // 4096 buckets: the clock slows as the delay grows, and the filters follow it.
    const float clock = 4096.0f / (2.0f * juce::jmax(0.001f, timeMs * 0.001f));
    return juce::jlimit(1300.0f, 9500.0f, 0.5f * clock);
}

void AnalogDelay::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int capacity = (int)std::ceil(0.7 * sampleRate) + 16;
    for (auto& voice : voices) {
        for (int channel = 0; channel < 2; ++channel) {
            voice.line[channel].prepare(capacity);
            voice.highpass[channel].setHighpass(sampleRate, 55.0f, 0.707f);
        }
    }
    reset();
}

void AnalogDelay::reset() {
    for (auto& voice : voices) {
        for (int channel = 0; channel < 2; ++channel) {
            voice.line[channel].clear();
            voice.lowpass[channel][0].clear();
            voice.lowpass[channel][1].clear();
            voice.highpass[channel].clear();
        }
        voice.time = -1.0f;
        voice.bandwidth = 0.0f;
        voice.phase[0] = 0.0;
        voice.phase[1] = 0.37;
        voice.drift[0] = 0.0;
        voice.drift[1] = 0.61;
    }
}

void AnalogDelay::process(int voiceNumber, float* left, float* right, int numSamples, const AnalogDelaySettings& settings) {
    const int index = voiceIndex(voiceNumber);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float target = millisToSamples(effectiveTimeMs(settings), sampleRate);
    if (voice.time < 0.0f) {
        voice.time = target;
    }
    // Turning the time knob bends the repeats, like a real bucket brigade.
    const float timeCoef = onePoleCoef(0.12f, sampleRate);
    const float feedback = juce::jlimit(0.0f, 1.1f, settings.feedback * 0.01f);
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);
    dryGain *= settings.dryScale;
    wetGain *= kAnalogWetTrim;
    const float modDepth = juce::jlimit(0.0f, 100.0f, settings.modulation) * 0.01f * 0.0022f * (float)sampleRate;
    const double slow = 0.6 / sampleRate;
    const double slower = 0.17 / sampleRate;
    float* channels[2] = {left, right};
    for (int sample = 0; sample < numSamples; ++sample) {
        voice.time += timeCoef * (target - voice.time);
        if ((sample & 31) == 0) {
            const float bandwidth = bandwidthHz(1000.0f * voice.time / (float)sampleRate);
            if (std::abs(bandwidth - voice.bandwidth) > voice.bandwidth * 0.01f) {
                voice.bandwidth = bandwidth;
                for (int channel = 0; channel < 2; ++channel) {
                    voice.lowpass[channel][0].setLowpass(sampleRate, bandwidth, 0.54f);
                    voice.lowpass[channel][1].setLowpass(sampleRate, bandwidth, 1.31f);
                }
            }
        }
        for (int channel = 0; channel < 2; ++channel) {
            voice.phase[channel] = advance(voice.phase[channel], slow);
            voice.drift[channel] = advance(voice.drift[channel], slower);
            const float wobble = 0.75f * std::sin(kTwoPi * (float)voice.phase[channel]) +
                                 0.25f * std::sin(kTwoPi * (float)voice.drift[channel]);
            auto& line = voice.line[channel];
            const float delayed = line.read(voice.time + modDepth * (1.0f + wobble));
            const float input = channels[channel][sample];
            // The loop saturates gently, so feedback past 100 % blooms instead of exploding.
            float loop = input + std::tanh(delayed) * feedback;
            loop = voice.lowpass[channel][1].process(voice.lowpass[channel][0].process(loop));
            loop = voice.highpass[channel].process(loop);
            line.push(safeSample(loop));
            channels[channel][sample] = safeSample(input * dryGain + delayed * wetGain);
        }
    }
}

//==============================================================================
void VolumePedal::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    smoothing = onePoleCoef(0.008f, sampleRate);
    reset();
}

void VolumePedal::reset() {
    primed.fill(false);
    gains.fill(1.0f);
}

float VolumePedal::gainFor(const VolumeSettings& settings) noexcept {
    const float minimum = juce::jlimit(0.0f, 1.0f, settings.minimum * 0.01f);
    const float travel = minimum + (1.0f - minimum) * juce::jlimit(0.0f, 1.0f, settings.level * 0.01f);
    // Audio taper: half travel is about -17 dB, as a pot in a volume pedal.
    return settings.taper == 1 ? travel : std::pow(travel, 2.8f);
}

void VolumePedal::process(int voiceNumber, float* left, float* right, int numSamples, const VolumeSettings& settings) {
    const int index = voiceIndex(voiceNumber);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    const float target = gainFor(settings);
    float& gain = gains[(size_t)index];
    if (!primed[(size_t)index]) {
        gain = target;
        primed[(size_t)index] = true;
    }
    for (int sample = 0; sample < numSamples; ++sample) {
        gain += smoothing * (target - gain);
        left[sample] *= gain;
        right[sample] *= gain;
    }
}

//==============================================================================
void Utility::prepare(double sampleRate, int) {
    smoothing = onePoleCoef(0.005f, juce::jmax(8000.0, sampleRate));
    reset();
}

void Utility::reset() {
    for (auto& voice : voices) {
        voice.primed = false;
    }
}

void Utility::process(int voiceNumber, float* left, float* right, int numSamples, const UtilitySettings& settings) noexcept {
    const int index = voiceIndex(voiceNumber);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float gain = juce::Decibels::decibelsToGain(juce::jlimit(-60.0f, 24.0f, settings.gainDb), -60.0f);
    const float width = settings.mono ? 0.0f : juce::jlimit(0.0f, 2.0f, settings.width * 0.01f);
    const float signLeft = settings.invert == 1 || settings.invert == 3 ? -1.0f : 1.0f;
    const float signRight = settings.invert == 2 || settings.invert == 3 ? -1.0f : 1.0f;
    // Constant power, 0 dB in the centre.
    const float angle = (juce::jlimit(-100.0f, 100.0f, settings.pan) * 0.01f + 1.0f) * kHalfPi * 0.5f;
    const float targetLeft = gain * juce::MathConstants<float>::sqrt2 * std::cos(angle);
    const float targetRight = gain * juce::MathConstants<float>::sqrt2 * std::sin(angle);
    if (!voice.primed) {
        voice.left = targetLeft;
        voice.right = targetRight;
        voice.width = width;
        voice.primed = true;
    }
    // Gains slide sample by sample: a gain knob swept over 48 dB stays silent.
    for (int sample = 0; sample < numSamples; ++sample) {
        voice.left += smoothing * (targetLeft - voice.left);
        voice.right += smoothing * (targetRight - voice.right);
        voice.width += smoothing * (width - voice.width);
        const float l = left[sample] * signLeft;
        const float r = right[sample] * signRight;
        const float mid = 0.5f * (l + r);
        const float side = 0.5f * (l - r) * voice.width;
        left[sample] = safeSample((mid + side) * voice.left);
        right[sample] = safeSample((mid - side) * voice.right);
    }
}

//==============================================================================
void Metronome::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    reset();
}

void Metronome::reset() {
    position = -1.0;
    lastBeat = -1;
    envelope = 0.0f;
    body.clear();
    shownBeat.store(0, std::memory_order_relaxed);
    shownPhase.store(0.0f, std::memory_order_relaxed);
}

void Metronome::trigger(bool accent, int sound) {
    const float pitch = accent ? 1.5f : 1.0f;
    clickGain = accent ? 1.6f : 1.0f;
    envelope = 1.0f;
    oscPhase = 0.0f;
    oscPhase2 = 0.0f;
    switch (sound) {
        case 1:  // Beep
            oscStep = 1000.0f * pitch / (float)sampleRate;
            oscStep2 = 2000.0f * pitch / (float)sampleRate;
            noiseMix = 0.0f;
            bodyMix = 0.0f;
            decay = std::exp(-1.0f / (0.035f * (float)sampleRate));
            break;
        case 2:  // Wood block
            oscStep = 0.0f;
            oscStep2 = 0.0f;
            noiseMix = 0.0f;
            bodyMix = 1.0f;
            body.set(1150.0f * pitch, 14.0f, sampleRate);
            body.tick(6.0f);
            decay = std::exp(-1.0f / (0.004f * (float)sampleRate));
            break;
        default:  // Click
            oscStep = 1800.0f * pitch / (float)sampleRate;
            oscStep2 = 3700.0f * pitch / (float)sampleRate;
            noiseMix = 0.45f;
            bodyMix = 0.0f;
            body.set(3200.0f * pitch, 2.0f, sampleRate);
            decay = std::exp(-1.0f / (0.009f * (float)sampleRate));
            break;
    }
}

void Metronome::process(float* left, float* right, int numSamples, const MetronomeSettings& settings) {
    if (left == nullptr || right == nullptr) {
        return;
    }
    const double perSample = juce::jlimit(20.0, 400.0, settings.bpm) / 60.0 / sampleRate;
    const int beats = juce::jlimit(1, 16, settings.beatsPerBar);
    const float level = juce::Decibels::decibelsToGain(juce::jlimit(-60.0f, 0.0f, settings.levelDb));
    if (settings.hostBeatValid) {
        position = settings.hostBeat - perSample;
    } else if (position < 0.0) {
        // Count in on the first sample.
        position = -perSample * 0.5;
    }
    const int sound = juce::jlimit(0, 2, settings.sound);
    for (int sample = 0; sample < numSamples; ++sample) {
        position += perSample;
        const auto beat = (int)std::floor(position);
        if (beat != lastBeat) {
            lastBeat = beat;
            const int inBar = ((beat % beats) + beats) % beats;
            trigger(settings.accent && inBar == 0 && beats > 1, sound);
            shownBeat.store(inBar, std::memory_order_relaxed);
        }
        if (envelope < 1.0e-5f) {
            continue;
        }
        float voice = 0.0f;
        if (oscStep > 0.0f) {
            voice += 0.7f * std::sin(kTwoPi * oscPhase) + 0.3f * std::sin(kTwoPi * oscPhase2);
            oscPhase += oscStep;
            oscPhase2 += oscStep2;
            oscPhase -= std::floor(oscPhase);
            oscPhase2 -= std::floor(oscPhase2);
        }
        if (noiseMix > 0.0f) {
            noise = noise * 1664525u + 1013904223u;
            const float white = (float)(noise >> 8) * (1.0f / 8388608.0f) - 1.0f;
            body.tick(white);
            voice = voice * (1.0f - noiseMix) + body.band * noiseMix * 2.0f;
        }
        if (bodyMix > 0.0f) {
            body.tick(0.0f);
            voice = body.band * 0.5f;
            // The body rings with its own decay; the envelope only gates the tail.
            envelope = juce::jmax(envelope * decay, std::abs(body.band) > 1.0e-4f ? 0.5f : 0.0f);
        } else {
            envelope *= decay;
        }
        const float click = voice * (bodyMix > 0.0f ? 1.0f : envelope) * level * clickGain * 0.5f;
        left[sample] = safeSample(left[sample] + click);
        right[sample] = safeSample(right[sample] + click);
    }
    shownPhase.store((float)(position - std::floor(position)), std::memory_order_relaxed);
}

//==============================================================================
Looper::~Looper() = default;

void Looper::prepare(double newSampleRate, int) {
    const bool rateChanged = std::abs(newSampleRate - sampleRate) > 0.5;
    sampleRate = juce::jmax(8000.0, newSampleRate);
    fade = juce::jmax(32, (int)std::round(0.006 * sampleRate));
    rampCoef = onePoleCoef(0.004f, sampleRate);
    for (int channel = 0; channel < 2; ++channel) {
        preRoll[(size_t)channel].assign((size_t)fade, 0.0f);
        history[(size_t)channel].assign((size_t)fade, 0.0f);
    }
    // Audio is stopped here: the loop memory can be resized or freed safely.
    retired.clear();
    if (rateChanged || !wanted.load()) {
        live.store(nullptr);
        owned.reset();
    }
    if (wanted.load() && owned == nullptr) {
        allocate();
    }
    reset();
}

void Looper::setWanted(bool shouldExist) {
    wanted.store(shouldExist);
    if (shouldExist && owned == nullptr) {
        allocate();
    }
}

void Looper::allocate() {
    auto storage = std::make_unique<Storage>();
    const double seconds = sampleRate <= 50000.0 ? 60.0 : 30.0;
    storage->capacity = (int)(seconds * sampleRate);
    for (int channel = 0; channel < 2; ++channel) {
        storage->loop[(size_t)channel].assign((size_t)storage->capacity, 0.0f);
        storage->undo[(size_t)channel].assign((size_t)storage->capacity, 0.0f);
    }
    storage->stamp.assign((size_t)storage->capacity, 0);
    storage->peaks.assign(static_cast<size_t>(storage->capacity) / kPeakBlock + 2, 0.0f);
    if (owned != nullptr) {
        retired.push_back(std::move(owned));
    }
    owned = std::move(storage);
    live.store(owned.get(), std::memory_order_release);
}

void Looper::reset() {
    state = LooperState::Empty;
    length = 0;
    recorded = 0;
    position = 0.0;
    lastIndex = -1;
    dubSum[0] = dubSum[1] = 0.0f;
    dubCount = 0;
    playGain = 0.0f;
    dubGain = 0.0f;
    clearing = false;
    undoReady = false;
    restoring = false;
    historyWrite = 0;
    if (auto* storage = live.load()) {
        std::fill(storage->peaks.begin(), storage->peaks.end(), 0.0f);
    }
    fifo.reset();
    publish();
}

void Looper::command(LooperCommand command) noexcept {
    const auto scope = fifo.write(1);
    if (scope.blockSize1 > 0) {
        pending[(size_t)scope.startIndex1] = (int)command;
    }
}

void Looper::commandNow(LooperCommand command) noexcept {
    store = live.load(std::memory_order_acquire);
    apply(command);
}

void Looper::nextSession() noexcept {
    ++session;
    if (session == 0) {
        // Once every 65535 overdubs: forget the old marks.
        std::fill(store->stamp.begin(), store->stamp.end(), 0);
        session = 1;
    }
}

void Looper::apply(LooperCommand command) noexcept {
    if (store == nullptr) {
        return;
    }
    switch (command) {
        case LooperCommand::RecordPlayDub:
            switch (state) {
                case LooperState::Empty:
                    // The few milliseconds before the press: they close the seam later.
                    for (int channel = 0; channel < 2; ++channel) {
                        for (int index = 0; index < fade; ++index) {
                            preRoll[(size_t)channel][(size_t)index] = history[(size_t)channel][(size_t)((historyWrite + index) % fade)];
                        }
                    }
                    std::fill(store->peaks.begin(), store->peaks.end(), 0.0f);
                    recorded = 0;
                    clearing = false;
                    state = LooperState::Recording;
                    break;
                case LooperState::Recording:
                    closeRecording();
                    break;
                case LooperState::Playing:
                    if (restoring) {
                        continueRestore(1 << 30);
                    }
                    nextSession();
                    undoReady = true;
                    lastIndex = -1;
                    dubCount = 0;
                    state = LooperState::Overdubbing;
                    break;
                case LooperState::Overdubbing:
                    state = LooperState::Playing;
                    break;
                case LooperState::Stopped:
                    if (length > 0 && !clearing) {
                        position = 0.0;
                        lastIndex = -1;
                        state = LooperState::Playing;
                    }
                    break;
            }
            break;
        case LooperCommand::Stop:
            if (state == LooperState::Recording) {
                closeRecording();
            }
            if (state == LooperState::Playing || state == LooperState::Overdubbing) {
                state = LooperState::Stopped;
            }
            break;
        case LooperCommand::Play:
            if (state == LooperState::Stopped && length > 0 && !clearing) {
                position = 0.0;
                lastIndex = -1;
                state = LooperState::Playing;
            } else if (state == LooperState::Recording) {
                closeRecording();
            }
            break;
        case LooperCommand::Undo:
            if (undoReady && length > 0 && (state == LooperState::Playing || state == LooperState::Overdubbing || state == LooperState::Stopped)) {
                if (state == LooperState::Overdubbing) {
                    state = LooperState::Playing;
                }
                dubGain = 0.0f;
                dubCount = 0;
                restoring = true;
                restoreAt = 0;
                restoreSession = session;
                nextSession();
                undoReady = false;
            }
            break;
        case LooperCommand::Clear:
            if (state == LooperState::Recording) {
                state = LooperState::Empty;
                recorded = 0;
                std::fill(store->peaks.begin(), store->peaks.end(), 0.0f);
            } else if (length > 0) {
                clearing = true;
                state = LooperState::Stopped;
            }
            break;
    }
}

void Looper::closeRecording() noexcept {
    const int minimum = juce::jmax(2 * fade, (int)(0.05 * sampleRate));
    if (recorded < minimum) {
        state = LooperState::Empty;
        recorded = 0;
        return;
    }
    length = recorded;
    // The end of the loop fades into what was played just before it started,
    // so the wrap from the last sample to the first is continuous.
    for (int index = 0; index < fade; ++index) {
        const float t = ((float)index + 0.5f) / (float)fade;
        const float w = juce::square(std::sin(kHalfPi * t));
        const int at = length - fade + index;
        for (int channel = 0; channel < 2; ++channel) {
            auto& loop = store->loop[(size_t)channel][(size_t)at];
            loop = loop * (1.0f - w) + preRoll[(size_t)channel][(size_t)index] * w;
        }
    }
    position = 0.0;
    lastIndex = -1;
    undoReady = false;
    state = LooperState::Playing;
}

float Looper::sampleAt(int channel, int index) const noexcept {
    if (restoring && index >= restoreAt && store->stamp[(size_t)index] == restoreSession) {
        return store->undo[(size_t)channel][(size_t)index];
    }
    return store->loop[(size_t)channel][(size_t)index];
}

float Looper::readChannel(int channel, double at) const noexcept {
    const int first = (int)at;
    const float fraction = (float)(at - (double)first);
    const int second = first + 1 >= length ? 0 : first + 1;
    const float a = sampleAt(channel, first);
    return fraction <= 0.0f ? a : a + fraction * (sampleAt(channel, second) - a);
}

void Looper::notePeak(int index, float value) noexcept {
    auto& peak = store->peaks[(size_t)(index / kPeakBlock)];
    peak = juce::jmax(peak, std::abs(value));
}

void Looper::flushDub(float fbNow, float dubNow) noexcept {
    if (lastIndex < 0 || lastIndex >= length || dubCount <= 0) {
        dubCount = 0;
        dubSum[0] = dubSum[1] = 0.0f;
        return;
    }
    const auto index = (size_t)lastIndex;
    if (store->stamp[index] != session) {
        store->stamp[index] = session;
        store->undo[0][index] = store->loop[0][index];
        store->undo[1][index] = store->loop[1][index];
    }
    const float scale = 1.0f / (float)dubCount;
    for (int channel = 0; channel < 2; ++channel) {
        auto& value = store->loop[(size_t)channel][index];
        value = safeSample(value * fbNow + dubSum[channel] * scale * dubNow);
        notePeak(lastIndex, value);
    }
    dubCount = 0;
    dubSum[0] = dubSum[1] = 0.0f;
}

void Looper::continueRestore(int budget) noexcept {
    if (!restoring) {
        return;
    }
    const int end = juce::jmin(length, restoreAt + budget);
    for (int index = restoreAt; index < end; ++index) {
        if (index % kPeakBlock == 0) {
            store->peaks[(size_t)(index / kPeakBlock)] = 0.0f;
        }
        if (store->stamp[(size_t)index] == restoreSession) {
            store->loop[0][(size_t)index] = store->undo[0][(size_t)index];
            store->loop[1][(size_t)index] = store->undo[1][(size_t)index];
        }
        notePeak(index, juce::jmax(std::abs(store->loop[0][(size_t)index]), std::abs(store->loop[1][(size_t)index])));
    }
    restoreAt = end;
    if (restoreAt >= length) {
        restoring = false;
    }
}

void Looper::process(float* left, float* right, int numSamples, const LooperSettings& settings) {
    store = live.load(std::memory_order_acquire);
    {
        const auto scope = fifo.read(fifo.getNumReady());
        for (int index = 0; index < scope.blockSize1; ++index) {
            apply((LooperCommand)pending[static_cast<size_t>(scope.startIndex1) + index]);
        }
        for (int index = 0; index < scope.blockSize2; ++index) {
            apply((LooperCommand)pending[static_cast<size_t>(scope.startIndex2) + index]);
        }
    }
    if (store == nullptr || left == nullptr || right == nullptr) {
        publish();
        return;
    }
    continueRestore(32768);
    const float level = juce::jlimit(0.0f, 1.0f, settings.level * 0.01f);
    const float keep = juce::jlimit(0.0f, 1.0f, settings.feedback * 0.01f);
    const double speed = (settings.half ? 0.5 : 1.0) * (settings.reverse ? -1.0 : 1.0);
    for (int sample = 0; sample < numSamples; ++sample) {
        const float in[2] = {left[sample], right[sample]};
        for (int channel = 0; channel < 2; ++channel) {
            history[(size_t)channel][(size_t)historyWrite] = in[channel];
        }
        historyWrite = historyWrite + 1 >= fade ? 0 : historyWrite + 1;

        if (state == LooperState::Recording) {
            for (int channel = 0; channel < 2; ++channel) {
                store->loop[(size_t)channel][(size_t)recorded] = in[channel];
            }
            notePeak(recorded, juce::jmax(std::abs(in[0]), std::abs(in[1])));
            if (++recorded >= store->capacity) {
                closeRecording();
            }
            continue;
        }

        const bool playing = state == LooperState::Playing || state == LooperState::Overdubbing;
        playGain += rampCoef * ((playing ? 1.0f : 0.0f) - playGain);
        dubGain += rampCoef * ((state == LooperState::Overdubbing ? 1.0f : 0.0f) - dubGain);
        if (length <= 0 || playGain < 1.0e-5f) {
            if (!playing) {
                playGain = 0.0f;
            }
            continue;
        }
        const int index = juce::jlimit(0, length - 1, (int)position);
        if (dubGain > 1.0e-5f) {
            if (index != lastIndex) {
                flushDub(1.0f - dubGain * (1.0f - keep), dubGain);
                lastIndex = index;
            }
            dubSum[0] += in[0];
            dubSum[1] += in[1];
            ++dubCount;
        } else if (dubCount > 0) {
            flushDub(1.0f, 0.0f);
        }
        const float gain = playGain * level;
        left[sample] = safeSample(in[0] + readChannel(0, position) * gain);
        right[sample] = safeSample(in[1] + readChannel(1, position) * gain);
        position += speed;
        if (position >= (double)length) {
            position -= (double)length;
        } else if (position < 0.0) {
            position += (double)length;
        }
    }
    if (clearing && playGain < 1.0e-4f) {
        clearing = false;
        state = LooperState::Empty;
        length = 0;
        undoReady = false;
        restoring = false;
        std::fill(store->peaks.begin(), store->peaks.end(), 0.0f);
    }
    publish();
}

void Looper::publish() noexcept {
    shownState.store((int)state, std::memory_order_relaxed);
    const int shownLen = state == LooperState::Recording ? recorded : length;
    shownLength.store(shownLen, std::memory_order_relaxed);
    shownPosition.store(length > 0 ? (float)(position / (double)length) : 0.0f, std::memory_order_relaxed);
    shownUndo.store(undoReady && !restoring, std::memory_order_relaxed);
    auto* storage = store != nullptr ? store : live.load(std::memory_order_acquire);
    shownCapacity.store(storage != nullptr ? storage->capacity : 0, std::memory_order_relaxed);
    if (storage == nullptr) {
        return;
    }
    // While recording the picture grows against the time recorded so far, at least four seconds.
    const int span = state == LooperState::Recording ? juce::jmax(recorded, (int)(4.0 * sampleRate)) : length;
    const int blocks = juce::jmax(1, (span + kPeakBlock - 1) / kPeakBlock);
    const int available = (int)storage->peaks.size();
    for (int bin = 0; bin < 128; ++bin) {
        const int from = bin * blocks / 128;
        const int to = juce::jmax(from + 1, (bin + 1) * blocks / 128);
        float peak = 0.0f;
        for (int block = from; block < to && block < available; ++block) {
            peak = juce::jmax(peak, storage->peaks[(size_t)block]);
        }
        shownOverview[(size_t)bin].store(span > 0 ? peak : 0.0f, std::memory_order_relaxed);
    }
}

void Looper::snapshot(LooperSnapshot& out) const noexcept {
    out.state = (LooperState)shownState.load(std::memory_order_relaxed);
    out.lengthSeconds = (float)(shownLength.load(std::memory_order_relaxed) / sampleRate);
    out.position = shownPosition.load(std::memory_order_relaxed);
    out.maxSeconds = (float)(shownCapacity.load(std::memory_order_relaxed) / sampleRate);
    out.canUndo = shownUndo.load(std::memory_order_relaxed);
    for (size_t bin = 0; bin < out.overview.size(); ++bin) {
        out.overview[bin] = shownOverview[bin].load(std::memory_order_relaxed);
    }
}
}  // namespace FxDsp
