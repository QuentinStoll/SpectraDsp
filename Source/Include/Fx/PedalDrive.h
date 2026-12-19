#pragma once

#include <JuceHeader.h>

// Real-time drive pedals. Each model follows the topology of the circuit it is
// named after: where the signal is filtered, where the diodes clip (in the op-amp
// feedback, which keeps the clean signal under the clipping, or to ground, which
// flattens it), and what the tone control really does. The nonlinear section runs
// at 8x through a polyphase IIR half-band, and every clipper uses first-order
// antiderivative anti-aliasing, so hard clipping stays clean in the highs.
class PedalDrive {
   public:
    // Indices are stored in presets and in the "pedalModel" parameter: append only.
    static constexpr int kScreamer = 0;
    static constexpr int kDistortion = 1;
    static constexpr int kBoost = 2;
    static constexpr int kKlone = 3;
    static constexpr int kBreaker = 4;
    static constexpr int kRodent = 5;
    static constexpr int kMuff = 6;
    static constexpr int kFuzz = 7;
    static constexpr int kTreble = 8;
    static constexpr int kChainsaw = 9;
    static constexpr int kModelCount = 10;

    struct ModelInfo {
        const char* name;
        // What the second knob does on this pedal (Tone, Filter, Treble, Bias...).
        const char* toneLabel;
        // One line on the circuit and the sound, shown under the name.
        const char* character;
    };
    static const ModelInfo& info(int model) noexcept;

    PedalDrive();

    void prepare(double sampleRate, int maxBlock);
    void reset();
    int latencySamples() const noexcept { return latency; }

    // drive 0..10, tone 0..100 (higher is brighter on every model), level in dB.
    void process(float* mono, int numSamples, int model, float drive, float tone, float levelDb);

    // One sample through the anti-aliased clipper; used by the tests.
    enum class Curve { Soft,
                       Tanh,
                       Asymmetric,
                       Hard };
    struct Clipper {
        float process(float x) noexcept;
        void reset() noexcept {
            previous = 0.0f;
            previousIntegral = 0.0;
            primed = false;
        }
        Curve curve = Curve::Tanh;
        float asymmetry = 1.0f;
        float previous = 0.0f;
        double previousIntegral = 0.0;
        bool primed = false;
    };

   private:
    // Topology-preserving one-pole filter, stable when its cutoff moves every sample.
    struct OnePole {
        void set(float hz, double rate) noexcept;
        float lowpass(float x) noexcept {
            const float v = (x - state) * g;
            const float y = v + state;
            state = y + v;
            return y;
        }
        float highpass(float x) noexcept { return x - lowpass(x); }
        void clear() noexcept { state = 0.0f; }
        float g = 0.0f;
        float state = 0.0f;
    };
    // RBJ peaking filter, transposed direct form II.
    struct Peak {
        void set(float hz, float q, float gainDb, double rate) noexcept;
        float process(float x) noexcept {
            const float y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
        void clear() noexcept { z1 = z2 = 0.0f; }
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1 = 0.0f, z2 = 0.0f;
    };

    struct Controls {
        float drive = 0.4f;  // 0..1
        float tone = 0.65f;  // 0..1
    };

    void updateFilters(int model, const Controls& controls);
    float renderSample(int model, float x, const Controls& controls) noexcept;
    void processChunk(float* mono, int numSamples, int model, float drive, float tone, float levelDb);

    juce::dsp::Oversampling<float> oversampler;
    std::array<OnePole, 8> filters;
    std::array<Peak, 3> peaks;
    std::array<Clipper, 3> clippers;
    float gainA = 1.0f;
    float gainB = 1.0f;
    float blend = 0.0f;
    float bias = 0.0f;
    float biasTarget = 0.0f;
    float biasOffset = 0.0f;
    float dcX = 0.0f;
    float dcY = 0.0f;
    float dcCoef = 0.9999f;
    float smoothDrive = 4.0f;
    float smoothTone = 65.0f;
    float smoothLevel = 1.0f;
    // A model change fades out, resets the circuit, and fades back in.
    int activeModel = 0;
    int pendingModel = -1;
    float switchGain = 1.0f;
    double sampleRate = 48000.0;
    double upRate = 192000.0;
    int latency = 0;
    int preparedBlock = 0;
    bool ready = false;
};
