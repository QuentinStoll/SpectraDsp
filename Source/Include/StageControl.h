#pragma once

#include <JuceHeader.h>

#include <array>
#include <atomic>
#include <vector>

// Playing live: a MIDI foot controller drives parameters (an expression pedal on
// the wah, a footswitch on a block), the looper, the tap tempo, the scenes and
// the setlist. The map belongs to the rig, not to a preset, and is saved apart.
namespace StageControl {
enum class Action : int {
    Parameter = 0,  // a knob, or an on/off switch when the parameter is on/off or the mapping toggles
    LooperMain,     // record, play, overdub
    LooperStop,
    LooperUndo,
    LooperClear,
    TapTempo,
    Scene,  // recall one of the preset's scenes
    PresetNext,
    PresetPrevious,
    Program  // internal: a MIDI program change
};

struct Mapping {
    int channel = 0;      // 0: any channel, else 1-16
    int controller = -1;  // CC number 0-127
    Action action = Action::Parameter;
    juce::String parameterId;
    int scene = 0;
    // The pedal's own travel (some send 3 to 124) and the part of the knob it covers.
    int inLow = 0;
    int inHigh = 127;
    float outLow = 0.0f;
    float outHigh = 1.0f;
    // On/off targets: true flips on each press (momentary switch), false follows the
    // switch (latching switch: 127 on, 0 off).
    bool toggle = true;

    juce::ValueTree toTree() const;
    static Mapping fromTree(const juce::ValueTree& tree);
    bool operator==(const Mapping& other) const;
};

// Called from the audio thread while MIDI is read.
struct Listener {
    virtual ~Listener() = default;
    virtual void stageLooper(Action action) = 0;
    virtual void stageTap(double seconds) = 0;
    virtual void stageParameter(int) noexcept {}
};

struct Event {
    Action action = Action::Scene;
    int value = 0;
};

class MidiMap {
   public:
    static constexpr int kCapacity = 64;

    explicit MidiMap(juce::AudioProcessorValueTreeState& apvts);

    // Message thread.
    const std::vector<Mapping>& mappings() const noexcept { return _mappings; }
    void setMappings(std::vector<Mapping> mappings);
    void add(const Mapping& mapping);
    void remove(int index);
    void replace(int index, const Mapping& mapping);
    // The next control moved on the controller is mapped to this target.
    void armLearn(const Mapping& target);
    void cancelLearn() noexcept;
    bool isLearning() const noexcept { return _learning.load(); }
    // True once, when the learned control has been added.
    bool finishLearn();
    // Heel-to-toe calibration of one mapping: move the pedal fully, then stop.
    void startCalibration(int index);
    void stopCalibration();
    int calibratingIndex() const noexcept { return _calibrating; }
    // Events the audio thread posted (scenes, setlist, program changes).
    bool nextEvent(Event& event) noexcept;
    juce::ValueTree toTree() const;
    void fromTree(const juce::ValueTree& tree);
    bool save(const juce::File& file) const;
    void load(const juce::File& file);
    // The last CC seen, for the interface: channel, controller, value; -1 when none yet.
    int lastController() const noexcept { return _lastSeen.load(std::memory_order_relaxed); }

    // Audio thread: reads CC and program changes, acts on parameters, posts the rest.
    void process(const juce::MidiBuffer& midi, int numSamples, double sampleRate, Listener& listener) noexcept;

   private:
    struct Compiled {
        int channel = 0;
        int controller = -1;
        Action action = Action::Parameter;
        juce::RangedAudioParameter* parameter = nullptr;
        bool onOff = false;
        bool toggle = true;
        int inLow = 0;
        int inHigh = 127;
        float outLow = 0.0f;
        float outHigh = 1.0f;
        int scene = 0;
    };
    struct Table {
        std::array<Compiled, kCapacity> entries{};
        int count = 0;
    };

    void publish();
    void post(Action action, int value) noexcept;
    void handleController(int channel, int controller, int value, double seconds, Listener& listener) noexcept;

    juce::AudioProcessorValueTreeState& _apvts;
    std::vector<Mapping> _mappings;
    std::array<Table, 2> _tables;
    std::atomic<int> _active{0};
    std::atomic<int> _inUse{-1};
    std::array<int, kCapacity> _lastValue{};
    int _lastGeneration = -1;
    std::atomic<int> _generation{0};

    std::atomic<bool> _learning{false};
    Mapping _learnTarget;
    std::atomic<int> _learned{-1};
    std::atomic<int> _lastSeen{-1};
    int _calibrating = -1;
    std::atomic<int> _calibrationKey{-1};
    std::atomic<int> _calibrationLow{127};
    std::atomic<int> _calibrationHigh{0};

    std::uint64_t _sampleClock = 0;
    juce::AbstractFifo _fifo{128};
    std::array<Event, 128> _events{};
};

// Tap tempo from timestamps in seconds: the average of the last taps, reset after a pause.
class TapTempo {
   public:
    // Returns the tempo in BPM once two taps are in, else 0.
    double tap(double seconds) noexcept;

   private:
    std::array<double, 5> _taps{};
    int _count = 0;
};
}  // namespace StageControl
