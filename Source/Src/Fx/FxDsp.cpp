#include "Fx/FxDsp.h"

#include <algorithm>
#include <cmath>

namespace FxDsp {
namespace {
// Phasers: 0.5 (dry + all-pass) peaks at the dry level and notches below it;
// the trim brings a played chord back to the level it had without the phaser.
constexpr float kPhaserTrim = 1.1f;
// Octaver: at 100 % each sub-octave plays about as loud as the note.
constexpr float kSub1Gain = 6.8f;
constexpr float kSub2Gain = 18.0f;

float sine(float phase) noexcept {
    return std::sin(juce::MathConstants<float>::twoPi * phase);
}

float triangle(float phase) noexcept {
    const float x = phase - std::floor(phase);
    return x < 0.5f ? (4.0f * x - 1.0f) : (3.0f - 4.0f * x);
}

float wrapPhase(float phase) noexcept {
    phase -= std::floor(phase);
    return phase;
}

float feedbackForDecay(float delaySamples, float decaySeconds, double sampleRate) noexcept {
    const float delaySeconds = delaySamples / (float)juce::jmax(1.0, sampleRate);
    if (decaySeconds <= 0.05f) {
        return 0.0f;
    }
    return juce::jlimit(0.0f, 0.985f, std::pow(10.0f, -3.0f * delaySeconds / decaySeconds));
}

float reductionDb(float levelDb, float thresholdDb, float ratio, float kneeDb) noexcept {
    const float over = levelDb - thresholdDb;
    const float slope = 1.0f - 1.0f / juce::jmax(1.0f, ratio);
    if (kneeDb <= 0.05f) {
        return over > 0.0f ? over * slope : 0.0f;
    }
    const float half = kneeDb * 0.5f;
    if (over <= -half) {
        return 0.0f;
    }
    if (over >= half) {
        return over * slope;
    }
    const float x = over + half;
    return (x * x) / (2.0f * kneeDb) * slope;
}

constexpr int kPitchHeads = 4;

void primeHeads(float* distance, bool& primed, float window) noexcept {
    if (primed) {
        return;
    }
    for (int head = 0; head < kPitchHeads; ++head) {
        distance[head] = window * ((float)head + 0.5f) / (float)kPitchHeads;
    }
    primed = true;
}

void advanceHeads(float* distance, float ratio, float window) noexcept {
    if (std::abs(ratio - 1.0f) < 0.0008f) {
        for (int head = 0; head < kPitchHeads; ++head) {
            distance[head] = window * 0.5f;
        }
        return;
    }
    const float step = 1.0f - ratio;
    for (int head = 0; head < kPitchHeads; ++head) {
        distance[head] += step;
        // One correction per side. Applying both tests in sequence cancels the wrap
        // whenever the head lands in the first sample of the grain.
        while (distance[head] >= window) {
            distance[head] -= window;
        }
        while (distance[head] < 0.0f) {
            distance[head] += window;
        }
    }
}

// Four heads, one source period apart, so a harmonic series splices in phase.
float alignedGrain(float requested, float period, float confidence, int bufferLength) noexcept {
    const float limit = (float)juce::jmax(64, bufferLength - 6);
    const float fallback = juce::jlimit(32.0f, limit, requested);
    if (!(confidence > 0.55f) || !(period > 16.0f)) {
        return fallback;
    }
    return juce::jlimit(32.0f, limit, period * (float)kPitchHeads);
}

void followPeriod(float period, float confidence, float& trackedPeriod, float& trackedConfidence, float* heads, bool& primed) noexcept {
    if (!(confidence > 0.85f) || !(period > 16.0f)) {
        if (confidence < 0.2f) {
            trackedConfidence = 0.0f;
            primed = false;
        }
        return;
    }
    const bool first = !(trackedConfidence > 0.55f);
    const float delta = std::abs(period - trackedPeriod);
    const bool jump = !first && delta > trackedPeriod * 0.12f;
    if (!first && !jump && primed && delta > 0.35f) {
        const float scale = period / trackedPeriod;
        for (int head = 0; head < kPitchHeads; ++head) {
            heads[head] *= scale;
        }
    }
    trackedPeriod = period;
    trackedConfidence = confidence;
    if (first || jump) {
        primed = false;
    }
}

float pitchWindow(float distance, float window) noexcept {
    const float phase = juce::jlimit(0.0f, 1.0f, distance / juce::jmax(8.0f, window));
    return 0.5f * (1.0f - std::cos(juce::MathConstants<float>::twoPi * phase));
}

void renderPitch(DelayLine& left,
                 DelayLine& right,
                 float inLeft,
                 float inRight,
                 float* distance,
                 bool& primed,
                 float ratio,
                 float window,
                 float& outLeft,
                 float& outRight) noexcept {
    left.push(inLeft);
    right.push(inRight);
    window = juce::jmax(32.0f, window);
    primeHeads(distance, primed, window);
    advanceHeads(distance, ratio, window);
    float gainSum = 0.0f;
    float leftSum = 0.0f;
    float rightSum = 0.0f;
    for (int head = 0; head < kPitchHeads; ++head) {
        const float gain = pitchWindow(distance[head], window);
        gainSum += gain;
        leftSum += left.read(distance[head]) * gain;
        rightSum += right.read(distance[head]) * gain;
    }
    const float norm = juce::jmax(1.0e-4f, gainSum);
    outLeft = leftSum / norm;
    outRight = rightSum / norm;
}

float renderPitchMono(DelayLine& line, float input, float* distance, bool& primed, float ratio, float window) noexcept {
    line.push(input);
    window = juce::jmax(32.0f, window);
    primeHeads(distance, primed, window);
    advanceHeads(distance, ratio, window);
    float gainSum = 0.0f;
    float sum = 0.0f;
    for (int head = 0; head < kPitchHeads; ++head) {
        const float gain = pitchWindow(distance[head], window);
        gainSum += gain;
        sum += line.read(distance[head]) * gain;
    }
    return sum / juce::jmax(1.0e-4f, gainSum);
}

int checkedVoice(int voice) noexcept {
    return voice >= 0 && voice < kVoices ? voice : -1;
}

// At a head reset, nudge the new read so it matches the head that is still
// sounding. A fixed jump lands at a random phase and cancels the crossfade.
float dropAlign(const DelayLine& left, const DelayLine& right, float from, float target, int radius) noexcept {
    if (radius < 4) {
        return 0.0f;
    }
    float bestDelta = 0.0f;
    float best = 0.0f;
    const int win = radius * 2;
    for (int delta = -radius; delta <= radius; delta += 2) {
        float corr = 0.0f;
        for (int index = 0; index < win; index += 4) {
            const float heard = left.read(target + (float)index) + right.read(target + (float)index);
            const float incoming = left.read(from + (float)(delta + index)) + right.read(from + (float)(delta + index));
            corr += heard * incoming;
        }
        if (corr > best) {
            best = corr;
            bestDelta = (float)delta;
        }
    }
    return best > 0.0f ? bestDelta : 0.0f;
}
}  // namespace

void PitchTracker::prepare(double newSampleRate, float lowestHz, float highestHz) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    decimation = juce::jmax(1, (int)std::floor(sampleRate / 48000.0 + 0.25));
    const double rate = sampleRate / (double)decimation;
    antiAliasCoef = std::exp(-juce::MathConstants<float>::twoPi * (float)(rate * 0.4) / (float)sampleRate);
    maxLag = juce::jmax(16, (int)std::ceil(rate / juce::jmax(10.0f, lowestHz)));
    minLag = juce::jmax(4, (int)std::floor(rate / juce::jmax(lowestHz * 2.0f, highestHz)));
    window = juce::jmax(maxLag, (int)std::lround(1536.0 * rate / 48000.0));
    hop = juce::jmax(64, (int)std::lround(512.0 * rate / 48000.0));
    const int span = window + maxLag + 2;
    int order = 1;
    while ((1 << order) < span) {
        ++order;
    }
    fft = std::make_unique<juce::dsp::FFT>(order);
    const int size = 1 << order;
    ring.assign((size_t)span, 0.0f);
    recent.assign((size_t)span, 0.0f);
    windowed.assign((size_t)size * 2, 0.0f);
    spectrum.assign((size_t)size * 2, 0.0f);
    squares.assign((size_t)span + 1, 0.0f);
    difference.assign((size_t)maxLag + 2, 1.0f);
    clear();
}

void PitchTracker::clear() {
    std::fill(ring.begin(), ring.end(), 0.0f);
    write = 0;
    since = 0;
    filled = 0;
    decimationPhase = 0;
    antiAlias[0] = antiAlias[1] = 0.0f;
}

bool PitchTracker::push(float sample, float& periodSamples, float& confidence) {
    if (ring.empty() || fft == nullptr) {
        return false;
    }
    if (decimation > 1) {
        antiAlias[0] = sample + antiAliasCoef * (antiAlias[0] - sample);
        antiAlias[1] = antiAlias[0] + antiAliasCoef * (antiAlias[1] - antiAlias[0]);
        if (++decimationPhase < decimation) {
            return false;
        }
        decimationPhase = 0;
        sample = antiAlias[1];
    }
    ring[(size_t)write] = sample;
    write = (write + 1) % (int)ring.size();
    filled = juce::jmin(filled + 1, (int)ring.size());
    if (++since < hop || filled < (int)ring.size()) {
        return false;
    }
    since = 0;
    analyse(periodSamples, confidence);
    return true;
}

void PitchTracker::analyse(float& periodSamples, float& confidence) {
    const int span = (int)ring.size();
    const int size = fft->getSize();
    // Newest sample first, as the original direct sum read it.
    float peak = 0.0f;
    for (int index = 0; index < span; ++index) {
        int wrapped = write - 1 - index;
        if (wrapped < 0) {
            wrapped += span;
        }
        recent[(size_t)index] = ring[(size_t)wrapped];
        if (index < window) {
            peak = juce::jmax(peak, std::abs(recent[(size_t)index]));
        }
    }
    if (peak < 0.0005f) {
        confidence = 0.0f;
        return;
    }

    // c(tau) = sum over the window of x[j] * x[j + tau], by FFT correlation.
    std::fill(windowed.begin(), windowed.end(), 0.0f);
    std::fill(spectrum.begin(), spectrum.end(), 0.0f);
    std::copy(recent.begin(), recent.begin() + window, windowed.begin());
    std::copy(recent.begin(), recent.end(), spectrum.begin());
    fft->performRealOnlyForwardTransform(windowed.data());
    fft->performRealOnlyForwardTransform(spectrum.data());
    for (int bin = 0; bin < size; ++bin) {
        const float ar = windowed[(size_t)bin * 2];
        const float ai = windowed[(size_t)bin * 2 + 1];
        const float br = spectrum[(size_t)bin * 2];
        const float bi = spectrum[(size_t)bin * 2 + 1];
        spectrum[(size_t)bin * 2] = ar * br + ai * bi;
        spectrum[(size_t)bin * 2 + 1] = ar * bi - ai * br;
    }
    fft->performRealOnlyInverseTransform(spectrum.data());

    squares[0] = 0.0f;
    for (int index = 0; index < span; ++index) {
        squares[(size_t)index + 1] = squares[(size_t)index] + recent[(size_t)index] * recent[(size_t)index];
    }
    const float energy = squares[(size_t)window];
    // The inverse transform's scale depends on the FFT engine; c(0) is the window energy.
    const float scale = std::abs(spectrum[0]) > 1.0e-12f ? energy / spectrum[0] : 0.0f;

    float running = 0.0f;
    int best = minLag;
    float bestValue = 1.0f;
    for (int tau = 1; tau <= maxLag; ++tau) {
        const float shifted = squares[static_cast<size_t>(tau) + window] - squares[(size_t)tau];
        const float sum = juce::jmax(0.0f, energy + shifted - 2.0f * spectrum[(size_t)tau] * scale);
        running += sum;
        const float value = running > 1.0e-9f ? sum * (float)tau / running : 1.0f;
        difference[(size_t)tau] = value;
        if (tau >= minLag && value < bestValue) {
            bestValue = value;
            best = tau;
        }
    }

    for (int tau = minLag; tau < maxLag; ++tau) {
        if (difference[(size_t)tau] < 0.15f && difference[(size_t)tau] <= difference[(size_t)tau + 1]) {
            best = tau;
            bestValue = difference[(size_t)tau];
            break;
        }
    }

    float refined = (float)best;
    if (best > 1 && best < maxLag) {
        const float s0 = difference[(size_t)(best - 1)];
        const float s1 = difference[(size_t)best];
        const float s2 = difference[static_cast<size_t>(best) + 1];
        const float denom = s0 - 2.0f * s1 + s2;
        if (std::abs(denom) > 1.0e-8f) {
            refined = (float)best + 0.5f * (s0 - s2) / denom;
        }
    }

    periodSamples = juce::jmax(2.0f, refined * (float)decimation);
    confidence = juce::jlimit(0.0f, 1.0f, 1.0f - bestValue);
}

void Harmonizer::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int length = (int)millisToSamples(160.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        voice.left.prepare(length);
        voice.right.prepare(length);
        voice.dryLeft.prepare(length);
        voice.dryRight.prepare(length);
        voice.padLeft.prepare(length);
        voice.padRight.prepare(length);
        voice.tracker.prepare(sampleRate);
    }
    reset();
}

