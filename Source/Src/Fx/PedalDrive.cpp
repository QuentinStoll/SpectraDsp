#include "Fx/PedalDrive.h"

#include <cmath>

namespace {
constexpr int kControlStep = 32;  // up-sampled samples between filter updates
constexpr double kLn2 = 0.69314718055994530942;

// Output trims, measured so each model plays at the level of the dry guitar with
// drive at 5, tone at 50 and level at 0 dB. The boost is unity with drive at 0, so
// its drive knob is the boost. Checked by Tests/FxPedalTests.cpp.
constexpr float kTrim[PedalDrive::kModelCount] = {0.0918f, 0.1759f, 1.0f, 0.1645f, 0.1414f, 0.1141f, 0.0780f, 0.1588f, 0.2308f, 0.0513f};

const PedalDrive::ModelInfo kInfo[PedalDrive::kModelCount] = {
    {"Screamer", "Tone", "Clipping in the feedback loop above 720 Hz: tight lows, warm mid hump"},
    {"Distortion", "Tone", "Op-amp gain into hard diodes to ground, scooped tone control"},
    {"Boost", "Tilt", "Clean boost up to +20 dB with soft headroom, tilt around 800 Hz"},
    {"Klone", "Treble", "Clean and germanium-clipped paths blended by the gain knob"},
    {"Breaker", "Tone", "Low gain, flat, symmetric soft clipping, like an amp on the edge"},
    {"Rodent", "Filter", "Op-amp up to 67 dB, darker as it slews, hard silicon clipping"},
    {"Muff", "Tone", "Two cascaded clipping stages, mid-scooped tone stack, long sustain"},
    {"Fuzz Ge", "Bias", "Germanium fuzz: asymmetric, woolly; low bias sputters and gates"},
    {"Treble", "Range", "Germanium treble booster, from cutting highs to full range"},
    {"Chainsaw", "Chainsaw", "Two hard clipping stages and the boosted lows and mids of death metal"},
};

double logCosh(double x) noexcept {
    const double a = std::abs(x);
    return a + std::log1p(std::exp(-2.0 * a)) - kLn2;
}

double curveValue(PedalDrive::Curve curve, double x, double asymmetry) noexcept {
    switch (curve) {
        case PedalDrive::Curve::Soft:
            return std::asinh(x);
        case PedalDrive::Curve::Asymmetric:
            return x >= 0.0 ? std::tanh(x) : std::tanh(asymmetry * x) / asymmetry;
        case PedalDrive::Curve::Hard:
            return juce::jlimit(-1.0, 1.0, x);
        case PedalDrive::Curve::Tanh:
        default:
            return std::tanh(x);
    }
}

double curveIntegral(PedalDrive::Curve curve, double x, double asymmetry) noexcept {
    switch (curve) {
        case PedalDrive::Curve::Soft:
            return x * std::asinh(x) - std::sqrt(x * x + 1.0);
        case PedalDrive::Curve::Asymmetric:
            return x >= 0.0 ? logCosh(x) : logCosh(asymmetry * x) / (asymmetry * asymmetry);
        case PedalDrive::Curve::Hard: {
            const double a = std::abs(x);
            return a <= 1.0 ? 0.5 * x * x : a - 0.5;
        }
        case PedalDrive::Curve::Tanh:
        default:
            return logCosh(x);
    }
}

float taper(float value, float exponent) noexcept {
    return std::pow(juce::jlimit(0.0f, 1.0f, value), exponent);
}
}  // namespace

const PedalDrive::ModelInfo& PedalDrive::info(int model) noexcept {
    return kInfo[juce::jlimit(0, kModelCount - 1, model)];
}

