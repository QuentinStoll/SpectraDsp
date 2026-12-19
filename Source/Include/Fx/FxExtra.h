#pragma once

#include <JuceHeader.h>

#include <array>
#include <atomic>
#include <vector>

#include "Fx/FxDsp.h"
#include "Fx/LooperTypes.h"

// Tremolo, wah, vibe, analog delay, volume pedal, utility, metronome and looper.
namespace FxDsp {
// Note values shared by the tempo-synced effects: 1/2, 1/4, 1/8, 1/8 triplet, 1/16, 1/16 triplet, dotted 1/8.
inline constexpr const char* kNoteChoices = "1/2|1/4|1/8|1/8T|1/16|1/16T|1/8.";
float noteBeats(int division) noexcept;

// Second-order state-variable filter whose cutoff can move every sample.
struct SweepFilter {
    void set(float hz, float q, double sampleRate) noexcept;
    void clear() noexcept { ic1 = ic2 = 0.0f; }
    // Runs one sample; low, band and high outputs are left in the members.
    void tick(float x) noexcept;
    float g = 0.1f, k = 1.0f, a1 = 1.0f, a2 = 0.0f, a3 = 0.0f;
    float ic1 = 0.0f, ic2 = 0.0f;
    float low = 0.0f, band = 0.0f, high = 0.0f;
};

struct TremoloSettings {
    int mode = 0;  // Classic, Harmonic, Opto, Pan
    float rate = 4.5f;
    float depth = 60.0f;
    float shape = 30.0f;
    bool sync = false;
    int division = 2;
    double bpm = 120.0;
};

class Tremolo {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const TremoloSettings& settings);
    float rateHz(const TremoloSettings& settings) const noexcept;

   private:
    struct Voice {
        double phase = 0.0;
        float ldr = 0.0f;
        Biquad split[2];
        float splitHz = 0.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct WahSettings {
    int mode = 2;  // Pedal, Auto, Envelope
    float position = 50.0f;
    float rate = 1.5f;
    float sensitivity = 55.0f;
    float resonance = 55.0f;
    int model = 0;  // Classic, Vintage, Wide
};

class Wah {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const WahSettings& settings);
    // Where the wah sits now, 0 heel to 1 toe, for the display.
    float position(int voice) const noexcept;

   private:
    struct Voice {
        SweepFilter filter[2];
        Biquad inputHp[2];
        double phase = 0.0;
        float envelope = 0.0f;
        float sweep = 0.5f;
        std::atomic<float> shown{0.5f};
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct VibeSettings {
    int mode = 0;  // Chorus, Vibrato
    float rate = 2.0f;
    float intensity = 70.0f;
    bool sync = false;
    int division = 1;
    double bpm = 120.0;
};

class Vibe {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const VibeSettings& settings);

   private:
    struct Voice {
        FirstAllpass stages[2][4];
        Biquad lowCut[2];
        Biquad highCut[2];
        double phase = 0.0;
        float lamp = 0.0f;
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct AnalogDelaySettings {
    float timeMs = 320.0f;
    bool sync = false;
    int division = 1;
    float feedback = 40.0f;
    float mix = 30.0f;
    float modulation = 25.0f;
    double bpm = 120.0;
    float dryScale = 1.0f;
};

class AnalogDelay {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const AnalogDelaySettings& settings);
    static float effectiveTimeMs(const AnalogDelaySettings& settings) noexcept;
    // Bandwidth of the bucket-brigade line at that delay time: longer is darker.
    static float bandwidthHz(float timeMs) noexcept;

   private:
    struct Voice {
        DelayLine line[2];
        Biquad lowpass[2][2];
        Biquad highpass[2];
        float time = -1.0f;
        float bandwidth = 0.0f;
        double phase[2]{};
        double drift[2]{};
    };
    double sampleRate = 48000.0;
    std::array<Voice, kVoices> voices;
};

struct VolumeSettings {
    float level = 100.0f;
    int taper = 0;  // Audio (log), Linear
    float minimum = 0.0f;
};

class VolumePedal {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const VolumeSettings& settings);
    static float gainFor(const VolumeSettings& settings) noexcept;

   private:
    double sampleRate = 48000.0;
    float smoothing = 0.01f;
    std::array<float, kVoices> gains{};
    std::array<bool, kVoices> primed{};
};

struct UtilitySettings {
    float gainDb = 0.0f;
    float pan = 0.0f;
    float width = 100.0f;
    int invert = 0;  // Off, Left, Right, Both
    bool mono = false;
};

class Utility {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(int voice, float* left, float* right, int numSamples, const UtilitySettings& settings) noexcept;