void Harmonizer::reset() {
    for (auto& voice : voices) {
        voice.left.clear();
        voice.right.clear();
        voice.dryLeft.clear();
        voice.dryRight.clear();
        voice.padLeft.clear();
        voice.padRight.clear();
        voice.tiltLeft.clear();
        voice.tiltRight.clear();
        voice.tracker.clear();
        voice.primed = false;
        voice.period = 256.0f;
        voice.confidence = 0.0f;
        voice.lastSemitones = 100.0f;
    }
}

int Harmonizer::latencySamples(float latencyMs) const {
    if (sampleRate <= 0.0) {
        return 0;
    }
    return (int)std::round(juce::jlimit(2.0f, 40.0f, latencyMs) * 0.001f * (float)sampleRate);
}

void Harmonizer::process(int voiceIndex, float* left, float* right, int numSamples, const HarmonizerSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr || numSamples <= 0) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float bases[] = {-12.0f, 12.0f, 7.0f, 4.0f, 0.0f};
    const float semitones = juce::jlimit(-24.0f, 24.0f, bases[juce::jlimit(0, 4, settings.mode)] + settings.intervalSemitones);
    const float ratio = std::pow(2.0f, semitones / 12.0f);
    const int fixed = juce::jmax(1, latencySamples(settings.latencyMs));
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);

    if (settings.formantLock && std::abs(semitones - voice.lastSemitones) > 0.05f) {
        const float shelf = juce::jlimit(-12.0f, 12.0f, -0.45f * semitones);
        voice.tiltLeft.setHighShelf(sampleRate, 2800.0f, 0.7f, shelf);
        voice.tiltRight.setHighShelf(sampleRate, 2800.0f, 0.7f, shelf);
        voice.lastSemitones = semitones;
    }

    for (int sample = 0; sample < numSamples; ++sample) {
        const float inLeft = left[sample];
        const float inRight = right[sample];
        float period = voice.period;
        float confidence = 0.0f;
        if (voice.tracker.push(0.5f * (inLeft + inRight), period, confidence)) {
            followPeriod(period, confidence, voice.period, voice.confidence, voice.readHead, voice.primed);
        }
        const float grain = alignedGrain((float)fixed, voice.period, voice.confidence, voice.left.length());
        float pitchedLeft = 0.0f;
        float pitchedRight = 0.0f;
        renderPitch(voice.left, voice.right, inLeft, inRight, voice.readHead, voice.primed, ratio, grain,
                    pitchedLeft, pitchedRight);
        if (settings.formantLock) {
            pitchedLeft = voice.tiltLeft.process(pitchedLeft);
            pitchedRight = voice.tiltRight.process(pitchedRight);
        }

        const float pad = juce::jmax(1.0f, (float)fixed - grain * 0.5f);
        voice.padLeft.push(pitchedLeft);
        voice.padRight.push(pitchedRight);
        voice.dryLeft.push(inLeft);
        voice.dryRight.push(inRight);
        const float wetLeft = voice.padLeft.read(pad);
        const float wetRight = voice.padRight.read(pad);
        const float dryLeft = voice.dryLeft.read((float)fixed);
        const float dryRight = voice.dryRight.read((float)fixed);
        left[sample] = safeSample(dryLeft * dryGain + wetLeft * wetGain);
        right[sample] = safeSample(dryRight * dryGain + wetRight * wetGain);
    }
}

struct DropPitch::State {
    struct Engine {
        DelayLine left;
        DelayLine right;
        DelayLine dryLeft;
        DelayLine dryRight;
        float delay[2] = {};
        float offset[2] = {};
        float span = 1.0f;
        int base = 1;
    };

    std::array<Engine, kVoices> engines;
    double sampleRate = 48000.0;
    bool ready = false;

    int latencyFor(float latencyMs) const noexcept {
        const float ms = juce::jlimit(8.0f, 20.0f, latencyMs);
        return juce::jmax(8, (int)std::lround(ms * 0.001 * sampleRate));
    }
};

DropPitch::DropPitch() = default;
DropPitch::~DropPitch() = default;
DropPitch::DropPitch(DropPitch&&) noexcept = default;
DropPitch& DropPitch::operator=(DropPitch&&) noexcept = default;

void DropPitch::prepare(double newSampleRate, int) {
    const double rate = juce::jmax(8000.0, newSampleRate);
    if (!state) {
        state = std::make_unique<State>();
    }
    state->sampleRate = rate;
    const int maxLatency = state->latencyFor(20.0f);
    for (auto& engine : state->engines) {
        const int tail = (int)std::lround(rate * 0.002) + 32;
        engine.left.prepare(maxLatency * 2 + tail);
        engine.right.prepare(maxLatency * 2 + tail);
        engine.dryLeft.prepare(maxLatency + 16);
        engine.dryRight.prepare(maxLatency + 16);
        engine.base = maxLatency;
        engine.span = (float)(maxLatency * 2);
    }
    state->ready = true;
    reset();
}

void DropPitch::reset() {
    if (!state) {
        return;
    }
    for (auto& engine : state->engines) {
        engine.left.clear();
        engine.right.clear();
        engine.dryLeft.clear();
        engine.dryRight.clear();
        engine.delay[0] = engine.span * 0.5f;
        engine.delay[1] = 0.0f;
        engine.offset[0] = 0.0f;
        engine.offset[1] = 0.0f;
    }
}

int DropPitch::latencySamples(float latencyMs) const {
    return state && state->ready ? state->latencyFor(latencyMs) : 0;
}

void DropPitch::process(int voiceIndex, float* left, float* right, int numSamples, const DropSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (!state || !state->ready || index < 0 || left == nullptr || right == nullptr || numSamples <= 0) {
        return;
    }
    auto& engine = state->engines[(size_t)index];
    const float semitones = juce::jlimit(-12.0f, 0.0f, settings.semitones);
    const float ratio = std::pow(2.0f, semitones / 12.0f);
    const int base = state->latencyFor(settings.latencyMs);
    if (base != engine.base) {
        engine.base = base;
        engine.span = (float)(base * 2);
        engine.delay[0] = engine.span * 0.5f;
        engine.delay[1] = 0.0f;
        engine.offset[0] = 0.0f;
        engine.offset[1] = 0.0f;
    }
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);
    const float dryDelay = (float)engine.base;
    const int radius = (int)std::lround(state->sampleRate * 0.002);
    const float step = 1.0f - ratio;

    for (int sample = 0; sample < numSamples; ++sample) {
        const float inLeft = left[sample];
        const float inRight = right[sample];
        engine.left.push(inLeft);
        engine.right.push(inRight);
        engine.dryLeft.push(inLeft);
        engine.dryRight.push(inRight);

        float leftSum = 0.0f;
        float rightSum = 0.0f;
        float gainSum = 0.0f;
        for (int head = 0; head < 2; ++head) {
            engine.delay[head] += step;
            if (engine.delay[head] >= engine.span) {
                engine.delay[head] -= engine.span;
                const int other = 1 - head;
                const float heard = engine.delay[other] + engine.offset[other];
                engine.offset[head] = dropAlign(engine.left, engine.right, engine.delay[head], heard, radius);
            }
            const float readDelay = juce::jlimit(1.0f, engine.span + (float)radius, engine.delay[head] + engine.offset[head]);
            const float phase = juce::jlimit(0.0f, 1.0f, engine.delay[head] / engine.span);
            const float window = 0.5f * (1.0f - std::cos(juce::MathConstants<float>::twoPi * phase));
            leftSum += engine.left.read(readDelay) * window;
            rightSum += engine.right.read(readDelay) * window;
            gainSum += window;
        }
        const float norm = juce::jmax(1.0e-4f, gainSum);
        const float wetLeft = leftSum / norm;
        const float wetRight = rightSum / norm;
        left[sample] = safeSample(engine.dryLeft.read(dryDelay) * dryGain + wetLeft * wetGain);
        right[sample] = safeSample(engine.dryRight.read(dryDelay) * dryGain + wetRight * wetGain);
    }
}

void Octaver::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    for (auto& voice : voices) {
        for (auto& stage : voice.detector) {
            stage.setLowpass(260.0f, sampleRate);
        }
        voice.subLowpass[0].setLowpass(320.0f, sampleRate);
        voice.subLowpass[1].setLowpass(140.0f, sampleRate);
    }
    reset();
}

void Octaver::reset() {
    for (auto& voice : voices) {
        for (auto& stage : voice.detector) {
            stage.clear();
        }
        voice.subLowpass[0].clear();
        voice.subLowpass[1].clear();
        voice.highpass[0].clear();
        voice.highpass[1].clear();
        voice.envelope = 0.0f;
        voice.gate = 0.0f;
        voice.armed = false;
        voice.previousLow = 0.0f;
        voice.flip1 = 1.0f;
        voice.flip2 = 1.0f;
        voice.armed2 = false;
        voice.previousSub = 0.0f;
        voice.subEnvelope = 0.0f;
        voice.lastHighpass = -1.0f;
    }
}

// The analog octave divider: a flip-flop changes state once per cycle of the
// fundamental, and the filtered fundamental itself is multiplied by it. The flip
// happens where that signal crosses zero, so the sub-octave never jumps: it keeps
// the string's own waveform and envelope, at half the frequency (twice for -2).
void Octaver::process(int voiceIndex, float* left, float* right, int numSamples, const OctaverSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    if (std::abs(settings.highpassHz - voice.lastHighpass) > 0.5f) {
        voice.highpass[0].setHighpass(sampleRate, settings.highpassHz, 0.707f);
        voice.highpass[1].setHighpass(sampleRate, settings.highpassHz, 0.707f);
        voice.lastHighpass = settings.highpassHz;
    }

    const float threshold = juce::jmap(settings.trigger, 0.0f, 100.0f, 0.0008f, 0.18f);
    const float attack = ballistics(1.0f, sampleRate);
    const float release = ballistics(40.0f, sampleRate);
    const float openCoef = ballistics(3.0f, sampleRate);
    const float closeCoef = ballistics(25.0f, sampleRate);
    const float mix1 = settings.mode == 1 ? 0.0f : settings.mix1 * 0.01f;
    const float mix2 = settings.mode == 0 ? 0.0f : settings.mix2 * 0.01f;

    for (int sample = 0; sample < numSamples; ++sample) {
        const float mid = 0.5f * (left[sample] + right[sample]);
        float low = mid;
        for (auto& stage : voice.detector) {
            low = stage.process(low);
        }
        voice.envelope += (std::abs(low) > voice.envelope ? attack : release) * (std::abs(low) - voice.envelope);

        // Arm above a fraction of the envelope, flip at the next downward zero crossing.
        const float arm = juce::jmax(0.0005f, voice.envelope * 0.3f);
        if (low > arm) {
            voice.armed = true;
        }
        if (voice.armed && voice.previousLow >= 0.0f && low < 0.0f) {
            voice.armed = false;
            voice.flip1 = -voice.flip1;
        }
        voice.previousLow = low;

        const float target = voice.envelope > threshold * 0.5f ? 1.0f : 0.0f;
        voice.gate += (target > voice.gate ? openCoef : closeCoef) * (target - voice.gate);
        // The divided signal is a rectified-looking wave; the low-pass makes it round.
        const float sub1 = voice.subLowpass[0].process(low * voice.flip1);
        // The second divider works on the first one's output, a clean wave at half the
        // pitch, so the -2 octave is as pure as the -1 octave.
        voice.subEnvelope += (std::abs(sub1) > voice.subEnvelope ? attack : release) * (std::abs(sub1) - voice.subEnvelope);
        if (sub1 > juce::jmax(0.0002f, voice.subEnvelope * 0.3f)) {
            voice.armed2 = true;
        }
        if (voice.armed2 && voice.previousSub >= 0.0f && sub1 < 0.0f) {
            voice.armed2 = false;
            voice.flip2 = -voice.flip2;
        }
        voice.previousSub = sub1;
        const float sub2 = voice.subLowpass[1].process(sub1 * voice.flip2);
        // At 100 % each sub-octave plays about as loud as the note; the -2 octave is a
        // much smaller part of the divided wave, so it gets more gain.
        float added = (sub1 * mix1 * kSub1Gain + sub2 * mix2 * kSub2Gain) * voice.gate;
        added = 0.5f * (voice.highpass[0].process(added) + voice.highpass[1].process(added));
        left[sample] = safeSample(left[sample] + added);
        right[sample] = safeSample(right[sample] + added);
    }
}

void PlateReverb::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int line = (int)millisToSamples(90.0f, sampleRate) + 8;
    const int pre = (int)millisToSamples(50.0f, sampleRate) + 4;
    for (auto& voice : voices) {
        for (auto& delay : voice.lines) {
            delay.prepare(line);
        }
        voice.predelay.prepare(pre);
    }
    reset();
}

void PlateReverb::reset() {
    for (auto& voice : voices) {
        for (auto& delay : voice.lines) {
            delay.clear();
        }
        voice.predelay.clear();
        voice.pre = 0.0f;
        for (auto& filter : voice.damp) {
            filter.clear();
        }
        for (auto& filter : voice.toneLp) {
            filter.clear();
        }
        for (auto& filter : voice.toneHp) {
            filter.clear();
        }
        voice.dc[0].clear();
        voice.dc[1].clear();
        voice.phase = 0.0f;
    }
}