// First-order antiderivative anti-aliasing: the output is the mean of the curve
// between two input samples, which removes most of what hard clipping folds back.
float PedalDrive::Clipper::process(float input) noexcept {
    const double x = input;
    const double integral = curveIntegral(curve, x, asymmetry);
    if (!primed) {
        primed = true;
        previous = input;
        previousIntegral = integral;
        return (float)curveValue(curve, x, asymmetry);
    }
    const double delta = x - (double)previous;
    const double y = std::abs(delta) > 1.0e-6 ? (integral - previousIntegral) / delta
                                              : curveValue(curve, 0.5 * (x + (double)previous), asymmetry);
    previous = input;
    previousIntegral = integral;
    return (float)y;
}

PedalDrive::PedalDrive()
    : oversampler(1, 3, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true) {}

void PedalDrive::OnePole::set(float hz, double rate) noexcept {
    const float limited = juce::jlimit(5.0f, (float)(rate * 0.45), hz);
    const float t = std::tan(juce::MathConstants<float>::pi * limited / (float)rate);
    g = t / (1.0f + t);
}

void PedalDrive::Peak::set(float hz, float q, float gainDb, double rate) noexcept {
    const float A = std::pow(10.0f, gainDb / 40.0f);
    const float w0 = juce::MathConstants<float>::twoPi * juce::jlimit(10.0f, (float)(rate * 0.45), hz) / (float)rate;
    const float alpha = std::sin(w0) / (2.0f * q);
    const float cosine = std::cos(w0);
    const float a0 = 1.0f + alpha / A;
    b0 = (1.0f + alpha * A) / a0;
    b1 = -2.0f * cosine / a0;
    b2 = (1.0f - alpha * A) / a0;
    a1 = b1;
    a2 = (1.0f - alpha / A) / a0;
}

void PedalDrive::prepare(double newSampleRate, int maxBlock) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    upRate = sampleRate * 8.0;
    // Output coupling at 10 Hz: removes the germanium models' offset without the droop
    // a higher corner puts on a clipped square wave.
    dcCoef = (float)std::exp(-juce::MathConstants<double>::twoPi * 10.0 / upRate);
    preparedBlock = juce::jmax(1, maxBlock);
    oversampler.initProcessing((size_t)preparedBlock);
    latency = (int)std::lround(oversampler.getLatencyInSamples());
    reset();
    ready = true;
}

void PedalDrive::reset() {
    oversampler.reset();
    for (auto& filter : filters) {
        filter.clear();
    }
    for (auto& peak : peaks) {
        peak.clear();
    }
    for (auto& clipper : clippers) {
        clipper.reset();
    }
    dcX = dcY = 0.0f;
    smoothDrive = 4.0f;
    smoothTone = 65.0f;
    smoothLevel = 1.0f;
    pendingModel = -1;
    switchGain = 1.0f;
}

void PedalDrive::process(float* mono, int numSamples, int model, float drive, float tone, float levelDb) {
    if (!ready || mono == nullptr || numSamples <= 0) {
        return;
    }
    int offset = 0;
    while (offset < numSamples) {
        const int count = juce::jmin(preparedBlock, numSamples - offset);
        processChunk(mono + offset, count, model, drive, tone, levelDb);
        offset += count;
    }
}

