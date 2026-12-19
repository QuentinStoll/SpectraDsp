#pragma once

#include <JuceHeader.h>

#include <array>
#include <memory>
#include <vector>

#include "Fx/TunerSnapshot.h"

namespace FxDsp {
inline constexpr int kVoices = 4;

inline float safeSample(float value) noexcept {
    return std::isfinite(value) ? juce::jlimit(-8.0f, 8.0f, value) : 0.0f;
}

inline void equalPower(float mixPercent, float& dry, float& wet) noexcept {
    const float angle = juce::jlimit(0.0f, 1.0f, mixPercent * 0.01f) * juce::MathConstants<float>::halfPi;
    dry = std::cos(angle);
    wet = std::sin(angle);
}

// First half of the knob adds the effect on top of a full dry signal.
// The second half fades the dry out, so mix 100% is fully wet.
inline void pedalMix(float mixPercent, float& dry, float& wet) noexcept {
    const float mix = juce::jlimit(0.0f, 1.0f, mixPercent * 0.01f);
    if (mix <= 0.5f) {
        dry = 1.0f;
        wet = mix * 2.0f;
    } else {
        dry = (1.0f - mix) * 2.0f;
        wet = 1.0f;
    }
}

inline float millisToSamples(float millis, double sampleRate) noexcept {
    return (float)(juce::jmax(0.0, millis * 0.001 * sampleRate));
}

inline float ballistics(float millis, double sampleRate) noexcept {
    const float seconds = juce::jmax(0.0001f, millis * 0.001f);
    return 1.0f - std::exp(-1.0f / (seconds * (float)sampleRate));
}

struct DelayLine {
    void prepare(int samples) {
        size = juce::jmax(8, samples);
        buffer.assign((size_t)size, 0.0f);
        write = 0;
    }

    void clear() noexcept {
        std::fill(buffer.begin(), buffer.end(), 0.0f);
        write = 0;
    }

    void push(float value) noexcept {
        if (buffer.empty()) {
            return;
        }
        buffer[(size_t)write] = value;
        if (++write >= size) {
            write = 0;
        }
    }

    float read(float delaySamples) const noexcept {
        if (size < 4) {
            return 0.0f;
        }
        const float delay = juce::jlimit(1.0f, (float)size - 3.0f, delaySamples);
        float position = (float)write - delay;
        while (position < 0.0f) {
            position += (float)size;
        }
        const int index = (int)position;
        const float fraction = position - (float)index;
        const float x0 = at(index - 1);
        const float x1 = at(index);
        const float x2 = at(index + 1);
        const float x3 = at(index + 2);
        const float c1 = 0.5f * (x2 - x0);
        const float c2 = x0 - 2.5f * x1 + 2.0f * x2 - 0.5f * x3;
        const float c3 = 0.5f * (x3 - x0) + 1.5f * (x1 - x2);
        return ((c3 * fraction + c2) * fraction + c1) * fraction + x1;
    }

    int length() const noexcept { return size; }

   private:
    float at(int index) const noexcept {
        index %= size;
        if (index < 0) {
            index += size;
        }
        return buffer[(size_t)index];
    }

    std::vector<float> buffer;
    int write = 0;
    int size = 0;
};

struct DcBlock {
    float process(float x) noexcept {
        const float y = x - x1 + 0.995f * y1;
        x1 = x;
        y1 = y;
        return y;
    }
    void clear() noexcept { x1 = y1 = 0.0f; }
    float x1 = 0.0f;
    float y1 = 0.0f;
};

struct OnePole {
    void setLowpass(float cutoffHz, double sampleRate) noexcept {
        const float hz = juce::jlimit(10.0f, (float)(sampleRate * 0.45), cutoffHz);
        coefficient = std::exp(-juce::MathConstants<float>::twoPi * hz / (float)sampleRate);
    }

    float process(float x) noexcept {
        state = (1.0f - coefficient) * x + coefficient * state;
        return state;
    }

    void clear() noexcept { state = 0.0f; }
    float state = 0.0f;
    float coefficient = 0.0f;
};

// Second-order filter as a topology-preserving state-variable filter (Simper's
// trapezoidal SVF). Same responses as the RBJ cookbook, but its state stays valid
// when the cutoff or gain moves every few samples, so a turning EQ knob does not
// crackle the way a direct-form biquad does.
struct Biquad {
    void clear() noexcept { ic1 = ic2 = 0.0f; }