void PlateReverb::process(int voiceIndex, float* left, float* right, int numSamples, const PlateSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float bases[] = {22.0f, 27.4f, 33.1f, 38.6f, 46.2f, 53.7f, 61.4f, 73.8f};
    const float pre = juce::jmax(1.0f, millisToSamples(settings.predelayMs, sampleRate));
    const float dampPole = juce::jmap(settings.damping, 0.0f, 100.0f, 0.12f, 0.9f);
    const float lpHz = juce::jmap(settings.tone, 0.0f, 100.0f, 1800.0f, 12000.0f);
    const float hpHz = juce::jmap(settings.tone, 0.0f, 100.0f, 40.0f, 280.0f);
    for (int channel = 0; channel < 2; ++channel) {
        voice.toneLp[channel].setLowpass(lpHz, sampleRate);
        voice.toneHp[channel].setLowpass(hpHz, sampleRate);
    }
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);
    dryGain *= settings.dryScale;
    // Wet alone at mix 100 % sits about 2 dB under the dry guitar, like every delay and reverb here.
    wetGain *= 6.6069f;  // +16.4 dB
    const float phaseInc = 0.35f / (float)sampleRate;
    const float hadamard[8][8] = {
        {1, 1, 1, 1, 1, 1, 1, 1},
        {1, -1, 1, -1, 1, -1, 1, -1},
        {1, 1, -1, -1, 1, 1, -1, -1},
        {1, -1, -1, 1, 1, -1, -1, 1},
        {1, 1, 1, 1, -1, -1, -1, -1},
        {1, -1, 1, -1, -1, 1, -1, 1},
        {1, 1, -1, -1, -1, -1, 1, 1},
        {1, -1, -1, 1, -1, 1, 1, -1},
    };

    for (int sample = 0; sample < numSamples; ++sample) {
        const float inLeft = left[sample];
        const float inRight = right[sample];
        const float mono = 0.5f * (inLeft + inRight);
        voice.predelay.push(mono);
        voice.pre = voice.pre < 1.0f ? pre : voice.pre + 0.0005f * (pre - voice.pre);
        const float excited = voice.predelay.read(voice.pre);
        voice.phase = wrapPhase(voice.phase + phaseInc);
        const float mod = sine(voice.phase) * millisToSamples(0.8f, sampleRate);
        float taps[8];
        for (int line = 0; line < 8; ++line) {
            const float wobble = mod * (line % 2 == 0 ? 1.0f : -1.0f) * (0.65f + 0.08f * (float)line);
            const float target = millisToSamples(bases[line], sampleRate) + wobble;
            if (voice.lengths[line] < 2.0f) {
                voice.lengths[line] = target;
            } else {
                voice.lengths[line] += (target - voice.lengths[line]) * 0.002f;
            }
            taps[line] = voice.lines[line].read(juce::jmax(2.0f, voice.lengths[line]));
        }
        float mixed[8]{};
        for (int row = 0; row < 8; ++row) {
            float sum = 0.0f;
            for (int column = 0; column < 8; ++column) {
                sum += hadamard[row][column] * taps[column];
            }
            // 1/sqrt(8) keeps the 8x8 Hadamard lossless; 0.25 lost 3 dB a pass and cut the
            // decay to a fraction of its setting.
            mixed[row] = sum * 0.35355339f;
        }
        for (int line = 0; line < 8; ++line) {
            const float damped = dampPole * voice.damp[line].state + (1.0f - dampPole) * mixed[line];
            voice.damp[line].state = damped;
            const float gain = feedbackForDecay(voice.lengths[line], settings.decay, sampleRate);
            voice.lines[line].push(excited * 0.22f + damped * gain);
        }
        float wetLeft = voice.dc[0].process(0.18f * (taps[0] + taps[2] + 0.7f * taps[4] + taps[6]));
        float wetRight = voice.dc[1].process(0.18f * (taps[1] + taps[3] + 0.7f * taps[5] + taps[7]));
        const float mid = 0.5f * (wetLeft + wetRight);
        const float side = 0.55f * (wetLeft - wetRight);
        wetLeft = mid + side;
        wetRight = mid - side;
        for (int channel = 0; channel < 2; ++channel) {
            float& wet = channel == 0 ? wetLeft : wetRight;
            const float high = wet - voice.toneHp[channel].process(wet);
            wet = voice.toneLp[channel].process(high);
        }
        left[sample] = safeSample(inLeft * dryGain + wetLeft * wetGain);
        right[sample] = safeSample(inRight * dryGain + wetRight * wetGain);
    }
}

void HallReverb::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int comb = (int)millisToSamples(220.0f, sampleRate) + 8;
    const int pre = (int)millisToSamples(90.0f, sampleRate) + 4;
    for (auto& voice : voices) {
        for (int line = 0; line < 4; ++line) {
            voice.combL[line].prepare(comb);
            voice.combR[line].prepare(comb);
        }
        voice.predelayL.prepare(pre);
        voice.predelayR.prepare(pre);
        voice.diffuseL[0].prepare((int)millisToSamples(4.7f, sampleRate), 0.7f);
        voice.diffuseL[1].prepare((int)millisToSamples(1.6f, sampleRate), 0.6f);
        voice.diffuseL[2].prepare((int)millisToSamples(8.3f, sampleRate), 0.65f);
        voice.diffuseL[3].prepare((int)millisToSamples(3.1f, sampleRate), 0.58f);
        voice.diffuseR[0].prepare((int)millisToSamples(5.9f, sampleRate), 0.7f);
        voice.diffuseR[1].prepare((int)millisToSamples(2.1f, sampleRate), 0.6f);
        voice.diffuseR[2].prepare((int)millisToSamples(9.4f, sampleRate), 0.65f);
        voice.diffuseR[3].prepare((int)millisToSamples(3.7f, sampleRate), 0.58f);
    }
    reset();
}

void HallReverb::reset() {
    for (auto& voice : voices) {
        for (int line = 0; line < 4; ++line) {
            voice.combL[line].clear();
            voice.combR[line].clear();
            voice.dampL[line] = 0.0f;
            voice.dampR[line] = 0.0f;
            voice.lengthL[line] = 1000.0f;
            voice.lengthR[line] = 1000.0f;
        }
        voice.predelayL.clear();
        voice.predelayR.clear();
        voice.pre = 0.0f;
        for (auto& filter : voice.diffuseL) {
            filter.clear();
        }
        for (auto& filter : voice.diffuseR) {
            filter.clear();
        }
        for (auto& filter : voice.toneLp) {
            filter.clear();
        }
        for (auto& filter : voice.toneHp) {
            filter.clear();
        }
        voice.dc[0].clear();
        voice.dc[1].clear();
        voice.phase = 0.0f;
    }
}

void HallReverb::process(int voiceIndex, float* left, float* right, int numSamples, const HallSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float baseL[] = {48.0f, 59.6f, 67.2f, 74.4f};
    const float baseR[] = {51.2f, 56.8f, 64.0f, 78.1f};
    const float size = juce::jmap(settings.size, 0.0f, 100.0f, 0.65f, 1.5f);
    const float damp = juce::jmap(settings.tone, 0.0f, 100.0f, 0.72f, 0.12f);
    const float width = juce::jlimit(0.0f, 1.0f, settings.width * 0.01f);
    const float pre = juce::jmax(1.0f, millisToSamples(settings.predelayMs, sampleRate));
    const float lpHz = juce::jmap(settings.tone, 0.0f, 100.0f, 2200.0f, 14000.0f);
    const float hpHz = juce::jmap(settings.tone, 0.0f, 100.0f, 30.0f, 240.0f);
    for (int channel = 0; channel < 2; ++channel) {
        voice.toneLp[channel].setLowpass(lpHz, sampleRate);
        voice.toneHp[channel].setLowpass(hpHz, sampleRate);
    }
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);
    dryGain *= settings.dryScale;
    // Wet alone at mix 100 % sits about 2 dB under the dry guitar, like every delay and reverb here.
    wetGain *= 0.2630f;  // -11.6 dB

    for (int sample = 0; sample < numSamples; ++sample) {
        const float inLeft = left[sample];
        const float inRight = right[sample];
        voice.predelayL.push(inLeft);
        voice.predelayR.push(inRight);
        // The pre-delay glides: a jump in the read position clicked when the knob moved.
        voice.pre = voice.pre < 1.0f ? pre : voice.pre + 0.0005f * (pre - voice.pre);
        float diffL = voice.predelayL.read(voice.pre);
        float diffR = voice.predelayR.read(voice.pre);
        for (auto& stage : voice.diffuseL) {
            diffL = stage.process(diffL);
        }
        for (auto& stage : voice.diffuseR) {
            diffR = stage.process(diffR);
        }
        voice.phase = wrapPhase(voice.phase + 0.17f / (float)sampleRate);
        const float mod = sine(voice.phase) * millisToSamples(0.8f, sampleRate);
        float sumL = 0.0f;
        float sumR = 0.0f;
        for (int line = 0; line < 4; ++line) {
            const float targetL = millisToSamples(baseL[line] * size, sampleRate) + mod;
            const float targetR = millisToSamples(baseR[line] * size, sampleRate) - mod;
            voice.lengthL[line] += (targetL - voice.lengthL[line]) * 0.0015f;
            voice.lengthR[line] += (targetR - voice.lengthR[line]) * 0.0015f;
            const float yL = voice.combL[line].read(juce::jmax(2.0f, voice.lengthL[line]));
            const float yR = voice.combR[line].read(juce::jmax(2.0f, voice.lengthR[line]));
            voice.dampL[line] = yL * (1.0f - damp) + voice.dampL[line] * damp;
            voice.dampR[line] = yR * (1.0f - damp) + voice.dampR[line] * damp;
            voice.combL[line].push(diffL + voice.dampL[line] * feedbackForDecay(voice.lengthL[line], settings.decay, sampleRate));
            voice.combR[line].push(diffR + voice.dampR[line] * feedbackForDecay(voice.lengthR[line], settings.decay, sampleRate));
            sumL += yL;
            sumR += yR;
        }
        sumL = voice.dc[0].process(sumL * 0.28f);
        sumR = voice.dc[1].process(sumR * 0.28f);
        const float mid = 0.5f * (sumL + sumR);
        const float side = 0.5f * (sumL - sumR) * width;
        float wetLeft = mid + side;
        float wetRight = mid - side;
        wetLeft = voice.toneLp[0].process(wetLeft - voice.toneHp[0].process(wetLeft));
        wetRight = voice.toneLp[1].process(wetRight - voice.toneHp[1].process(wetRight));
        left[sample] = safeSample(inLeft * dryGain + wetLeft * wetGain);
        right[sample] = safeSample(inRight * dryGain + wetRight * wetGain);
    }
}

void ShimmerReverb::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int comb = (int)millisToSamples(180.0f, sampleRate) + 8;
    const int pitch = (int)millisToSamples(80.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        for (int line = 0; line < 4; ++line) {
            voice.combL[line].prepare(comb);
            voice.combR[line].prepare(comb);
        }
        voice.pitch.prepare(pitch);
        voice.diffuseL[0].prepare((int)millisToSamples(7.1f, sampleRate), 0.68f);
        voice.diffuseL[1].prepare((int)millisToSamples(2.7f, sampleRate), 0.6f);
        voice.diffuseR[0].prepare((int)millisToSamples(8.3f, sampleRate), 0.68f);
        voice.diffuseR[1].prepare((int)millisToSamples(3.1f, sampleRate), 0.6f);
    }
    reset();
}

void ShimmerReverb::reset() {
    for (auto& voice : voices) {
        for (int line = 0; line < 4; ++line) {
            voice.combL[line].clear();
            voice.combR[line].clear();
            voice.dampL[line] = 0.0f;
            voice.dampR[line] = 0.0f;
        }
        voice.pitch.clear();
        voice.primed = false;
        for (auto& filter : voice.diffuseL) {
            filter.clear();
        }
        for (auto& filter : voice.diffuseR) {
            filter.clear();
        }
        voice.tone[0].clear();
        voice.tone[1].clear();
        voice.dc[0].clear();
        voice.dc[1].clear();
        voice.feedbackSample = 0.0f;
    }
}