void PedalDrive::updateFilters(int model, const Controls& c) {
    const double r = upRate;
    // Smoothing can overshoot by a rounding step; pow() of a negative base would give NaN.
    const float d = juce::jlimit(0.0f, 1.0f, c.drive);
    const float t = juce::jlimit(0.0f, 1.0f, c.tone);
    switch (model) {
        case kScreamer: {
            // 4.7k and 47 nF ahead of the gain: only what is above 720 Hz is amplified and clipped.
            const float rDrive = 500000.0f * taper(d, 2.0f);
            gainA = (51000.0f + rDrive) / 4700.0f;
            filters[0].set(720.0f, r);
            // 51 pF across the feedback resistance: the clipped band narrows as gain rises.
            filters[1].set(1.0f / (juce::MathConstants<float>::twoPi * (51000.0f + rDrive) * 51.0e-12f), r);
            filters[2].set(600.0f * std::pow(11.0f, t), r);
            clippers[0].curve = Curve::Soft;
            // Two diodes never match: the slight offset gives the even harmonics of a real unit.
            biasOffset = 0.25f;
            break;
        }
        case kDistortion:
            filters[0].set(30.0f, r);
            filters[1].set(70.0f, r);
            gainA = 1.0f + 90.0f * taper(d, 1.8f);
            filters[2].set(20000.0f, r);
            filters[3].set(720.0f, r);
            filters[4].set(1060.0f, r);
            // Silicon diodes to ground: an exponential knee, sharp at this gain but never a corner.
            clippers[0].curve = Curve::Tanh;
            break;
        case kBoost:
            filters[0].set(40.0f, r);
            filters[1].set(800.0f, r);
            gainA = 1.0f + 9.0f * taper(d, 1.5f);
            clippers[0].curve = Curve::Tanh;
            break;
        case kKlone:
            // The gain pot is dual-gang: as the clipped path rises, the clean one falls.
            blend = 1.0f - 0.8f * taper(d, 1.2f);
            gainA = 1.0f + 75.0f * taper(d, 1.6f);
            filters[0].set(400.0f, r);
            filters[1].set(3000.0f, r);
            filters[2].set(1600.0f, r);
            clippers[0].curve = Curve::Tanh;
            break;
        case kBreaker:
            filters[0].set(70.0f, r);
            gainA = 1.0f + 30.0f * taper(d, 1.7f);
            filters[1].set(6000.0f, r);
            filters[2].set(1200.0f, r);
            clippers[0].curve = Curve::Soft;
            break;
        case kRodent: {
            const float rGain = 100000.0f * taper(d, 2.4f);
            gainA = rGain / 560.0f;
            gainB = rGain / 47.0f;
            filters[0].set(60.0f, r);
            filters[1].set(1500.0f, r);
            // The LM308 cannot keep its bandwidth at high gain: the top end closes as gain rises.
            filters[2].set(juce::jlimit(800.0f, 20000.0f, 300000.0f / (1.0f + gainA)), r);
            filters[3].set(475.0f * std::pow(12000.0f / 475.0f, t), r);
            clippers[0].curve = Curve::Tanh;
            break;
        }
        case kMuff:
            filters[0].set(100.0f, r);
            gainA = 4.0f + 60.0f * taper(d, 1.3f);
            gainB = 25.0f;
            filters[1].set(5000.0f, r);
            filters[2].set(3500.0f, r);
            filters[3].set(723.0f, r);
            filters[4].set(1600.0f, r);
            clippers[0].curve = Curve::Soft;
            clippers[1].curve = Curve::Soft;
            break;
        case kFuzz:
            filters[0].set(60.0f, r);
            gainA = 4.0f + 70.0f * taper(d, 1.5f);
            // A starved transistor sits near cut-off: small notes barely pass, big ones split.
            biasTarget = 2.2f * std::pow(1.0f - t, 1.5f);
            filters[1].set(4500.0f, r);
            clippers[0].curve = Curve::Asymmetric;
            clippers[0].asymmetry = 2.0f;
            break;
        case kTreble:
            filters[0].set(2500.0f * std::pow(300.0f / 2500.0f, t), r);
            gainA = 2.0f + 14.0f * taper(d, 1.2f);
            filters[1].set(9000.0f, r);
            clippers[0].curve = Curve::Asymmetric;
            clippers[0].asymmetry = 1.6f;
            break;
        case kChainsaw:
            filters[0].set(90.0f, r);
            gainA = 4.0f + 60.0f * taper(d, 1.3f);
            gainB = 6.0f;
            filters[1].set(8000.0f, r);
            filters[2].set(7000.0f, r);
            // Every knob of the original EQ at maximum: lows and upper mids lifted hard.
            peaks[0].set(105.0f, 0.8f, 4.0f + 12.0f * t, r);
            peaks[1].set(1400.0f, 0.9f, 3.0f + 11.0f * t, r);
            peaks[2].set(3200.0f, 1.2f, 4.0f * t, r);
            clippers[0].curve = Curve::Tanh;
            clippers[1].curve = Curve::Tanh;
            break;
        default:
            break;
    }
}