   private:
    struct Voice {
        float left = 1.0f;
        float right = 1.0f;
        float width = 1.0f;
        bool primed = false;
    };
    float smoothing = 0.01f;
    std::array<Voice, kVoices> voices;
};

struct MetronomeSettings {
    float levelDb = -12.0f;
    int beatsPerBar = 4;
    bool accent = true;
    int sound = 0;  // Click, Beep, Wood
    double bpm = 120.0;
    bool hostBeatValid = false;
    double hostBeat = 0.0;
};

class Metronome {
   public:
    void prepare(double sampleRate, int maxBlock);
    void reset();
    void process(float* left, float* right, int numSamples, const MetronomeSettings& settings);
    // Beat of the bar that last sounded, from 0, and how far into the beat the click is, 0..1.
    int beat() const noexcept { return shownBeat.load(std::memory_order_relaxed); }
    float beatPhase() const noexcept { return shownPhase.load(std::memory_order_relaxed); }

   private:
    void trigger(bool accent, int sound);
    double sampleRate = 48000.0;
    double position = -1.0;
    int lastBeat = -1;
    float envelope = 0.0f;
    float decay = 0.999f;
    float oscPhase = 0.0f;
    float oscStep = 0.0f;
    float oscPhase2 = 0.0f;
    float oscStep2 = 0.0f;
    float noiseMix = 0.0f;
    float clickGain = 1.0f;
    SweepFilter body;
    float bodyMix = 0.0f;
    std::uint32_t noise = 22222u;
    std::atomic<int> shownBeat{0};
    std::atomic<float> shownPhase{0.0f};
};

// One stereo loop of up to a minute. Commands come from the interface or a
// footswitch; every start, stop and seam is crossfaded so the loop never clicks.
// The minute of audio is only allocated once a looper is placed in the chain.
class Looper {
   public:
    ~Looper();
    void prepare(double sampleRate, int maxBlock);
    void reset();
    // Message thread: allocates the loop memory when a looper is in the chain.
    void setWanted(bool wanted);
    // Message thread (interface).
    void command(LooperCommand command) noexcept;
    // Audio thread (a footswitch read from MIDI in the same block).
    void commandNow(LooperCommand command) noexcept;
    void process(float* left, float* right, int numSamples, const LooperSettings& settings);
    void snapshot(LooperSnapshot& out) const noexcept;

   private:
    struct Storage {
        int capacity = 0;
        std::array<std::vector<float>, 2> loop;
        std::array<std::vector<float>, 2> undo;
        std::vector<std::uint16_t> stamp;
        std::vector<float> peaks;
    };
    static constexpr int kPeakBlock = 1024;

    void allocate();
    void apply(LooperCommand command) noexcept;
    void closeRecording() noexcept;
    float sampleAt(int channel, int index) const noexcept;
    float readChannel(int channel, double at) const noexcept;
    void notePeak(int index, float value) noexcept;
    void flushDub(float fbNow, float dubNow) noexcept;
    void continueRestore(int budget) noexcept;
    void publish() noexcept;
    void nextSession() noexcept;

    double sampleRate = 48000.0;
    int fade = 256;
    float rampCoef = 0.01f;
    std::atomic<bool> wanted{false};
    std::unique_ptr<Storage> owned;
    std::atomic<Storage*> live{nullptr};
    std::vector<std::unique_ptr<Storage>> retired;
    Storage* store = nullptr;

    std::array<std::vector<float>, 2> preRoll;
    std::array<std::vector<float>, 2> history;
    int historyWrite = 0;

    LooperState state = LooperState::Empty;
    int length = 0;
    int recorded = 0;
    double position = 0.0;
    int lastIndex = -1;
    float dubSum[2]{};
    int dubCount = 0;
    float playGain = 0.0f;
    float dubGain = 0.0f;
    bool clearing = false;
    std::uint16_t session = 1;
    bool undoReady = false;
    bool restoring = false;
    int restoreAt = 0;
    std::uint16_t restoreSession = 0;

    juce::AbstractFifo fifo{32};
    std::array<int, 32> pending{};
    std::atomic<int> shownState{0};
    std::atomic<int> shownLength{0};
    std::atomic<int> shownCapacity{0};
    std::atomic<float> shownPosition{0.0f};
    std::atomic<bool> shownUndo{false};
    std::array<std::atomic<float>, 128> shownOverview{};
};
}  // namespace FxDsp