void ShimmerReverb::process(int voiceIndex, float* left, float* right, int numSamples, const ShimmerSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float baseL[] = {33.1f, 40.9f, 47.3f, 52.7f};
    const float baseR[] = {34.7f, 39.1f, 46.1f, 54.3f};
    const float ratio = settings.pitchMode == 0 ? std::pow(2.0f, 7.0f / 12.0f) : 2.0f;
    const float damp = juce::jmap(settings.damping, 0.0f, 100.0f, 0.15f, 0.88f);
    const float shimmer = juce::jlimit(0.0f, 1.0f, settings.shimmer * 0.01f);
    const float window = millisToSamples(32.0f, sampleRate);
    const float lpHz = juce::jmap(settings.damping, 0.0f, 100.0f, 9000.0f, 2500.0f);
    voice.tone[0].setLowpass(lpHz, sampleRate);
    voice.tone[1].setLowpass(lpHz, sampleRate);
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);
    dryGain *= settings.dryScale;
    // Wet alone at mix 100 % sits about 2 dB under the dry guitar, like every delay and reverb here.
    wetGain *= 0.5070f;  // -5.9 dB

    for (int sample = 0; sample < numSamples; ++sample) {
        const float inLeft = left[sample];
        const float inRight = right[sample];
        const float mono = 0.5f * (inLeft + inRight) + voice.feedbackSample;
        float diffL = voice.diffuseL[1].process(voice.diffuseL[0].process(mono));
        float diffR = voice.diffuseR[1].process(voice.diffuseR[0].process(mono));
        float sumL = 0.0f;
        float sumR = 0.0f;
        for (int line = 0; line < 4; ++line) {
            const float delayL = millisToSamples(baseL[line], sampleRate);
            const float delayR = millisToSamples(baseR[line], sampleRate);
            const float yL = voice.combL[line].read(delayL);
            const float yR = voice.combR[line].read(delayR);
            voice.dampL[line] = yL * (1.0f - damp) + voice.dampL[line] * damp;
            voice.dampR[line] = yR * (1.0f - damp) + voice.dampR[line] * damp;
            voice.combL[line].push(diffL + voice.dampL[line] * feedbackForDecay(delayL, settings.decay, sampleRate));
            voice.combR[line].push(diffR + voice.dampR[line] * feedbackForDecay(delayR, settings.decay, sampleRate));
            sumL += yL;
            sumR += yR;
        }
        sumL = voice.dc[0].process(sumL * 0.25f);
        sumR = voice.dc[1].process(sumR * 0.25f);
        const float pitched = renderPitchMono(voice.pitch, 0.5f * (sumL + sumR), voice.readHead, voice.primed, ratio, window);
        voice.feedbackSample = pitched * shimmer * 0.32f;
        float wetLeft = voice.tone[0].process(sumL * (1.0f - shimmer) + pitched * shimmer);
        float wetRight = voice.tone[1].process(sumR * (1.0f - shimmer) + pitched * shimmer);
        left[sample] = safeSample(inLeft * dryGain + wetLeft * wetGain);
        right[sample] = safeSample(inRight * dryGain + wetRight * wetGain);
    }
}

void SpringReverb::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const float stages[] = {0.7f, 1.15f, 1.9f, 3.0f, 4.7f, 7.2f};
    for (auto& voice : voices) {
        for (int stage = 0; stage < 6; ++stage) {
            voice.dispersion[stage].prepare((int)millisToSamples(stages[stage], sampleRate), 0.62f);
        }
        voice.taps.prepare((int)millisToSamples(80.0f, sampleRate) + 8);
        voice.chirp.prepare((int)millisToSamples(28.0f, sampleRate) + 4);
    }
    reset();
}

void SpringReverb::reset() {
    for (auto& voice : voices) {
        for (auto& stage : voice.dispersion) {
            stage.clear();
        }
        voice.taps.clear();
        voice.chirp.clear();
        voice.boing[0].clear();
        voice.boing[1].clear();
        voice.damp.clear();
        voice.split.clear();
        voice.tone.clear();
        voice.dc.clear();
        voice.lastBoing = -1.0f;
    }
}

void SpringReverb::process(int voiceIndex, float* left, float* right, int numSamples, const SpringSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float boing = juce::jlimit(0.0f, 1.0f, settings.boing * 0.01f);
    if (std::abs(boing - voice.lastBoing) > 0.01f) {
        const float q = juce::jmap(boing, 1.4f, 14.0f);
        voice.boing[0].setBandpass(sampleRate, 95.0f, q);
        voice.boing[1].setBandpass(sampleRate, 155.0f, q * 0.8f);
        for (auto& stage : voice.dispersion) {
            stage.gain = juce::jlimit(0.2f, 0.7f, 0.28f + boing * 0.32f);
        }
        voice.lastBoing = boing;
    }
    const float damp = juce::jmap(settings.damping, 0.0f, 100.0f, 0.15f, 0.9f);
    voice.tone.setLowpass(juce::jmap(settings.damping, 0.0f, 100.0f, 3800.0f, 1200.0f), sampleRate);
    voice.split.setLowpass(900.0f, sampleRate);
    const float taps[] = {19.0f, 27.0f, 36.0f, 48.0f};
    const float tapGain[] = {0.42f, 0.26f, 0.15f, 0.08f};
    // The four taps are heard; only the last one, at 48 ms, loops back. Feeding all four
    // back mixed their phases and cut the decay to a third of its setting.
    const float feedback = feedbackForDecay(millisToSamples(48.0f, sampleRate), settings.decay, sampleRate);
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);
    dryGain *= settings.dryScale;
    // Wet alone at mix 100 % sits about 2 dB under the dry guitar, like every delay and reverb here.
    wetGain *= 0.8318f;  // -1.6 dB

    for (int sample = 0; sample < numSamples; ++sample) {
        const float inLeft = left[sample];
        const float inRight = right[sample];
        const float mono = 0.5f * (inLeft + inRight);
        const float low = voice.split.process(mono);
        const float high = mono - low;
        voice.chirp.push(low);
        const float chirpDelay = millisToSamples(6.0f + boing * 14.0f, sampleRate);
        float dispersed = high * 0.85f + voice.chirp.read(juce::jmax(2.0f, chirpDelay));
        for (auto& stage : voice.dispersion) {
            dispersed = stage.process(dispersed);
        }
        float echo = 0.0f;
        for (int tap = 0; tap < 4; ++tap) {
            echo += voice.taps.read(millisToSamples(taps[tap], sampleRate)) * tapGain[tap];
        }
        const float loop = voice.taps.read(millisToSamples(48.0f, sampleRate));
        const float damped = loop * (1.0f - damp) + voice.damp.state * damp;
        voice.damp.state = damped;
        const float ring = (voice.boing[0].process(mono) + voice.boing[1].process(mono)) * (0.04f + boing * 0.12f);
        voice.taps.push(voice.dc.process(dispersed * 0.45f + damped * feedback));
        const float wet = voice.tone.process(dispersed * 0.4f + echo + ring);
        left[sample] = safeSample(inLeft * dryGain + wet * wetGain);
        right[sample] = safeSample(inRight * dryGain + wet * wetGain);
    }
}

void GranularReverb::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int length = (int)millisToSamples(2500.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        voice.left.prepare(length);
        voice.right.prepare(length);
    }
    reset();
}

void GranularReverb::reset() {
    for (auto& voice : voices) {
        voice.left.clear();
        voice.right.clear();
        for (auto& grain : voice.grains) {
            grain.active = false;
        }
        voice.tone[0].clear();
        voice.tone[1].clear();
        voice.spawn = 0.0f;
        voice.previous[0] = voice.previous[1] = 0.0f;
    }
}

void GranularReverb::process(int voiceIndex, float* left, float* right, int numSamples, const GranularSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float grainSamples = juce::jlimit(32.0f, (float)voice.left.length() * 0.5f, millisToSamples(settings.grainMs, sampleRate));
    const float density = juce::jlimit(0.5f, 40.0f, settings.density);
    const float feedback = juce::jlimit(0.0f, 0.92f, settings.feedback * 0.01f * 0.96f);
    const float diffusion = juce::jlimit(0.0f, 1.0f, settings.diffusion * 0.01f);
    const float lpHz = juce::jmap(settings.tone, 0.0f, 100.0f, 900.0f, 12000.0f);
    voice.tone[0].setLowpass(lpHz, sampleRate);
    voice.tone[1].setLowpass(lpHz, sampleRate);
    const float overlap = juce::jmax(1.0f, density * (grainSamples / (float)sampleRate) * 0.5f);
    const float norm = 1.0f / overlap;
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);
    dryGain *= settings.dryScale;
    // Wet alone at mix 100 % sits about 2 dB under the dry guitar, like every delay and reverb here.
    wetGain *= 1.5849f;  // +4.0 dB
    // Kept in the voice: a local copy reset the feedback path at every block edge.
    float previousLeft = voice.previous[0];
    float previousRight = voice.previous[1];

    for (int sample = 0; sample < numSamples; ++sample) {
        const float inLeft = left[sample];
        const float inRight = right[sample];
        voice.left.push(inLeft + previousLeft * feedback);
        voice.right.push(inRight + previousRight * feedback);
        voice.spawn = juce::jmin(3.0f, voice.spawn + density / (float)sampleRate);
        if (voice.spawn >= 1.0f) {
            voice.spawn -= 1.0f;
            for (auto& grain : voice.grains) {
                if (grain.active) {
                    continue;
                }
                const float near = grainSamples;
                const float far = (float)voice.left.length() * juce::jmap(diffusion, 0.12f, 0.8f);
                grain.position = near + voice.random.nextFloat() * juce::jmax(1.0f, far - near);
                grain.age = 0;
                grain.length = juce::jmax(8, (int)grainSamples);
                grain.pan = (voice.random.nextFloat() * 2.0f - 1.0f) * diffusion;
                grain.swap = voice.random.nextFloat() < diffusion;
                grain.active = true;
                break;
            }
        }

        float wetLeft = 0.0f;
        float wetRight = 0.0f;
        for (auto& grain : voice.grains) {
            if (!grain.active) {
                continue;
            }
            const float window = 0.5f * (1.0f - std::cos(juce::MathConstants<float>::twoPi * (float)grain.age / (float)grain.length));
            float sampleL = voice.left.read(grain.position);
            float sampleR = voice.right.read(grain.position);
            if (grain.swap) {
                std::swap(sampleL, sampleR);
            }
            const float angle = (grain.pan * 0.5f + 0.5f) * juce::MathConstants<float>::halfPi;
            wetLeft += sampleL * window * std::cos(angle);
            wetRight += sampleR * window * std::sin(angle);
            // The read delay stays fixed, so the grain plays at the speed it was recorded.
            // It used to shrink by one sample a sample, which played every grain an octave up.
            if (++grain.age >= grain.length) {
                grain.active = false;
            }
        }
        wetLeft = voice.tone[0].process(wetLeft * norm);
        wetRight = voice.tone[1].process(wetRight * norm);
        previousLeft = wetLeft;
        previousRight = wetRight;
        left[sample] = safeSample(inLeft * dryGain + wetLeft * wetGain);
        right[sample] = safeSample(inRight * dryGain + wetRight * wetGain);
    }
    voice.previous[0] = previousLeft;
    voice.previous[1] = previousRight;
}

void TapeDelay::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int length = (int)millisToSamples(360.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        voice.left.prepare(length);
        voice.right.prepare(length);
    }
    reset();
}

void TapeDelay::reset() {
    for (auto& voice : voices) {
        voice.left.clear();
        voice.right.clear();
        for (auto& filter : voice.lowpass) {
            filter.clear();
        }
        for (auto& filter : voice.highpass) {
            filter.clear();
        }
        voice.phase = 0.0f;
        voice.flutterPhase = 0.0f;
        voice.time = 1000.0f;
    }
}

void TapeDelay::process(int voiceIndex, float* left, float* right, int numSamples, const TapeDelaySettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float feedback = juce::jlimit(0.0f, 0.85f, settings.feedback * 0.01f);
    const float drive = 1.0f + settings.saturation * 0.03f;
    const float wow = millisToSamples(settings.wow * 0.05f, sampleRate);
    const float lpHz = juce::jmap(settings.tone, 0.0f, 100.0f, 900.0f, 7000.0f);
    const float hpHz = juce::jmap(settings.tone, 0.0f, 100.0f, 180.0f, 50.0f);
    for (int channel = 0; channel < 2; ++channel) {
        voice.lowpass[channel].setLowpass(lpHz, sampleRate);
        voice.highpass[channel].setLowpass(hpHz, sampleRate);
    }
    const float target = millisToSamples(juce::jlimit(50.0f, 300.0f, settings.timeMs), sampleRate);
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);
    dryGain *= settings.dryScale;
    // Wet alone at mix 100 % sits about 2 dB under the dry guitar, like every delay and reverb here.
    wetGain *= 0.3199f;  // -9.9 dB
    const float norm = 1.0f / std::tanh(drive);

    for (int sample = 0; sample < numSamples; ++sample) {
        voice.time += (target - voice.time) * 0.0015f;
        const float wowRate = juce::jmap(settings.wow, 0.0f, 100.0f, 0.15f, 1.1f) / (float)sampleRate;
        voice.phase = wrapPhase(voice.phase + wowRate);
        // Its own phase: sine(phase * 5.3) jumped each time phase wrapped, a click every few seconds.
        voice.flutterPhase = wrapPhase(voice.flutterPhase + wowRate * 5.3f);
        const float flutter = sine(voice.flutterPhase) * wow * 0.18f;
        const float delay = juce::jmax(2.0f, voice.time + sine(voice.phase) * wow + flutter);
        auto saturate = [&](float value, int channel) {
            const float shaped = std::tanh(value * drive) * norm;
            const float low = voice.lowpass[channel].process(shaped);
            const float body = low - voice.highpass[channel].process(low);
            return body + 0.18f * low;
        };
        const float echoL = saturate(voice.left.read(delay), 0);
        const float echoR = saturate(voice.right.read(delay), 1);
        voice.left.push(left[sample] + echoL * feedback);
        voice.right.push(right[sample] + echoR * feedback);
        left[sample] = safeSample(left[sample] * dryGain + echoL * wetGain);
        right[sample] = safeSample(right[sample] * dryGain + echoR * wetGain);
    }
}