float PedalDrive::renderSample(int model, float x, const Controls& c) noexcept {
    auto& f = filters;
    switch (model) {
        case kScreamer: {
            // Op-amp output = input + clipped high band: the lows pass under the clipping.
            constexpr float vd = 0.45f;
            const float band = f[1].lowpass((gainA - 1.0f) * f[0].highpass(x));
            const float clipped = vd * (clippers[0].process(band / vd + biasOffset) - std::asinh(biasOffset));
            return f[2].lowpass(x + clipped);
        }
        case kDistortion: {
            const float boosted = 4.0f * f[0].highpass(x);
            const float gained = f[2].lowpass(boosted + (gainA - 1.0f) * f[1].highpass(boosted));
            constexpr float vd = 0.5f;
            const float clipped = vd * clippers[0].process(gained / vd);
            const float low = f[3].lowpass(clipped);
            const float high = f[4].highpass(clipped);
            const float t = juce::jlimit(0.0f, 1.0f, c.tone);
            return low * (1.0f - t) + high * t * 1.25f;
        }
        case kBoost: {
            // Tilt first, then the gain into a rail: clean up to about 0.8, never past 1.5.
            constexpr float headroom = 1.5f;
            const float input = f[0].highpass(x);
            const float low = f[1].lowpass(input);
            const float tilt = (juce::jlimit(0.0f, 1.0f, c.tone) - 0.5f) * 1.2f;
            const float tilted = low * (1.0f - tilt) + (input - low) * (1.0f + tilt);
            return headroom * clippers[0].process(gainA * tilted / headroom);
        }
        case kKlone: {
            constexpr float vd = 0.3f;
            const float dirty = vd * clippers[0].process(gainA * f[1].lowpass(f[0].highpass(x)) / vd);
            const float sum = x * blend + dirty * (1.2f - 0.5f * blend);
            const float low = f[2].lowpass(sum);
            return low + (sum - low) * (0.4f + 1.8f * juce::jlimit(0.0f, 1.0f, c.tone));
        }
        case kBreaker: {
            constexpr float vd = 0.5f;
            const float input = f[0].highpass(x);
            const float clipped = input + vd * clippers[0].process((gainA - 1.0f) * input / vd);
            const float smooth = f[1].lowpass(clipped);
            const float low = f[2].lowpass(smooth);
            return low + (smooth - low) * (0.3f + 1.2f * juce::jlimit(0.0f, 1.0f, c.tone));
        }
        case kRodent: {
            const float gained = f[2].lowpass(x + gainA * f[0].highpass(x) + gainB * f[1].highpass(x));
            constexpr float vd = 0.55f;
            return f[3].lowpass(vd * clippers[0].process(gained / vd));
        }
        case kMuff: {
            constexpr float vd = 0.4f;
            const float stage1 = f[1].lowpass(vd * clippers[0].process(gainA * f[0].highpass(x) / vd));
            const float stage2 = f[2].lowpass(vd * clippers[1].process(gainB * stage1 / vd));
            const float low = f[3].lowpass(stage2);
            const float high = f[4].highpass(stage2);
            const float t = juce::jlimit(0.0f, 1.0f, c.tone);
            return low * (1.0f - t) + high * t * 1.15f;
        }
        case kFuzz: {
            constexpr float vd = 0.5f;
            // Glides every sample: a bias step would pass a click through the clipper.
            bias += 0.002f * (biasTarget - bias);
            const float u = gainA * f[0].highpass(x) / vd + bias;
            const float rest = (float)curveValue(Curve::Asymmetric, bias, clippers[0].asymmetry);
            return f[1].lowpass(vd * (clippers[0].process(u) - rest));
        }
        case kTreble: {
            constexpr float vd = 0.5f;
            const float shaped = 0.15f * x + f[0].highpass(x);
            return f[1].lowpass(vd * clippers[0].process(gainA * shaped / vd));
        }
        case kChainsaw: {
            constexpr float vd = 0.5f;
            const float stage1 = f[1].lowpass(vd * clippers[0].process(gainA * f[0].highpass(x) / vd));
            float stage2 = vd * clippers[1].process(gainB * stage1 / vd);
            for (auto& peak : peaks) {
                stage2 = peak.process(stage2);
            }
            return f[2].lowpass(stage2);
        }
        default:
            return x;
    }
}