    float process(float x) noexcept {
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        return m0 * x + m1 * v1 + m2 * v2;
    }

    void setLowpass(double sampleRate, float frequency, float q) noexcept { set(sampleRate, frequency, q, 1.0f, 0.0f, 0.0f, 1.0f); }
    void setHighpass(double sampleRate, float frequency, float q) noexcept {
        setRaw(sampleRate, frequency, q, 1.0f);
        m0 = 1.0f;
        m1 = -k;
        m2 = -1.0f;
    }
    // Constant 0 dB peak gain, like the RBJ band-pass it replaces.
    void setBandpass(double sampleRate, float frequency, float q) noexcept {
        setRaw(sampleRate, frequency, q, 1.0f);
        m0 = 0.0f;
        m1 = k;
        m2 = 0.0f;
    }
    void setPeak(double sampleRate, float frequency, float q, float gainDb) noexcept {
        const float A = std::pow(10.0f, gainDb / 40.0f);
        setRaw(sampleRate, frequency, q * A, 1.0f);
        k = 1.0f / juce::jlimit(0.05f, 40.0f, q * A);
        recompute();
        m0 = 1.0f;
        m1 = k * (A * A - 1.0f);
        m2 = 0.0f;
    }
    void setLowShelf(double sampleRate, float frequency, float q, float gainDb) noexcept {
        const float A = std::pow(10.0f, gainDb / 40.0f);
        setRaw(sampleRate, frequency, q, 1.0f / std::sqrt(A));
        m0 = 1.0f;
        m1 = k * (A - 1.0f);
        m2 = A * A - 1.0f;
    }
    void setHighShelf(double sampleRate, float frequency, float q, float gainDb) noexcept {
        const float A = std::pow(10.0f, gainDb / 40.0f);
        setRaw(sampleRate, frequency, q, std::sqrt(A));
        m0 = A * A;
        m1 = k * (1.0f - A) * A;
        m2 = 1.0f - A * A;
    }
    void setAllpass(double sampleRate, float frequency, float q) noexcept {
        setRaw(sampleRate, frequency, q, 1.0f);
        m0 = 1.0f;
        m1 = -2.0f * k;
        m2 = 0.0f;
    }

   private:
    void set(double sampleRate, float frequency, float q, float scale, float x0, float x1, float x2) noexcept {
        setRaw(sampleRate, frequency, q, scale);
        m0 = x0;
        m1 = x1;
        m2 = x2;
    }

    void setRaw(double sampleRate, float frequency, float q, float shelfScale) noexcept {
        const float hz = juce::jlimit(10.0f, (float)(sampleRate * 0.45), frequency);
        g = std::tan(juce::MathConstants<float>::pi * hz / (float)sampleRate) * shelfScale;
        k = 1.0f / juce::jlimit(0.05f, 40.0f, q);
        recompute();
    }

    void recompute() noexcept {
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    float g = 0.0f, k = 1.0f, a1 = 1.0f, a2 = 0.0f, a3 = 0.0f;
    float m0 = 1.0f, m1 = 0.0f, m2 = 0.0f;
    float ic1 = 0.0f, ic2 = 0.0f;
};

struct AllpassDelay {
    void prepare(int samples, float feedbackGain) {
        size = juce::jmax(1, samples);
        buffer.assign((size_t)size, 0.0f);
        index = 0;
        gain = juce::jlimit(-0.95f, 0.95f, feedbackGain);
    }

    void clear() noexcept {
        std::fill(buffer.begin(), buffer.end(), 0.0f);
        index = 0;
    }

    float process(float x) noexcept {
        if (buffer.empty()) {
            return x;
        }
        const float delayed = buffer[(size_t)index];
        // Unity-gain Schroeder allpass. A direct coefficient of -1 (instead of -gain)
        // stacks to a loud high-frequency scream when several stages are cascaded.
        const float y = delayed - gain * x;
        buffer[(size_t)index] = x + delayed * gain;
        if (++index >= size) {
            index = 0;
        }
        return y;
    }

    std::vector<float> buffer;
    int index = 0;
    int size = 0;
    float gain = 0.6f;
};

// First-order all-pass: 0 deg at DC, -90 deg at the set frequency, -180 deg at Nyquist.
// (The coefficient used to be (1 - t) / (1 + t), which mirrors the turn to
// Nyquist minus the frequency: the phasers' notches sat near 23 kHz.)
struct FirstAllpass {
    void setFrequency(float frequency, double sampleRate) noexcept {
        const float hz = juce::jlimit(5.0f, (float)(sampleRate * 0.45), frequency);
        const float t = std::tan(juce::MathConstants<float>::pi * hz / (float)sampleRate);
        coefficient = (t - 1.0f) / (t + 1.0f);
    }