void PingPongDelay::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int length = (int)millisToSamples(2200.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        voice.left.prepare(length);
        voice.right.prepare(length);
    }
    reset();
}

void PingPongDelay::reset() {
    for (auto& voice : voices) {
        voice.left.clear();
        voice.right.clear();
        for (auto& filter : voice.hp) {
            filter.clear();
        }
        for (auto& filter : voice.lp) {
            filter.clear();
        }
        voice.time = -1.0f;
        voice.nextTime = -1.0f;
        voice.fade = 1.0f;
        voice.lastHp = -1.0f;
        voice.lastLp = -1.0f;
    }
}

void PingPongDelay::process(int voiceIndex, float* left, float* right, int numSamples, const PingPongSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    float timeMs = juce::jlimit(50.0f, 2000.0f, settings.timeMs);
    if (settings.sync) {
        const float beats[] = {0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f};
        const float beat = beats[juce::jlimit(0, 7, settings.division)];
        timeMs = juce::jlimit(50.0f, 2000.0f, (float)(60000.0 * beat / juce::jmax(20.0, settings.bpm)));
    }
    const float target = millisToSamples(timeMs, sampleRate);
    const float feedback = juce::jlimit(0.0f, 0.9f, settings.feedback * 0.01f);
    const float depth = juce::jlimit(0.0f, 1.0f, settings.depth * 0.01f);
    if (std::abs(settings.highpassHz - voice.lastHp) > 1.0f || std::abs(settings.lowpassHz - voice.lastLp) > 1.0f) {
        for (int channel = 0; channel < 2; ++channel) {
            voice.hp[channel].setHighpass(sampleRate, settings.highpassHz, 0.707f);
            voice.lp[channel].setLowpass(sampleRate, settings.lowpassHz, 0.707f);
        }
        voice.lastHp = settings.highpassHz;
        voice.lastLp = settings.lowpassHz;
    }
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);
    dryGain *= settings.dryScale;
    // Wet alone at mix 100 % sits about 2 dB under the dry guitar, like every delay and reverb here.
    wetGain *= 0.8318f;  // -1.6 dB

    // A clean digital delay does not bend pitch when its time changes: it crossfades
    // from the old read position to the new one in 40 ms.
    const float fadeStep = 1.0f / (0.04f * (float)sampleRate);
    if (voice.time < 0.0f) {
        voice.time = target;
        voice.nextTime = target;
        voice.fade = 1.0f;
    }
    for (int sample = 0; sample < numSamples; ++sample) {
        if (voice.fade >= 1.0f && std::abs(target - voice.time) > 0.5f) {
            voice.nextTime = target;
            voice.fade = 0.0f;
        }
        float readL = voice.left.read(juce::jmax(2.0f, voice.time));
        float readR = voice.right.read(juce::jmax(2.0f, voice.time));
        if (voice.fade < 1.0f) {
            voice.fade = juce::jmin(1.0f, voice.fade + fadeStep);
            const float in = std::sin(voice.fade * juce::MathConstants<float>::halfPi);
            const float out = std::cos(voice.fade * juce::MathConstants<float>::halfPi);
            readL = readL * out + voice.left.read(juce::jmax(2.0f, voice.nextTime)) * in;
            readR = readR * out + voice.right.read(juce::jmax(2.0f, voice.nextTime)) * in;
            if (voice.fade >= 1.0f) {
                voice.time = voice.nextTime;
            }
        }
        const float echoL = voice.lp[0].process(voice.hp[0].process(readL));
        const float echoR = voice.lp[1].process(voice.hp[1].process(readR));
        const float dry = 0.5f * (left[sample] + right[sample]);
        const float pingL = dry + echoR * feedback;
        const float pingR = echoL;
        const float monoL = dry + echoL * feedback;
        const float monoR = dry + echoR * feedback;
        voice.left.push(pingL * depth + monoL * (1.0f - depth));
        voice.right.push(pingR * depth + monoR * (1.0f - depth));
        left[sample] = safeSample(left[sample] * dryGain + echoL * wetGain);
        right[sample] = safeSample(right[sample] * dryGain + echoR * wetGain);
    }
}

void DarkDelay::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int length = (int)millisToSamples(1400.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        voice.left.prepare(length);
        voice.right.prepare(length);
    }
    reset();
}

void DarkDelay::reset() {
    for (auto& voice : voices) {
        voice.left.clear();
        voice.right.clear();
        for (auto& filter : voice.dark) {
            filter.clear();
        }
        for (auto& filter : voice.highpass) {
            filter.clear();
        }
        for (auto& filter : voice.tone) {
            filter.clear();
        }
        voice.time = 4000.0f;
    }
}

void DarkDelay::process(int voiceIndex, float* left, float* right, int numSamples, const DarkDelaySettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float target = millisToSamples(juce::jlimit(300.0f, 1200.0f, settings.timeMs), sampleRate);
    const float feedback = juce::jlimit(0.3f, 0.95f, settings.feedback * 0.01f);
    const float darkHzL = juce::jmap(settings.darkness, 0.0f, 100.0f, 7000.0f, 450.0f);
    const float toneHz = juce::jmap(settings.tone, 0.0f, 100.0f, 1200.0f, 10000.0f);
    voice.dark[0].setLowpass(darkHzL, sampleRate);
    voice.dark[1].setLowpass(darkHzL * 0.92f, sampleRate);
    voice.highpass[0].setLowpass(110.0f, sampleRate);
    voice.highpass[1].setLowpass(110.0f, sampleRate);
    voice.tone[0].setLowpass(toneHz, sampleRate);
    voice.tone[1].setLowpass(toneHz, sampleRate);
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);
    dryGain *= settings.dryScale;
    // Wet alone at mix 100 % sits about 2 dB under the dry guitar, like every delay and reverb here.
    wetGain *= 0.8710f;  // -1.2 dB

    for (int sample = 0; sample < numSamples; ++sample) {
        voice.time += (target - voice.time) * 0.0012f;
        const float delayL = juce::jmax(2.0f, voice.time);
        const float delayR = juce::jmax(2.0f, voice.time * 1.015f);
        auto colour = [&](float value, int channel) {
            const float low = voice.dark[channel].process(value);
            return low - voice.highpass[channel].process(low);
        };
        const float echoL = voice.tone[0].process(colour(voice.left.read(delayL), 0));
        const float echoR = voice.tone[1].process(colour(voice.right.read(delayR), 1));
        voice.left.push(left[sample] + echoL * feedback);
        voice.right.push(right[sample] + echoR * feedback);
        left[sample] = safeSample(left[sample] * dryGain + echoL * wetGain);
        right[sample] = safeSample(right[sample] * dryGain + echoR * wetGain);
    }
}

void TapeExtremeDelay::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int length = (int)millisToSamples(760.0f, sampleRate) + 8;
    const int pitch = (int)millisToSamples(80.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        voice.left.prepare(length);
        voice.right.prepare(length);
        voice.pitch.prepare(pitch);
    }
    reset();
}

void TapeExtremeDelay::reset() {
    for (auto& voice : voices) {
        voice.left.clear();
        voice.right.clear();
        voice.pitch.clear();
        voice.primed = false;
        voice.phase = 0.0f;
        voice.time = 2000.0f;
    }
}

void TapeExtremeDelay::process(int voiceIndex, float* left, float* right, int numSamples, const TapeExtremeSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float target = millisToSamples(juce::jlimit(100.0f, 600.0f, settings.timeMs), sampleRate);
    const float feedback = juce::jlimit(0.0f, 0.9f, settings.feedback * 0.01f);
    const float drive = 1.0f + settings.saturation * 0.08f;
    const float wow = millisToSamples(settings.wow * 0.12f, sampleRate);
    const float ratio = std::pow(2.0f, juce::jlimit(-50.0f, 50.0f, settings.cents) / 1200.0f);
    const float window = millisToSamples(28.0f, sampleRate);
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);

    for (int sample = 0; sample < numSamples; ++sample) {
        voice.time += (target - voice.time) * 0.0015f;
        voice.phase = wrapPhase(voice.phase + juce::jmap(settings.wow, 0.0f, 100.0f, 0.4f, 4.5f) / (float)sampleRate);
        const float delay = juce::jmax(2.0f, voice.time + sine(voice.phase) * wow);
        const float echoL = voice.left.read(delay);
        const float echoR = voice.right.read(delay);
        const float mid = 0.5f * (echoL + echoR);
        float pitched = mid;
        if (std::abs(settings.cents) > 0.4f) {
            pitched = renderPitchMono(voice.pitch, mid, voice.readHead, voice.primed, ratio, window);
        }
        auto crush = [&](float value) {
            const float x = value * drive;
            return std::tanh(x + 0.18f * x * std::abs(x));
        };
        const float shapedL = crush(echoL * 0.35f + pitched * 0.65f);
        const float shapedR = crush(echoR * 0.35f + pitched * 0.65f);
        voice.left.push(left[sample] + shapedL * feedback);
        voice.right.push(right[sample] + shapedR * feedback);
        left[sample] = safeSample(left[sample] * dryGain + shapedL * wetGain);
        right[sample] = safeSample(right[sample] * dryGain + shapedR * wetGain);
    }
}

void ReverseDelay::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int length = (int)millisToSamples(2100.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        // Reverse play reaches back twice the loop length: the head plays the last loop
        // backwards while the next one records.
        voice.loopL[0].assign((size_t)length * 2 + 8, 0.0f);
        voice.loopR[0].assign((size_t)length * 2 + 8, 0.0f);
        voice.loopL[1].clear();
        voice.loopR[1].clear();
        voice.forwardL.prepare(length);
        voice.forwardR.prepare(length);
    }
    reset();
}

void ReverseDelay::reset() {
    for (auto& voice : voices) {
        std::fill(voice.loopL[0].begin(), voice.loopL[0].end(), 0.0f);
        std::fill(voice.loopR[0].begin(), voice.loopR[0].end(), 0.0f);
        voice.forwardL.clear();
        voice.forwardR.clear();
        voice.tone[0].clear();
        voice.tone[1].clear();
        voice.record = 0;
        voice.bank = 0;
        voice.fade = 1.0f;
        voice.lastMode = -1;
    }
}

void ReverseDelay::process(int voiceIndex, float* left, float* right, int numSamples, const ReverseDelaySettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    if (voice.loopL[0].empty()) {
        return;
    }
    if (voice.lastMode != settings.mode) {
        voice.record = 0;
        voice.fade = 0.0f;
        voice.lastMode = settings.mode;
    }
    const int loopSize = (int)voice.loopL[0].size();
    const int maxLength = (loopSize - 8) / 2;
    const int length = juce::jlimit(32, maxLength, (int)millisToSamples(juce::jlimit(100.0f, 2000.0f, settings.timeMs), sampleRate));
    voice.length = length;
    if (voice.record >= loopSize) {
        voice.record = 0;
    }
    if (voice.bank >= length) {
        voice.bank %= length;
    }
    const float feedback = juce::jlimit(0.0f, 1.0f, settings.feedback * 0.01f);
    const float lpHz = juce::jmap(settings.tone, 0.0f, 100.0f, 1000.0f, 12000.0f);
    voice.tone[0].setLowpass(lpHz, sampleRate);
    voice.tone[1].setLowpass(lpHz, sampleRate);
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    pedalMix(settings.mix, dryGain, wetGain);
    dryGain *= settings.dryScale;
    // Wet alone at mix 100 % sits about 2 dB under the dry guitar, like every delay and reverb here.
    wetGain *= 0.9772f;  // -0.2 dB

    for (int sample = 0; sample < numSamples; ++sample) {
        float wetLeft = 0.0f;
        float wetRight = 0.0f;
        if (settings.mode == 1) {
            auto& bufferL = voice.loopL[0];
            auto& bufferR = voice.loopR[0];
            bufferL[(size_t)voice.record] = left[sample];
            bufferR[(size_t)voice.record] = right[sample];
            // At age a into its cycle, a head plays the sample recorded a samples before the
            // cycle began: 2a + 1 samples back. Two heads half a cycle apart, sin² windows.
            auto back = [&](const std::vector<float>& buffer, int delay) {
                int index = voice.record - delay;
                while (index < 0) {
                    index += loopSize;
                }
                return buffer[(size_t)index];
            };
            const int ageA = voice.bank;
            const int ageB = (voice.bank + length / 2) % length;
            const float sineA = std::sin(juce::MathConstants<float>::pi * (float)ageA / (float)length);
            const float sineB = std::sin(juce::MathConstants<float>::pi * (float)ageB / (float)length);
            const float windowA = sineA * sineA;
            const float windowB = sineB * sineB;
            const float revL = back(bufferL, 2 * ageA + 1) * windowA + back(bufferL, 2 * ageB + 1) * windowB;
            const float revR = back(bufferR, 2 * ageA + 1) * windowA + back(bufferR, 2 * ageB + 1) * windowB;
            wetLeft = voice.tone[0].process(revL);
            wetRight = voice.tone[1].process(revR);
            if (++voice.bank >= length) {
                voice.bank = 0;
            }
            if (++voice.record >= loopSize) {
                voice.record = 0;
            }
        } else if (settings.mode == 2) {
            const float delay = (float)length;
            const float loopL = voice.tone[0].process(voice.forwardL.read(delay));
            const float loopR = voice.tone[1].process(voice.forwardR.read(delay));
            voice.forwardL.push(loopL * feedback + left[sample] * (1.0f - feedback));
            voice.forwardR.push(loopR * feedback + right[sample] * (1.0f - feedback));
            wetLeft = loopL;
            wetRight = loopR;
        } else {
            voice.time += ((float)length - voice.time) * 0.002f;
            const float echoL = voice.tone[0].process(voice.forwardL.read(juce::jmax(2.0f, voice.time)));
            const float echoR = voice.tone[1].process(voice.forwardR.read(juce::jmax(2.0f, voice.time)));
            voice.forwardL.push(left[sample] + echoL * feedback * 0.95f);
            voice.forwardR.push(right[sample] + echoR * feedback * 0.95f);
            wetLeft = echoL;
            wetRight = echoR;
        }
        left[sample] = safeSample(left[sample] * dryGain + wetLeft * wetGain);
        right[sample] = safeSample(right[sample] * dryGain + wetRight * wetGain);
    }
}