void PedalDrive::processChunk(float* mono, int numSamples, int model, float drive, float tone, float levelDb) {
    const int requested = juce::jlimit(0, kModelCount - 1, model);
    if (requested != activeModel && requested != pendingModel) {
        pendingModel = requested;
    }
    const float driveTarget = juce::jlimit(0.0f, 10.0f, drive);
    const float toneTarget = juce::jlimit(0.0f, 100.0f, tone);
    const float levelTarget = juce::Decibels::decibelsToGain(juce::jlimit(-24.0f, 24.0f, levelDb));

    float* channel = mono;
    juce::dsp::AudioBlock<float> block(&channel, 1, (size_t)numSamples);
    auto up = oversampler.processSamplesUp(block);
    auto* data = up.getChannelPointer(0);
    const int upSamples = (int)up.getNumSamples();
    const float driveStep = (driveTarget - smoothDrive) / (float)juce::jmax(1, upSamples);
    const float toneStep = (toneTarget - smoothTone) / (float)juce::jmax(1, upSamples);
    const float levelStep = (levelTarget - smoothLevel) / (float)juce::jmax(1, upSamples);
    const float switchStep = 1.0f / (float)(upRate * 0.003);

    Controls controls;
    for (int sample = 0; sample < upSamples; ++sample) {
        smoothDrive += driveStep;
        smoothTone += toneStep;
        smoothLevel += levelStep;
        if (pendingModel >= 0) {
            switchGain -= switchStep;
            if (switchGain <= 0.0f) {
                switchGain = 0.0f;
                activeModel = pendingModel;
                pendingModel = -1;
                for (auto& filter : filters) {
                    filter.clear();
                }
                for (auto& peak : peaks) {
                    peak.clear();
                }
                for (auto& clipper : clippers) {
                    clipper.reset();
                }
                updateFilters(activeModel, controls);
            }
        } else if (switchGain < 1.0f) {
            switchGain = juce::jmin(1.0f, switchGain + switchStep);
        }
        if (sample % kControlStep == 0) {
            controls.drive = smoothDrive * 0.1f;
            controls.tone = smoothTone * 0.01f;
            updateFilters(activeModel, controls);
        }
        const int modelIndex = juce::jlimit(0, kModelCount - 1, activeModel);
        const float shaped = renderSample(modelIndex, data[sample], controls) * kTrim[modelIndex] * smoothLevel * switchGain;
        const float blocked = shaped - dcX + dcCoef * dcY;
        dcX = shaped;
        dcY = blocked;
        if (std::isfinite(blocked)) {
            data[sample] = juce::jlimit(-4.0f, 4.0f, blocked);
        } else {
            // A non-finite value would stay in the filters and mute the pedal for good.
            data[sample] = 0.0f;
            for (auto& filter : filters) {
                filter.clear();
            }
            for (auto& peak : peaks) {
                peak.clear();
            }
            for (auto& clipper : clippers) {
                clipper.reset();
            }
            dcX = dcY = 0.0f;
        }
    }
    oversampler.processSamplesDown(block);
}