    float process(float x) noexcept {
        const float y = coefficient * x + state;
        state = x - coefficient * y;
        return y;
    }

    void clear() noexcept { state = 0.0f; }
    float coefficient = 0.0f;
    float state = 0.0f;
};

// YIN pitch tracker. The difference function comes from one FFT correlation per
// hop instead of a direct sum over every lag, so a tracker costs about 1 % of a core
// rather than a quarter. Above 64 kHz the input is low-passed and decimated first.
class PitchTracker {
   public:
    void prepare(double sampleRate, float lowestHz = 45.0f, float highestHz = 1200.0f);
    void clear();
    // Returns true when a new estimate is ready. periodSamples is at the input rate.
    bool push(float sample, float& periodSamples, float& confidence);

   private:
    void analyse(float& periodSamples, float& confidence);

    double sampleRate = 48000.0;
    int decimation = 1;
    int decimationPhase = 0;
    float antiAlias[2]{};
    float antiAliasCoef = 0.0f;
    std::vector<float> ring;
    int write = 0;
    int since = 0;
    int filled = 0;
    int hop = 512;
    int window = 1536;
    int minLag = 40;
    int maxLag = 1066;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> recent;
    std::vector<float> windowed;
    std::vector<float> spectrum;
    std::vector<float> squares;
    std::vector<float> difference;
};

struct HarmonizerSettings {
    int mode = 1;
    float intervalSemitones = 0.0f;
    float mix = 50.0f;
    float latencyMs = 22.0f;
    bool formantLock = true;
};

class Harmonizer {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const HarmonizerSettings& settings);
    int latencySamples(float latencyMs) const;

   private:
    struct Voice {
        DelayLine left;
        DelayLine right;
        DelayLine dryLeft;
        DelayLine dryRight;
        DelayLine padLeft;
        DelayLine padRight;
        Biquad tiltLeft;
        Biquad tiltRight;
        PitchTracker tracker;
        float readHead[4]{};
        float period = 256.0f;
        float confidence = 0.0f;
        float lastSemitones = 100.0f;
        bool primed = false;
    };

    float readAt(const DelayLine& line, float position) const;
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct DropSettings {
    float semitones = -2.0f;
    float mix = 100.0f;
    float latencyMs = 20.0f;
};

// Polyphonic transpose down. Two read heads play the input at one ratio, so
// every partial of a chord moves together. The delay stays inside 8–20 ms.
class DropPitch {
   public:
    DropPitch();
    ~DropPitch();
    DropPitch(const DropPitch&) = delete;
    DropPitch& operator=(const DropPitch&) = delete;
    DropPitch(DropPitch&&) noexcept;
    DropPitch& operator=(DropPitch&&) noexcept;

    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const DropSettings& settings);
    int latencySamples(float latencyMs) const;

   private:
    struct State;
    std::unique_ptr<State> state;
};

struct OctaverSettings {
    int mode = 2;
    float mix1 = 55.0f;
    float mix2 = 30.0f;
    float highpassHz = 90.0f;
    float trigger = 35.0f;
};

class Octaver {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const OctaverSettings& settings);

   private:
    struct Voice {
        OnePole detector[3];
        OnePole subLowpass[2];
        Biquad highpass[2];
        float envelope = 0.0f;
        float gate = 0.0f;
        bool armed = false;
        float previousLow = 0.0f;
        float flip1 = 1.0f;
        float flip2 = 1.0f;
        bool armed2 = false;
        float previousSub = 0.0f;
        float subEnvelope = 0.0f;
        float lastHighpass = -1.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct PlateSettings {
    float decay = 1.4f;
    float predelayMs = 8.0f;
    float mix = 22.0f;
    float damping = 35.0f;
    float tone = 62.0f;
    // 0 returns the effect alone: the rack then mixes the dry itself, for trails.
    float dryScale = 1.0f;
};

class PlateReverb {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const PlateSettings& settings);