void EnsembleChorus::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int length = (int)millisToSamples(50.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        voice.delay.prepare(length);
    }
    reset();
}

void EnsembleChorus::reset() {
    for (auto& voice : voices) {
        voice.delay.clear();
        voice.tone.clear();
        voice.phase = 0.0f;
    }
}

void EnsembleChorus::process(int voiceIndex, float* left, float* right, int numSamples, const EnsembleSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float bases[] = {12.0f, 19.0f, 27.0f};
    const float offsets[] = {0.0f, 0.33f, 0.67f};
    const float depth = millisToSamples(juce::jmap(settings.depth, 0.0f, 100.0f, 0.0f, 6.0f), sampleRate);
    const float width = juce::jlimit(0.0f, 1.0f, settings.width * 0.01f);
    const float rate = juce::jlimit(0.1f, 5.0f, settings.rate) / (float)sampleRate;
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    equalPower(settings.mix, dryGain, wetGain);
    voice.tone.setLowpass(juce::jmap(settings.depth, 0.0f, 100.0f, 6800.0f, 2600.0f), sampleRate);

    for (int sample = 0; sample < numSamples; ++sample) {
        const float inLeft = left[sample];
        const float inRight = right[sample];
        voice.delay.push(voice.tone.process(0.5f * (inLeft + inRight)));
        voice.phase = wrapPhase(voice.phase + rate);
        float wetLeft = 0.0f;
        float wetRight = 0.0f;
        for (int oscillator = 0; oscillator < 3; ++oscillator) {
            const float lfo = sine(voice.phase + offsets[oscillator]);
            const float delay = millisToSamples(bases[oscillator], sampleRate) + lfo * depth;
            const float voiceSample = voice.delay.read(juce::jmax(1.0f, delay));
            const float pan = (float)(oscillator - 1) * width;
            const float angle = (pan * 0.5f + 0.5f) * juce::MathConstants<float>::halfPi;
            wetLeft += voiceSample * std::cos(angle);
            wetRight += voiceSample * std::sin(angle);
        }
        wetLeft *= 0.45f;
        wetRight *= 0.45f;
        left[sample] = safeSample(inLeft * dryGain + wetLeft * wetGain);
        right[sample] = safeSample(inRight * dryGain + wetRight * wetGain);
    }
}

void LeadChorus::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int length = (int)millisToSamples(70.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        voice.delay.prepare(length);
    }
    reset();
}

void LeadChorus::reset() {
    for (auto& voice : voices) {
        voice.delay.clear();
        voice.phase = 0.0f;
        voice.vibratoPhase = 0.0f;
    }
}

void LeadChorus::process(int voiceIndex, float* left, float* right, int numSamples, const LeadChorusSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float depth = millisToSamples(juce::jmap(settings.depth, 0.0f, 100.0f, 0.0f, 14.0f), sampleRate);
    const float vibe = juce::jlimit(0.0f, 1.0f, settings.vibe * 0.01f);
    const float rate = juce::jlimit(0.5f, 10.0f, settings.rate) / (float)sampleRate;
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    equalPower(settings.mix, dryGain, wetGain);

    for (int sample = 0; sample < numSamples; ++sample) {
        const float inLeft = left[sample];
        const float inRight = right[sample];
        voice.delay.push(0.5f * (inLeft + inRight));
        voice.phase = wrapPhase(voice.phase + rate);
        // Its own phase: triangle(phase * 1.7) jumped each time phase wrapped.
        voice.vibratoPhase = wrapPhase(voice.vibratoPhase + rate * 1.7f);
        const float lfoA = triangle(voice.phase);
        const float lfoB = triangle(voice.phase + 0.5f);
        const float a = voice.delay.read(millisToSamples(16.0f, sampleRate) + lfoA * depth);
        const float b = voice.delay.read(millisToSamples(34.0f, sampleRate) + lfoB * depth);
        const float vibrato = voice.delay.read(millisToSamples(5.0f, sampleRate) + triangle(voice.vibratoPhase) * depth * 0.35f);
        const float wet = (a + b) * 0.35f + vibrato * vibe * 0.5f;
        left[sample] = safeSample(inLeft * dryGain + (wet + a * 0.15f) * wetGain);
        right[sample] = safeSample(inRight * dryGain + (wet + b * 0.15f) * wetGain);
    }
}

void Phaser4::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    reset();
}

void Phaser4::reset() {
    for (auto& voice : voices) {
        for (auto& channel : voice.stages) {
            for (auto& stage : channel) {
                stage.clear();
            }
        }
        voice.phase = 0.0f;
        voice.feedback[0] = voice.feedback[1] = 0.0f;
    }
}

void Phaser4::process(int voiceIndex, float* left, float* right, int numSamples, const Phaser4Settings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float rate = juce::jlimit(0.1f, 5.0f, settings.rate) / (float)sampleRate;
    const float depth = juce::jmap(settings.depth, 0.0f, 100.0f, 0.15f, 2.4f);
    const float center = juce::jlimit(80.0f, 6000.0f, settings.centerHz);
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    // Linear mix: at 100 % the notches are full depth and the level stays the dry level.
    const float mix = juce::jlimit(0.0f, 1.0f, settings.mix * 0.01f);
    dryGain = 1.0f - mix;
    wetGain = mix * kPhaserTrim;

    for (int sample = 0; sample < numSamples; ++sample) {
        voice.phase = wrapPhase(voice.phase + rate);
        const float hz = juce::jlimit(40.0f, (float)(sampleRate * 0.45), center * std::pow(2.0f, sine(voice.phase) * depth));
        float wetLeft = left[sample] + voice.feedback[0] * 0.62f;
        float wetRight = right[sample] + voice.feedback[1] * 0.62f;
        for (int stage = 0; stage < 4; ++stage) {
            voice.stages[0][stage].setFrequency(hz * (1.0f + 0.03f * (float)stage), sampleRate);
            voice.stages[1][stage].setFrequency(hz * (1.0f + 0.03f * (float)stage), sampleRate);
            wetLeft = voice.stages[0][stage].process(wetLeft);
            wetRight = voice.stages[1][stage].process(wetRight);
        }
        voice.feedback[0] = juce::jlimit(-2.0f, 2.0f, wetLeft);
        voice.feedback[1] = juce::jlimit(-2.0f, 2.0f, wetRight);
        const float phasedLeft = 0.5f * (left[sample] + wetLeft);
        const float phasedRight = 0.5f * (right[sample] + wetRight);
        left[sample] = safeSample(left[sample] * dryGain + phasedLeft * wetGain);
        right[sample] = safeSample(right[sample] * dryGain + phasedRight * wetGain);
    }
}

void Phaser8::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    reset();
}

void Phaser8::reset() {
    for (auto& voice : voices) {
        for (auto& channel : voice.stages) {
            for (auto& stage : channel) {
                stage.clear();
            }
        }
        voice.phase = 0.0f;
        voice.feedback[0] = voice.feedback[1] = 0.0f;
    }
}

void Phaser8::process(int voiceIndex, float* left, float* right, int numSamples, const Phaser8Settings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float rate = juce::jlimit(0.1f, 10.0f, settings.rate) / (float)sampleRate;
    const float depth = juce::jmap(settings.sweep, 0.0f, 100.0f, 0.4f, 3.2f) * juce::jmap(settings.depth, 0.0f, 100.0f, 0.25f, 1.0f);
    const float feedback = juce::jmap(settings.q, 2.0f, 4.0f, 0.35f, 0.72f);
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    // Linear mix: at 100 % the notches are full depth and the level stays the dry level.
    const float mix = juce::jlimit(0.0f, 1.0f, settings.mix * 0.01f);
    dryGain = 1.0f - mix;
    wetGain = mix * kPhaserTrim;

    for (int sample = 0; sample < numSamples; ++sample) {
        voice.phase = wrapPhase(voice.phase + rate);
        const float hzL = juce::jlimit(80.0f, (float)(sampleRate * 0.42), 700.0f * std::pow(2.0f, sine(voice.phase) * depth));
        const float hzR = juce::jlimit(80.0f, (float)(sampleRate * 0.42), 700.0f * std::pow(2.0f, sine(voice.phase + 0.08f) * depth));
        float wetLeft = left[sample] + voice.feedback[0] * feedback;
        float wetRight = right[sample] + voice.feedback[1] * feedback;
        for (int stage = 0; stage < 8; ++stage) {
            const float spread = 1.0f + 0.06f * (float)stage;
            voice.stages[0][stage].setFrequency(hzL * spread, sampleRate);
            voice.stages[1][stage].setFrequency(hzR * spread, sampleRate);
            wetLeft = voice.stages[0][stage].process(wetLeft);
            wetRight = voice.stages[1][stage].process(wetRight);
        }
        voice.feedback[0] = juce::jlimit(-2.0f, 2.0f, wetLeft);
        voice.feedback[1] = juce::jlimit(-2.0f, 2.0f, wetRight);
        left[sample] = safeSample(left[sample] * dryGain + 0.5f * (left[sample] + wetLeft) * wetGain);
        right[sample] = safeSample(right[sample] * dryGain + 0.5f * (right[sample] + wetRight) * wetGain);
    }
}

void Flanger::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int length = (int)millisToSamples(20.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        voice.left.prepare(length);
        voice.right.prepare(length);
    }
    reset();
}

void Flanger::reset() {
    for (auto& voice : voices) {
        voice.left.clear();
        voice.right.clear();
        voice.ring[0].clear();
        voice.ring[1].clear();
        voice.dc[0].clear();
        voice.dc[1].clear();
        voice.phase = 0.0f;
        voice.lastRingHz = -1.0f;
        voice.ringCountdown = 0;
    }
}

void Flanger::process(int voiceIndex, float* left, float* right, int numSamples, const FlangerSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    const float minMs = settings.hard ? 1.0f : 0.15f;
    const float maxMs = settings.hard ? 8.0f : 3.0f;
    const float depth = juce::jlimit(0.0f, 1.0f, settings.depth * 0.01f);
    const float centre = millisToSamples((minMs + maxMs) * 0.5f, sampleRate);
    const float amount = millisToSamples((maxMs - minMs) * 0.5f, sampleRate) * depth;
    const float maxFeedback = settings.hard ? 0.7f : 0.5f;
    const float feedback = juce::jlimit(0.0f, maxFeedback, settings.feedback * 0.01f);
    const float rateMin = settings.hard ? 0.5f : 0.1f;
    const float rateMax = settings.hard ? 10.0f : 5.0f;
    const float rate = juce::jlimit(rateMin, rateMax, settings.rate) / (float)sampleRate;
    float dryGain = 1.0f;
    float wetGain = 0.0f;
    equalPower(settings.mix, dryGain, wetGain);

    float ringBoost = 1.0f;
    for (int sample = 0; sample < numSamples; ++sample) {
        voice.phase = wrapPhase(voice.phase + rate);
        const float lfoSine = sine(voice.phase);
        const float lfoHard = std::tanh(triangle(voice.phase) * 5.0f);
        const float lfo = settings.hard ? lfoHard : lfoSine;
        const float lfoR = settings.hard ? std::tanh(triangle(voice.phase + 0.13f) * 5.0f) : lfo;
        const float delayL = juce::jlimit(1.0f, millisToSamples(12.0f, sampleRate), centre + lfo * amount);
        const float delayR = juce::jlimit(1.0f, millisToSamples(12.0f, sampleRate), centre + lfoR * amount);
        if (settings.hard) {
            const float targetHz = juce::jlimit(200.0f, 6000.0f, (float)sampleRate / juce::jmax(2.0f, delayL));
            voice.lastRingHz += (voice.lastRingHz < 0.0f ? targetHz : (targetHz - voice.lastRingHz) * 0.08f);
            if (voice.lastRingHz < 0.0f) {
                voice.lastRingHz = targetHz;
            }
            const float gain = juce::jmap(settings.ring, 0.0f, 100.0f, 0.0f, 8.0f);
            voice.ring[0].setPeak(sampleRate, voice.lastRingHz, 2.2f, gain);
            voice.ring[1].setPeak(sampleRate, voice.lastRingHz * 0.97f, 2.2f, gain);
            ringBoost = std::pow(10.0f, gain / 20.0f);
        }
        float echoL = voice.left.read(delayL);
        float echoR = voice.right.read(delayR);
        if (settings.hard && settings.ring > 0.5f) {
            echoL = voice.ring[0].process(echoL);
            echoR = voice.ring[1].process(echoR);
        }
        echoL = voice.dc[0].process(echoL);
        echoR = voice.dc[1].process(echoR);
        // The ring peak sits inside the loop: its boost counts against the feedback,
        // and a soft limit keeps a resonant setting from running away.
        const float loop = juce::jmin(feedback, 0.92f / ringBoost);
        voice.left.push(left[sample] - std::tanh(echoL * loop));
        voice.right.push(right[sample] - std::tanh(echoR * loop));
        left[sample] = safeSample(left[sample] * dryGain + echoL * wetGain);
        right[sample] = safeSample(right[sample] * dryGain + echoR * wetGain);
    }
}

void Compressor::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    reset();
}

void Compressor::reset() {
    for (auto& voice : voices) {
        voice.sidechain[0].clear();
        voice.sidechain[1].clear();
        voice.envelope = 0.0f;
        voice.rms = 0.0f;
        voice.lastSidechain = -1.0f;
    }
}

void Compressor::process(int voiceIndex, float* left, float* right, int numSamples, const CompressorSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    if (settings.sidechain && std::abs(settings.sidechainHz - voice.lastSidechain) > 0.5f) {
        voice.sidechain[0].setHighpass(sampleRate, settings.sidechainHz, 0.707f);
        voice.sidechain[1].setHighpass(sampleRate, settings.sidechainHz, 0.707f);
        voice.lastSidechain = settings.sidechainHz;
    }
    const float attack = ballistics(settings.attackMs, sampleRate);
    const float release = ballistics(settings.releaseMs, sampleRate);
    const float rmsCoef = ballistics(5.0f, sampleRate);
    const float makeup = juce::Decibels::decibelsToGain(settings.makeupDb);

    for (int sample = 0; sample < numSamples; ++sample) {
        float detectL = left[sample];
        float detectR = right[sample];
        if (settings.sidechain) {
            detectL = voice.sidechain[0].process(detectL);
            detectR = voice.sidechain[1].process(detectR);
        }
        float detect = 0.0f;
        if (settings.peak) {
            detect = juce::jmax(std::abs(detectL), std::abs(detectR));
        } else {
            const float power = juce::jmax(detectL * detectL, detectR * detectR);
            voice.rms += rmsCoef * (power - voice.rms);
            detect = std::sqrt(juce::jmax(0.0f, voice.rms));
        }
        const float coef = detect > voice.envelope ? attack : release;
        voice.envelope += coef * (detect - voice.envelope);
        const float levelDb = juce::Decibels::gainToDecibels(voice.envelope, -80.0f);
        const float reduction = reductionDb(levelDb, settings.thresholdDb, settings.ratio, settings.kneeDb);
        const float gain = juce::Decibels::decibelsToGain(-reduction) * makeup;
        left[sample] = safeSample(left[sample] * gain);
        right[sample] = safeSample(right[sample] * gain);
        voice.meterLevel = levelDb;
        voice.meterReduction = reduction;
    }
}

void Compressor::meter(int voiceIndex, float& levelDb, float& reductionDb) const noexcept {
    const int index = checkedVoice(voiceIndex);
    levelDb = index < 0 ? -80.0f : voices[(size_t)index].meterLevel;
    reductionDb = index < 0 ? 0.0f : voices[(size_t)index].meterReduction;
}

void ParametricEq::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    reset();
}

void ParametricEq::reset() {
    for (auto& voice : voices) {
        for (auto& channel : voice.bands) {
            for (auto& band : channel) {
                band.clear();
            }
        }
        for (float& value : voice.lastF) {
            value = -1.0f;
        }
    }
}

void ParametricEq::process(int voiceIndex, float* left, float* right, int numSamples, const ParametricEqSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    bool dirty = false;
    for (int band = 0; band < 4; ++band) {
        if (std::abs(settings.frequency[band] - voice.lastF[band]) > 0.2f ||
            std::abs(settings.gain[band] - voice.lastG[band]) > 0.02f ||
            std::abs(settings.q[band] - voice.lastQ[band]) > 0.01f) {
            dirty = true;
        }
    }
    if (dirty) {
        for (int channel = 0; channel < 2; ++channel) {
            voice.bands[channel][0].setLowShelf(sampleRate, settings.frequency[0], settings.q[0], settings.gain[0]);
            voice.bands[channel][1].setPeak(sampleRate, settings.frequency[1], settings.q[1], settings.gain[1]);
            voice.bands[channel][2].setPeak(sampleRate, settings.frequency[2], settings.q[2], settings.gain[2]);
            voice.bands[channel][3].setHighShelf(sampleRate, settings.frequency[3], settings.q[3], settings.gain[3]);
        }
        for (int band = 0; band < 4; ++band) {
            voice.lastF[band] = settings.frequency[band];
            voice.lastG[band] = settings.gain[band];
            voice.lastQ[band] = settings.q[band];
        }
    }
    for (int sample = 0; sample < numSamples; ++sample) {
        float l = left[sample];
        float r = right[sample];
        for (int band = 0; band < 4; ++band) {
            l = voice.bands[0][band].process(l);
            r = voice.bands[1][band].process(r);
        }
        left[sample] = safeSample(l);
        right[sample] = safeSample(r);
    }
}

void ToneEq::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    reset();
}

void ToneEq::reset() {
    for (auto& voice : voices) {
        for (int channel = 0; channel < 2; ++channel) {
            voice.low[channel].clear();
            voice.mid[channel].clear();
            voice.high[channel].clear();
        }
        voice.lastLow = voice.lastMid = voice.lastHigh = 100.0f;
    }
}

void ToneEq::process(int voiceIndex, float* left, float* right, int numSamples, const ToneEqSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    if (std::abs(settings.low - voice.lastLow) > 0.02f || std::abs(settings.mid - voice.lastMid) > 0.02f ||
        std::abs(settings.high - voice.lastHigh) > 0.02f) {
        for (int channel = 0; channel < 2; ++channel) {
            voice.low[channel].setLowShelf(sampleRate, 100.0f, 0.707f, settings.low);
            voice.mid[channel].setPeak(sampleRate, 800.0f, 0.7f, settings.mid);
            voice.high[channel].setHighShelf(sampleRate, 3000.0f, 0.707f, settings.high);
        }
        voice.lastLow = settings.low;
        voice.lastMid = settings.mid;
        voice.lastHigh = settings.high;
    }
    for (int sample = 0; sample < numSamples; ++sample) {
        float l = voice.high[0].process(voice.mid[0].process(voice.low[0].process(left[sample])));
        float r = voice.high[1].process(voice.mid[1].process(voice.low[1].process(right[sample])));
        left[sample] = safeSample(l);
        right[sample] = safeSample(r);
    }
}

void DynamicEq::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    reset();
}

void DynamicEq::reset() {
    for (auto& voice : voices) {
        for (auto& channel : voice.filters) {
            for (auto& band : channel) {
                band.clear();
            }
        }
        for (float& env : voice.envelope) {
            env = 0.0f;
        }
        for (float& frequency : voice.lastF) {
            frequency = -1.0f;
        }
    }
}

void DynamicEq::process(int voiceIndex, float* left, float* right, int numSamples, const DynamicEqSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    bool dirty = false;
    for (int band = 0; band < 4; ++band) {
        if (std::abs(settings.frequency[band] - voice.lastF[band]) > 0.4f || std::abs(settings.q[band] - voice.lastQ[band]) > 0.01f) {
            dirty = true;
        }
    }
    if (dirty) {
        for (int channel = 0; channel < 2; ++channel) {
            voice.filters[channel][0].setLowpass(sampleRate, settings.frequency[0], settings.q[0]);
            voice.filters[channel][1].setBandpass(sampleRate, settings.frequency[1], settings.q[1]);
            voice.filters[channel][2].setBandpass(sampleRate, settings.frequency[2], settings.q[2]);
            voice.filters[channel][3].setHighpass(sampleRate, settings.frequency[3], settings.q[3]);
        }
        for (int band = 0; band < 4; ++band) {
            voice.lastF[band] = settings.frequency[band];
            voice.lastQ[band] = settings.q[band];
        }
    }
    const float attack = ballistics(8.0f, sampleRate);
    const float release = ballistics(80.0f, sampleRate);

    for (int sample = 0; sample < numSamples; ++sample) {
        float l = left[sample];
        float r = right[sample];
        const float originalL = l;
        const float originalR = r;
        for (int band = 0; band < 4; ++band) {
            const float bandL = voice.filters[0][band].process(originalL);
            const float bandR = voice.filters[1][band].process(originalR);
            const float detect = juce::jmax(std::abs(bandL), std::abs(bandR));
            const float coef = detect > voice.envelope[band] ? attack : release;
            voice.envelope[band] += coef * (detect - voice.envelope[band]);
            const float levelDb = juce::Decibels::gainToDecibels(voice.envelope[band], -80.0f);
            const float gain = juce::Decibels::decibelsToGain(-reductionDb(levelDb, settings.threshold[band], settings.ratio[band], 0.0f));
            l += bandL * (gain - 1.0f);
            r += bandR * (gain - 1.0f);
        }
        left[sample] = safeSample(l);
        right[sample] = safeSample(r);
    }
}

void NoiseGate::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    const int length = (int)millisToSamples(30.0f, sampleRate) + 8;
    for (auto& voice : voices) {
        voice.left.prepare(length);
        voice.right.prepare(length);
    }
    reset();
}

void NoiseGate::reset() {
    for (auto& voice : voices) {
        voice.left.clear();
        voice.right.clear();
        voice.sidechain[0].clear();
        voice.sidechain[1].clear();
        voice.envelope = 0.0f;
        voice.gain = 1.0f;
        voice.hold = 0;
        voice.open = false;
        voice.lastSidechain = -1.0f;
    }
}

int NoiseGate::latencySamples(float lookaheadMs) const {
    if (sampleRate <= 0.0) {
        return 0;
    }
    return (int)std::round(juce::jlimit(5.0f, 20.0f, lookaheadMs) * 0.001f * (float)sampleRate);
}

void NoiseGate::process(int voiceIndex, float* left, float* right, int numSamples, const GateSettings& settings) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    if (settings.sidechain && std::abs(settings.sidechainHz - voice.lastSidechain) > 0.5f) {
        voice.sidechain[0].setHighpass(sampleRate, settings.sidechainHz, 0.707f);
        voice.sidechain[1].setHighpass(sampleRate, settings.sidechainHz, 0.707f);
        voice.lastSidechain = settings.sidechainHz;
    }
    const float openThreshold = juce::Decibels::decibelsToGain(settings.thresholdDb);
    const float closeThreshold = openThreshold * juce::Decibels::decibelsToGain(-4.0f);
    const float range = juce::Decibels::decibelsToGain(settings.rangeDb);
    const int holdSamples = (int)millisToSamples(settings.holdMs, sampleRate);
    const float lookahead = (float)juce::jmax(1, latencySamples(settings.lookaheadMs));
    const float attack = ballistics(juce::jmax(1.0f, settings.attackMs), sampleRate);
    const float release = ballistics(juce::jmax(1.0f, settings.releaseMs), sampleRate);
    const float follow = ballistics(1.0f, sampleRate);

    for (int sample = 0; sample < numSamples; ++sample) {
        float detectL = left[sample];
        float detectR = right[sample];
        if (settings.sidechain) {
            detectL = voice.sidechain[0].process(detectL);
            detectR = voice.sidechain[1].process(detectR);
        }
        const float peak = juce::jmax(std::abs(detectL), std::abs(detectR));
        voice.envelope += follow * (peak - voice.envelope);
        if (voice.envelope > openThreshold) {
            voice.open = true;
            voice.hold = holdSamples;
        } else if (voice.envelope < closeThreshold) {
            if (voice.hold > 0) {
                --voice.hold;
            } else {
                voice.open = false;
            }
        }
        const float target = voice.open ? 1.0f : range;
        const float coef = target > voice.gain ? attack : release;
        voice.gain += coef * (target - voice.gain);
        voice.left.push(left[sample]);
        voice.right.push(right[sample]);
        left[sample] = safeSample(voice.left.read(lookahead) * voice.gain);
        right[sample] = safeSample(voice.right.read(lookahead) * voice.gain);
    }
}

void NoiseGate::meter(int voiceIndex, float& levelDb, float& reductionDb) const noexcept {
    const int index = checkedVoice(voiceIndex);
    if (index < 0) {
        levelDb = -80.0f;
        reductionDb = 0.0f;
        return;
    }
    const auto& voice = voices[(size_t)index];
    levelDb = juce::Decibels::gainToDecibels(voice.envelope, -80.0f);
    reductionDb = -juce::Decibels::gainToDecibels(voice.gain, -80.0f);
}