   private:
    struct Voice {
        DelayLine lines[8];
        DelayLine predelay;
        OnePole damp[8];
        OnePole toneLp[2];
        OnePole toneHp[2];
        DcBlock dc[2];
        float lengths[8]{};
        float phase = 0.0f;
        float pre = 0.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct HallSettings {
    float decay = 3.6f;
    float predelayMs = 18.0f;
    float width = 70.0f;
    float size = 55.0f;
    float tone = 48.0f;
    float mix = 24.0f;
    // 0 returns the effect alone: the rack then mixes the dry itself, for trails.
    float dryScale = 1.0f;
};

class HallReverb {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const HallSettings& settings);

   private:
    struct Voice {
        DelayLine combL[4];
        DelayLine combR[4];
        DelayLine predelayL;
        DelayLine predelayR;
        AllpassDelay diffuseL[4];
        AllpassDelay diffuseR[4];
        float dampL[4]{};
        float dampR[4]{};
        float lengthL[4]{};
        float lengthR[4]{};
        OnePole toneLp[2];
        OnePole toneHp[2];
        DcBlock dc[2];
        float phase = 0.0f;
        float pre = 0.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct ShimmerSettings {
    float decay = 4.5f;
    float mix = 28.0f;
    int pitchMode = 0;
    float shimmer = 45.0f;
    float damping = 40.0f;
    // 0 returns the effect alone: the rack then mixes the dry itself, for trails.
    float dryScale = 1.0f;
};

class ShimmerReverb {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const ShimmerSettings& settings);

   private:
    struct Voice {
        DelayLine combL[4];
        DelayLine combR[4];
        AllpassDelay diffuseL[2];
        AllpassDelay diffuseR[2];
        DelayLine pitch;
        float dampL[4]{};
        float dampR[4]{};
        float readHead[4]{};
        bool primed = false;
        OnePole tone[2];
        DcBlock dc[2];
        float feedbackSample = 0.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
    float readPitch(const DelayLine& line, float position) const;
};

struct SpringSettings {
    float decay = 1.1f;
    float mix = 28.0f;
    float boing = 45.0f;
    float damping = 55.0f;
    // 0 returns the effect alone: the rack then mixes the dry itself, for trails.
    float dryScale = 1.0f;
};

class SpringReverb {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const SpringSettings& settings);

   private:
    struct Voice {
        AllpassDelay dispersion[6];
        DelayLine taps;
        DelayLine chirp;
        Biquad boing[2];
        OnePole damp;
        OnePole split;
        OnePole tone;
        DcBlock dc;
        float lastBoing = -1.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct GranularSettings {
    float grainMs = 140.0f;
    float density = 12.0f;
    float feedback = 62.0f;
    float diffusion = 70.0f;
    float tone = 40.0f;
    float mix = 30.0f;
    // 0 returns the effect alone: the rack then mixes the dry itself, for trails.
    float dryScale = 1.0f;
};

class GranularReverb {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const GranularSettings& settings);

   private:
    struct Grain {
        float position = 0.0f;
        int age = 0;
        int length = 1000;
        float pan = 0.0f;
        bool swap = false;
        bool active = false;
    };
    struct Voice {
        DelayLine left;
        DelayLine right;
        std::array<Grain, 24> grains;
        OnePole tone[2];
        float spawn = 0.0f;
        float previous[2]{};
        juce::Random random;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct TapeDelaySettings {
    float timeMs = 120.0f;
    float feedback = 35.0f;
    float mix = 28.0f;
    float wow = 30.0f;
    float saturation = 28.0f;
    float tone = 45.0f;
    // 0 returns the effect alone: the rack then mixes the dry itself, for trails.
    float dryScale = 1.0f;
};

class TapeDelay {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const TapeDelaySettings& settings);

   private:
    struct Voice {
        DelayLine left;
        DelayLine right;
        OnePole lowpass[2];
        OnePole highpass[2];
        float phase = 0.0f;
        float flutterPhase = 0.0f;
        float time = 1000.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct PingPongSettings {
    float timeMs = 375.0f;
    bool sync = false;
    int division = 3;
    float feedback = 35.0f;
    float mix = 28.0f;
    float depth = 100.0f;
    float highpassHz = 80.0f;
    float lowpassHz = 9000.0f;
    double bpm = 120.0;
    // 0 returns the effect alone: the rack then mixes the dry itself, for trails.
    float dryScale = 1.0f;
};

class PingPongDelay {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const PingPongSettings& settings);

   private:
    struct Voice {
        DelayLine left;
        DelayLine right;
        Biquad hp[2];
        Biquad lp[2];
        float time = -1.0f;
        float nextTime = -1.0f;
        float fade = 1.0f;
        float lastHp = -1.0f;
        float lastLp = -1.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct DarkDelaySettings {
    float timeMs = 480.0f;
    float feedback = 72.0f;
    float darkness = 65.0f;
    float mix = 30.0f;
    float tone = 35.0f;
    // 0 returns the effect alone: the rack then mixes the dry itself, for trails.
    float dryScale = 1.0f;
};

class DarkDelay {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const DarkDelaySettings& settings);

   private:
    struct Voice {
        DelayLine left;
        DelayLine right;
        OnePole dark[2];
        OnePole highpass[2];
        OnePole tone[2];
        float time = 2000.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct TapeExtremeSettings {
    float timeMs = 280.0f;
    float feedback = 48.0f;
    float saturation = 70.0f;
    float wow = 55.0f;
    float cents = 12.0f;
    float mix = 32.0f;
};

class TapeExtremeDelay {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const TapeExtremeSettings& settings);

   private:
    struct Voice {
        DelayLine left;
        DelayLine right;
        DelayLine pitch;
        float readHead[4]{};
        bool primed = false;
        float phase = 0.0f;
        float time = 2000.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
    float readPitch(const DelayLine& line, float position) const;
};

struct ReverseDelaySettings {
    float timeMs = 600.0f;
    int mode = 1;
    float feedback = 45.0f;
    float mix = 40.0f;
    float tone = 50.0f;
    // 0 returns the effect alone: the rack then mixes the dry itself, for trails.
    float dryScale = 1.0f;
};

class ReverseDelay {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const ReverseDelaySettings& settings);

   private:
    struct Voice {
        std::array<std::vector<float>, 2> loopL;
        std::array<std::vector<float>, 2> loopR;
        DelayLine forwardL;
        DelayLine forwardR;
        OnePole tone[2];
        int record = 0;
        int bank = 0;
        int length = 1000;
        float fade = 1.0f;
        float time = 2000.0f;
        int lastMode = -1;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct EnsembleSettings {
    float rate = 0.6f;
    float depth = 35.0f;
    float mix = 40.0f;
    float width = 75.0f;
};

class EnsembleChorus {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const EnsembleSettings& settings);

   private:
    struct Voice {
        DelayLine delay;
        OnePole tone;
        float phase = 0.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct LeadChorusSettings {
    float rate = 2.4f;
    float depth = 55.0f;
    float mix = 45.0f;
    float vibe = 30.0f;
};

class LeadChorus {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const LeadChorusSettings& settings);

   private:
    struct Voice {
        DelayLine delay;
        float phase = 0.0f;
        float vibratoPhase = 0.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct Phaser4Settings {
    float rate = 0.4f;
    float depth = 60.0f;
    float mix = 50.0f;
    float centerHz = 900.0f;
};

class Phaser4 {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const Phaser4Settings& settings);

   private:
    struct Voice {
        FirstAllpass stages[2][4];
        float feedback[2]{};
        float phase = 0.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct Phaser8Settings {
    float rate = 1.2f;
    float depth = 70.0f;
    float mix = 55.0f;
    float q = 2.8f;
    float sweep = 65.0f;
};

class Phaser8 {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const Phaser8Settings& settings);

   private:
    struct Voice {
        FirstAllpass stages[2][8];
        float feedback[2]{};
        float phase = 0.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct FlangerSettings {
    float rate = 0.35f;
    float depth = 45.0f;
    float mix = 35.0f;
    float feedback = 18.0f;
    float ring = 0.0f;
    bool hard = false;
};

class Flanger {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const FlangerSettings& settings);

   private:
    struct Voice {
        DelayLine left;
        DelayLine right;
        Biquad ring[2];
        DcBlock dc[2];
        float phase = 0.0f;
        float lastRingHz = -1.0f;
        int ringCountdown = 0;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct CompressorSettings {
    float thresholdDb = -18.0f;
    float attackMs = 5.0f;
    float releaseMs = 80.0f;
    float ratio = 4.0f;
    float kneeDb = 0.0f;
    float makeupDb = 0.0f;
    float sidechainHz = 100.0f;
    bool sidechain = false;
    bool peak = true;
};

class Compressor {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const CompressorSettings& settings);
    // Detector level and gain reduction at the end of the last block, for the meter.
    void meter(int voice, float& levelDb, float& reductionDb) const noexcept;