namespace {
constexpr float kHoldSeconds = 1.5f;
constexpr float kQuietRms = 0.0008f;

float midiFor(float frequency, float reference) noexcept {
    return 69.0f + 12.0f * std::log2(juce::jmax(1.0f, frequency) / juce::jlimit(400.0f, 480.0f, reference));
}

float median3(float a, float b, float c) noexcept {
    return juce::jmax(juce::jmin(a, b), juce::jmin(juce::jmax(a, b), c));
}

void advanceStrobe(float& strobe, float cents) noexcept {
    if (std::abs(cents) > 1.0f) {
        strobe += cents * 0.00035f;
    } else {
        strobe *= 0.85f;
    }
}
}  // namespace

void Tuner::prepare(double newSampleRate, int) {
    sampleRate = juce::jmax(8000.0, newSampleRate);
    levelCoef = std::exp(-1.0f / (0.05f * (float)sampleRate));
    int order = 10;
    while ((1 << order) < (int)(sampleRate * 0.34)) {
        ++order;
    }
    const int size = 1 << order;
    for (auto& voice : voices) {
        voice.tracker.prepare(sampleRate, 25.0f, 1500.0f);
        voice.fft = std::make_unique<juce::dsp::FFT>(order);
        voice.ring.assign((size_t)size, 0.0f);
        voice.fftData.assign((size_t)size * 2, 0.0f);
        voice.window.assign((size_t)size, 0.0f);
        for (int index = 0; index < size; ++index) {
            voice.window[(size_t)index] = 0.5f * (1.0f - std::cos(juce::MathConstants<float>::twoPi * (float)index / (float)(size - 1)));
        }
    }
    reset();
}

void Tuner::reset() {
    for (auto& voice : voices) {
        voice.tracker.clear();
        std::fill(voice.ring.begin(), voice.ring.end(), 0.0f);
        std::fill(voice.fftData.begin(), voice.fftData.end(), 0.0f);
        voice.write = 0;
        voice.sincePoly = 0;
        voice.filled = 0;
        voice.strobe = 0.0f;
        voice.level = 0.0f;
        voice.recentCount = 0;
        voice.smoothMidi = -1.0f;
        voice.samplesSinceEstimate = 0;
        voice.quietSeconds = 0.0f;
        voice.held = {};
    }
}

// After the string stops, the last note stays on screen, dimmed, for a moment.
void Tuner::hold(Voice& voice, float seconds, Fx::TunerSnapshot& snapshot) {
    voice.quietSeconds += seconds;
    voice.strobe *= 0.9f;
    voice.recentCount = 0;
    if (voice.held.count > 0 && voice.quietSeconds < kHoldSeconds) {
        voice.held.held = true;
    } else {
        voice.held.count = 0;
        voice.held.held = false;
        voice.smoothMidi = -1.0f;
    }
    voice.held.strobe = voice.strobe;
    const int mode = snapshot.mode;
    snapshot = voice.held;
    snapshot.mode = mode;
}

void Tuner::analyseMono(Voice& voice, float period, float confidence, float reference, float seconds, Fx::TunerSnapshot& snapshot) {
    snapshot.mode = 0;
    snapshot.confidence = confidence;
    if (std::sqrt(voice.level) < kQuietRms || confidence < 0.55f || period < 2.0f) {
        hold(voice, seconds, snapshot);
        return;
    }
    voice.quietSeconds = 0.0f;
    const float frequency = (float)sampleRate / period;
    float estimate = midiFor(frequency, reference);
    // One estimate a hop; the median of three drops a single octave slip.
    voice.recent[voice.recentCount % 3] = estimate;
    ++voice.recentCount;
    if (voice.recentCount >= 3) {
        estimate = median3(voice.recent[0], voice.recent[1], voice.recent[2]);
    }
    if (voice.smoothMidi < 0.0f || std::abs(estimate - voice.smoothMidi) > 0.4f) {
        voice.smoothMidi = estimate;
    } else {
        voice.smoothMidi += 0.3f * (estimate - voice.smoothMidi);
    }
    const int midi = (int)std::round(voice.smoothMidi);
    const float cents = (voice.smoothMidi - (float)midi) * 100.0f;
    snapshot.count = 1;
    snapshot.held = false;
    snapshot.midi[0] = midi;
    snapshot.cents[0] = cents;
    snapshot.frequency[0] = reference * std::pow(2.0f, (voice.smoothMidi - 69.0f) / 12.0f);
    advanceStrobe(voice.strobe, cents);
    snapshot.strobe = voice.strobe;
    voice.held = snapshot;
}

const int* Tuner::tuningStrings(int tuning, int& count) noexcept {
    // MIDI notes, lowest string first.
    static const int sets[][8] = {
        {40, 45, 50, 55, 59, 64},          // E standard
        {39, 44, 49, 54, 58, 63},          // Eb standard
        {38, 43, 48, 53, 57, 62},          // D standard
        {38, 45, 50, 55, 59, 64},          // Drop D
        {36, 43, 48, 53, 57, 62},          // Drop C
        {36, 41, 46, 51, 55, 60},          // C standard
        {35, 40, 45, 50, 55, 59, 64},      // 7-string B standard
        {30, 35, 40, 45, 50, 55, 59, 64},  // 8-string F# standard
        {28, 33, 38, 43},                  // Bass E
        {23, 28, 33, 38, 43},              // Bass 5 B
    };
    static const int counts[] = {6, 6, 6, 6, 6, 6, 7, 8, 4, 5};
    const int index = juce::jlimit(0, 9, tuning);
    count = juce::jmin(counts[index], 6);
    // Seven and eight strings: show the six lowest, where tuning goes wrong first.
    return sets[index];
}

void Tuner::analysePoly(Voice& voice, float reference, int tuning, Fx::TunerSnapshot& snapshot) {
    snapshot.mode = 1;
    if (voice.fft == nullptr) {
        return;
    }
    const int size = voice.fft->getSize();
    const float binHz = (float)sampleRate / (float)size;
    for (int index = 0; index < size; ++index) {
        voice.fftData[(size_t)index] = voice.ring[(size_t)((voice.write + index) % size)] * voice.window[(size_t)index];
    }
    std::fill(voice.fftData.begin() + size, voice.fftData.end(), 0.0f);
    voice.fft->performFrequencyOnlyForwardTransform(voice.fftData.data());
    const int last = size / 2 - 2;
    float loudest = 0.0f;
    for (int k = 2; k < last; ++k) {
        loudest = juce::jmax(loudest, voice.fftData[(size_t)k]);
    }
    if (loudest < 1.0e-3f || std::sqrt(voice.level) < kQuietRms) {
        hold(voice, static_cast<float>(size) / 4.0f / static_cast<float>(sampleRate), snapshot);
        snapshot.mode = 1;
        return;
    }

    int stringCount = 0;
    const int* strings = tuningStrings(tuning, stringCount);
    float expected[6]{};
    for (int string = 0; string < stringCount; ++string) {
        expected[string] = reference * std::pow(2.0f, ((float)strings[string] - 69.0f) / 12.0f);
    }
    // A partial that lands within 40 cents of another string's partial is shared,
    // so it would pull both readings; only clean partials are used.
    auto shared = [&](int self, float hz) {
        for (int other = 0; other < stringCount; ++other) {
            if (other == self) {
                continue;
            }
            for (int harmonic = 1; harmonic <= 8; ++harmonic) {
                if (std::abs(1200.0f * std::log2(hz / (expected[other] * (float)harmonic))) < 40.0f) {
                    return true;
                }
            }
        }
        return false;
    };
    // Strongest bin within the search band, refined by a parabola on log magnitude.
    auto peakNear = [&](float hz, float spanCents, float& found) {
        const int low = juce::jmax(2, (int)std::floor(hz * std::pow(2.0f, -spanCents / 1200.0f) / binHz));
        const int high = juce::jmin(last - 1, (int)std::ceil(hz * std::pow(2.0f, spanCents / 1200.0f) / binHz));
        int best = -1;
        for (int k = low; k <= high; ++k) {
            if (voice.fftData[(size_t)k] >= voice.fftData[(size_t)k - 1] && voice.fftData[(size_t)k] >= voice.fftData[(size_t)k + 1] && (best < 0 || voice.fftData[(size_t)k] > voice.fftData[(size_t)best])) {
                best = k;
            }
        }
        if (best < 0) {
            return 0.0f;
        }
        const float a = std::log(voice.fftData[(size_t)best - 1] + 1.0e-9f);
        const float b = std::log(voice.fftData[(size_t)best] + 1.0e-9f);
        const float c = std::log(voice.fftData[(size_t)best + 1] + 1.0e-9f);
        const float denom = a - 2.0f * b + c;
        const float delta = std::abs(denom) > 1.0e-9f ? juce::jlimit(-0.5f, 0.5f, 0.5f * (a - c) / denom) : 0.0f;
        found = ((float)best + delta) * binHz;
        return voice.fftData[(size_t)best];
    };

    snapshot.count = 0;
    snapshot.held = false;
    for (int string = 0; string < stringCount; ++string) {
        float weighted = 0.0f;
        float weights = 0.0f;
        float level = 0.0f;
        // Start from the clean partial closest to 60 cents either way, then follow it up.
        float centsGuess = 0.0f;
        bool guessed = false;
        for (int harmonic = 1; harmonic <= 6; ++harmonic) {
            const float target = expected[string] * (float)harmonic * std::pow(2.0f, centsGuess / 1200.0f);
            if (shared(string, expected[string] * (float)harmonic)) {
                continue;
            }
            float found = 0.0f;
            const float peak = peakNear(target, guessed ? 15.0f : 60.0f, found);
            if (peak < loudest * 0.02f || found <= 0.0f) {
                continue;
            }
            const float cents = 1200.0f * std::log2(found / (expected[string] * (float)harmonic));
            if (!guessed) {
                centsGuess = cents;
                guessed = true;
            }
            const float weight = peak * (float)harmonic;
            weighted += weight * cents;
            weights += weight;
            level = juce::jmax(level, peak);
        }
        const int slot = snapshot.count;
        snapshot.midi[slot] = strings[string];
        snapshot.frequency[slot] = expected[string];
        snapshot.cents[slot] = 0.0f;
        // No clean partial: the string is not ringing. Reported with zero frequency.
        if (weights > 0.0f) {
            const float cents = juce::jlimit(-50.0f, 50.0f, weighted / weights);
            snapshot.cents[slot] = cents;
            snapshot.frequency[slot] = expected[string] * std::pow(2.0f, cents / 1200.0f);
        } else {
            snapshot.frequency[slot] = 0.0f;
        }
        ++snapshot.count;
    }
    voice.quietSeconds = 0.0f;
    snapshot.confidence = 0.8f;
    advanceStrobe(voice.strobe, snapshot.count > 0 && snapshot.frequency[0] > 0.0f ? snapshot.cents[0] : 0.0f);
    snapshot.strobe = voice.strobe;
    voice.held = snapshot;
}

void Tuner::process(int voiceIndex, const float* left, const float* right, int numSamples, const TunerSettings& settings, Fx::TunerSnapshot& snapshot) {
    const int index = checkedVoice(voiceIndex);
    if (index < 0 || left == nullptr || right == nullptr) {
        return;
    }
    auto& voice = voices[(size_t)index];
    if (!settings.enabled) {
        voice.held = {};
        snapshot = {};
        return;
    }
    // A block that misses the analysis hop must keep the last reading. Publishing
    // a fresh empty snapshot made the tuner flicker off between estimates.
    snapshot = voice.held;
    if (voice.held.count == 0) {
        snapshot.mode = settings.mode;
    }
    const int polySize = voice.fft != nullptr ? voice.fft->getSize() : 0;
    for (int sample = 0; sample < numSamples; ++sample) {
        const float mid = 0.5f * (left[sample] + right[sample]);
        voice.level = mid * mid + levelCoef * (voice.level - mid * mid);
        ++voice.samplesSinceEstimate;
        if (settings.mode == 0) {
            float period = 0.0f;
            float confidence = 0.0f;
            if (voice.tracker.push(mid, period, confidence)) {
                const float seconds = (float)voice.samplesSinceEstimate / (float)sampleRate;
                voice.samplesSinceEstimate = 0;
                analyseMono(voice, period, confidence, settings.reference, seconds, snapshot);
            }
        } else if (polySize > 0) {
            voice.ring[(size_t)voice.write] = mid;
            voice.write = (voice.write + 1) % polySize;
            voice.filled = juce::jmin(voice.filled + 1, polySize);
            if (++voice.sincePoly >= polySize / 4 && voice.filled >= polySize) {
                voice.sincePoly = 0;
                analysePoly(voice, settings.reference, settings.tuning, snapshot);
            }
        }
    }
    snapshot.reference = settings.reference;
    snapshot.levelDb = 10.0f * std::log10(juce::jmax(1.0e-12f, voice.level));
    snapshot.muted = settings.mute;
}
}  // namespace FxDsp