   private:
    struct Voice {
        Biquad sidechain[2];
        float envelope = 0.0f;
        float rms = 0.0f;
        float lastSidechain = -1.0f;
        float meterLevel = -80.0f;
        float meterReduction = 0.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct ParametricEqSettings {
    float frequency[4]{120.0f, 400.0f, 1800.0f, 6500.0f};
    float gain[4]{0.0f, 0.0f, 0.0f, 0.0f};
    float q[4]{0.7f, 1.0f, 1.0f, 0.7f};
};

class ParametricEq {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const ParametricEqSettings& settings);

   private:
    struct Voice {
        Biquad bands[2][4];
        float lastF[4]{-1, -1, -1, -1};
        float lastG[4]{};
        float lastQ[4]{};
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct ToneEqSettings {
    float low = 0.0f;
    float mid = 0.0f;
    float high = 0.0f;
};

class ToneEq {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const ToneEqSettings& settings);

   private:
    struct Voice {
        Biquad low[2];
        Biquad mid[2];
        Biquad high[2];
        float lastLow = 100.0f;
        float lastMid = 100.0f;
        float lastHigh = 100.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct DynamicEqSettings {
    float frequency[4]{120.0f, 400.0f, 2000.0f, 6000.0f};
    float q[4]{0.7f, 1.0f, 1.0f, 0.7f};
    float threshold[4]{-18.0f, -18.0f, -18.0f, -18.0f};
    float ratio[4]{2.0f, 2.0f, 2.0f, 2.0f};
};

class DynamicEq {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const DynamicEqSettings& settings);

   private:
    struct Voice {
        Biquad filters[2][4];
        float envelope[4]{};
        float lastF[4]{-1, -1, -1, -1};
        float lastQ[4]{};
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct GateSettings {
    float thresholdDb = -45.0f;
    float attackMs = 2.0f;
    float releaseMs = 80.0f;
    float rangeDb = -60.0f;
    float holdMs = 25.0f;
    float lookaheadMs = 8.0f;
    bool sidechain = false;
    float sidechainHz = 100.0f;
};

class NoiseGate {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const GateSettings& settings);
    // Detector level and how far the gate is pulling down, for the meter.
    void meter(int voice, float& levelDb, float& reductionDb) const noexcept;
    int latencySamples(float lookaheadMs) const;

   private:
    struct Voice {
        DelayLine left;
        DelayLine right;
        Biquad sidechain[2];
        float envelope = 0.0f;
        float gain = 1.0f;
        int hold = 0;
        bool open = false;
        float lastSidechain = -1.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct TunerSettings {
    int mode = 0;
    bool enabled = true;
    float reference = 440.0f;
    bool mute = false;
    int tuning = 0;
};

// Mono: YIN from 25 Hz (low B of a five-string bass) to 1.5 kHz, median of three
// estimates, then a glide on the same note. Poly: a strum, read against the open
// strings of the chosen tuning; each string from its partials that no other string
// shares, from a 0.34 s FFT updated twelve times a second.
class Tuner {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, const float* left, const float* right, int numSamples, const TunerSettings& settings, Fx::TunerSnapshot& snapshot);
    // Open strings of a poly tuning, lowest first, as MIDI notes. At most six are shown.
    static const int* tuningStrings(int tuning, int& count) noexcept;

   private:
    struct Voice {
        PitchTracker tracker;
        std::unique_ptr<juce::dsp::FFT> fft;
        std::vector<float> ring;
        std::vector<float> fftData;
        std::vector<float> window;
        int write = 0;
        int sincePoly = 0;
        int filled = 0;
        float strobe = 0.0f;
        float level = 0.0f;
        float recent[3]{};
        int recentCount = 0;
        float smoothMidi = -1.0f;
        int samplesSinceEstimate = 0;
        float quietSeconds = 0.0f;
        Fx::TunerSnapshot held{};
    };
    double sampleRate = 48000.0;
    float levelCoef = 0.0f;
    std::array<Voice, kVoices> voices;
    void analyseMono(Voice& voice, float period, float confidence, float reference, float seconds, Fx::TunerSnapshot& snapshot);
    void analysePoly(Voice& voice, float reference, int tuning, Fx::TunerSnapshot& snapshot);
    void hold(Voice& voice, float seconds, Fx::TunerSnapshot& snapshot);
};
}  // namespace FxDsp
