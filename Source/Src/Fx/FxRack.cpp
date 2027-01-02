#include "Fx/FxRack.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <unordered_map>

#include "Fx/FxCatalog.h"
#include "Fx/FxDsp.h"
#include "Fx/FxExtra.h"

namespace Fx {
namespace {
struct Seqlock {
    std::atomic<std::uint32_t> sequence{0};
    TunerSnapshot data{};

    void publish(const TunerSnapshot& snapshot) noexcept {
        sequence.fetch_add(1, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_release);
        data = snapshot;
        std::atomic_thread_fence(std::memory_order_release);
        sequence.fetch_add(1, std::memory_order_relaxed);
    }

    bool read(TunerSnapshot& snapshot) const noexcept {
        for (int attempt = 0; attempt < 4; ++attempt) {
            const auto first = sequence.load(std::memory_order_acquire);
            if ((first & 1u) != 0u) {
                continue;
            }
            snapshot = data;
            std::atomic_thread_fence(std::memory_order_acquire);
            if (sequence.load(std::memory_order_relaxed) == first) {
                return true;
            }
        }
        return false;
    }
};
}  // namespace

struct FxRack::Impl {
    // A knob moving in the UI or in host automation reaches the DSP as one value per
    // host block. Stepping filters, delay reads or gains at that rate clicks, so a
    // float parameter glides to its target, and the block is cut into short steps
    // while it does. A mode, a switch or a latency changes behind a short fade.
    static constexpr int kFineStep = 4;
    static constexpr float kGlideSeconds = 0.03f;
    static constexpr int kStages = 48;
    static constexpr size_t kStageVoices = static_cast<size_t>(kStages) * FxDsp::kVoices;

    struct Slot {
        std::atomic<float>* raw = nullptr;
        ParamType type = ParamType::Float;
        float span = 1.0f;
        bool latency = false;
        bool bypass = false;
    };

    explicit Impl(juce::AudioProcessorValueTreeState& state)
        : apvts(state) {
        for (int index = 0; index < moduleCount(); ++index) {
            const auto& module = moduleAt(index);
            auto& indices = moduleSlots[(size_t)juce::jlimit(0, kStages - 1, (int)module.stage)];
            for (int param = 0; param < module.paramCount; ++param) {
                const auto& spec = module.params[param];
                Slot slot;
                slot.raw = apvts.getRawParameterValue(spec.id);
                slot.type = spec.type;
                slot.span = juce::jmax(1.0e-6f, spec.maximum - spec.minimum);
                const juce::String id(spec.id);
                // Latencies, and the reverse delay's loop length, change behind a short fade.
                slot.latency = id == "harmLatency" || id == "dropLatency" || id == "ngtLook" || id == "revdTime";
                slot.bypass = param == 0;
                lookup[spec.id] = (int)slots.size();
                indices.push_back((int)slots.size());
                values[spec.id] = slot.raw;
                slots.push_back(slot);
            }
        }
        for (auto& set : live) {
            set.assign(slots.size(), 0.0f);
        }
        for (auto& set : primed) {
            set.assign(slots.size(), 0);
        }
        for (auto& set : switchSeen) {
            set.assign(slots.size(), 0.0f);
        }
        for (auto& set : switchStable) {
            set.assign(slots.size(), 0);
        }
    }

    float raw(int slot) const noexcept {
        const auto* value = slots[(size_t)slot].raw;
        return value != nullptr ? value->load(std::memory_order_relaxed) : 0.0f;
    }

    // Value handed to the DSP for the instance being processed.
    float val(const char* id, float fallback) const {
        const auto it = lookup.find(id);
        if (it == lookup.end() || slots[(size_t)it->second].raw == nullptr) {
            return fallback;
        }
        const auto& set = live[(size_t)activeInstance];
        return primed[(size_t)activeInstance][(size_t)it->second] != 0 ? set[(size_t)it->second] : raw(it->second);
    }

    bool flag(const char* id) const { return val(id, 1.0f) > 0.5f; }

    static bool switched(const Slot& slot) noexcept { return slot.type != ParamType::Float || slot.latency; }

    // True while a float still glides, so the caller should process in short steps.
    bool gliding(SignalChain::Stage stage, int instance) const {
        const auto& set = live[(size_t)instance];
        const auto& ready = primed[(size_t)instance];
        for (const int index : moduleSlots[(size_t)stage]) {
            const auto& slot = slots[(size_t)index];
            if (slot.bypass || switched(slot) || slot.raw == nullptr) {
                continue;
            }
            if (ready[(size_t)index] == 0 || set[(size_t)index] != raw(index)) {
                return true;
            }
        }
        return false;
    }

    void glide(SignalChain::Stage stage, int instance, int samples) {
        auto& set = live[(size_t)instance];
        auto& ready = primed[(size_t)instance];
        const float coef = 1.0f - std::exp(-(float)samples / (kGlideSeconds * (float)sampleRate));
        for (const int index : moduleSlots[(size_t)stage]) {
            const auto& slot = slots[(size_t)index];
            if (slot.bypass || slot.raw == nullptr) {
                continue;
            }
            const float target = raw(index);
            if (ready[(size_t)index] == 0) {
                set[(size_t)index] = target;
                ready[(size_t)index] = 1;
                continue;
            }
            if (switched(slot)) {
                continue;
            }
            float& value = set[(size_t)index];
            value += coef * (target - value);
            if (std::abs(target - value) <= slot.span * 1.0e-5f) {
                value = target;
            }
        }
    }

    // A latency or loop length moves only once the knob has rested for 60 ms, so
    // turning it gives one fade, not a fade per block.
    void trackSwitches(SignalChain::Stage stage, int instance, int samples) {
        auto& seen = switchSeen[(size_t)instance];
        auto& stable = switchStable[(size_t)instance];
        for (const int index : moduleSlots[(size_t)stage]) {
            const auto& slot = slots[(size_t)index];
            if (!slot.latency || slot.raw == nullptr) {
                continue;
            }
            const float now = raw(index);
            if (now != seen[(size_t)index]) {
                seen[(size_t)index] = now;
                stable[(size_t)index] = 0;
            } else {
                stable[(size_t)index] = juce::jmin(stable[(size_t)index] + samples, 1 << 28);
            }
        }
    }

    // A switch parameter waits for the output to fade to dry, then takes its new value.
    bool switchPending(SignalChain::Stage stage, int instance) const {
        const auto& set = live[(size_t)instance];
        const auto& ready = primed[(size_t)instance];
        const int rest = (int)(0.06 * sampleRate);
        for (const int index : moduleSlots[(size_t)stage]) {
            const auto& slot = slots[(size_t)index];
            if (!slot.bypass && switched(slot) && slot.raw != nullptr && ready[(size_t)index] != 0 && set[(size_t)index] != raw(index) && (!slot.latency || switchStable[(size_t)instance][(size_t)index] >= rest)) {
                return true;
            }
        }
        return false;
    }

    // Host-facing reads (latency, tail, bypass) use the parameter as the user set it.
    float get(const char* id, float fallback) const {
        const auto it = values.find(id);
        if (it == values.end() || it->second == nullptr) {
            return fallback;
        }
        return it->second->load(std::memory_order_relaxed);
    }

    bool enabled(const char* id) const noexcept { return get(id, 1.0f) > 0.5f; }

    void applySwitches(SignalChain::Stage stage, int instance) {
        auto& set = live[(size_t)instance];
        for (const int index : moduleSlots[(size_t)stage]) {
            const auto& slot = slots[(size_t)index];
            if (!slot.bypass && switched(slot) && slot.raw != nullptr) {
                set[(size_t)index] = raw(index);
            }
        }
    }

    juce::AudioProcessorValueTreeState& apvts;
    // Both maps refer to parameter IDs in the static FX catalog.
    std::unordered_map<std::string_view, std::atomic<float>*> values;
    std::vector<Slot> slots;
    std::unordered_map<std::string_view, int> lookup;
    std::array<std::vector<int>, kStages> moduleSlots;
    std::array<std::vector<float>, FxDsp::kVoices> live;
    std::array<std::vector<char>, FxDsp::kVoices> primed;
    std::array<std::vector<float>, FxDsp::kVoices> switchSeen;
    std::array<std::vector<int>, FxDsp::kVoices> switchStable;
    std::array<bool, kStageVoices> switching{};
    std::array<float, FxDsp::kVoices> tunerGain{1.0f, 1.0f, 1.0f, 1.0f};
    std::array<std::atomic<float>, kStages> meterLevel{};
    std::array<std::atomic<float>, kStages> meterReduction{};
    // Delays and reverbs keep ringing when switched off: their input fades, their tail plays out.
    std::array<float, kStageVoices> trailFeed{};
    std::array<float, kStageVoices> trailDry{};
    std::array<int, kStageVoices> trailQuiet{};

    static const char* trailMixId(SignalChain::Stage stage) noexcept {
        switch (stage) {
            case SignalChain::Stage::ReverbPlate:
                return "plateMix";
            case SignalChain::Stage::ReverbHall:
                return "hallMix";
            case SignalChain::Stage::ReverbShimmer:
                return "shimMix";
            case SignalChain::Stage::ReverbSpring:
                return "springMix";
            case SignalChain::Stage::ReverbGranular:
                return "grainMix";
            case SignalChain::Stage::DelayTape:
                return "tapeMix";
            case SignalChain::Stage::DelayPingPong:
                return "pingMix";
            case SignalChain::Stage::DelayDark:
                return "darkMix";
            case SignalChain::Stage::DelayReverse:
                return "revdMix";
            case SignalChain::Stage::DelayAnalog:
                return "bbdMix";
            default:
                return nullptr;
        }
    }
    int activeInstance = 0;
    FxDsp::Harmonizer harmonizer;
    FxDsp::Octaver octaver;
    FxDsp::PlateReverb plate;
    FxDsp::HallReverb hall;
    FxDsp::ShimmerReverb shimmer;
    FxDsp::SpringReverb spring;
    FxDsp::GranularReverb granular;
    FxDsp::TapeDelay tape;
    FxDsp::PingPongDelay ping;
    FxDsp::DarkDelay dark;
    FxDsp::ReverseDelay reverse;
    FxDsp::DropPitch drop;
    FxDsp::EnsembleChorus ensemble;
    FxDsp::LeadChorus lead;
    FxDsp::Phaser4 phaser4;
    FxDsp::Phaser8 phaser8;
    FxDsp::Flanger flangerSubtle;
    FxDsp::Flanger flangerHard;
    FxDsp::Compressor compBlack;
    FxDsp::Compressor compBrutal;
    FxDsp::Compressor compClear;
    FxDsp::ParametricEq parametric;
    FxDsp::ToneEq tone;
    FxDsp::DynamicEq dynamic;
    FxDsp::NoiseGate gate;
    FxDsp::Tuner tuner;
    FxDsp::Tremolo tremolo;
    FxDsp::Wah wah;
    FxDsp::Vibe vibe;
    FxDsp::AnalogDelay analog;
    FxDsp::VolumePedal volume;
    FxDsp::Utility utility;
    FxDsp::Metronome metronome;
    FxDsp::Looper looper;
    bool beatValid = false;
    double beat = 0.0;
    float* sendLeft = nullptr;
    float* sendRight = nullptr;
    const float* returnLeft = nullptr;
    const float* returnRight = nullptr;
    int ioSamples = 0;
    float sendPeak = 0.0f;
    float returnPeak = 0.0f;
    Seqlock tunerLock;
    struct Lane {
        std::vector<float> dryLeft;
        std::vector<float> dryRight;
        std::vector<float> scratch;
        std::vector<float> feed;
    };

    std::array<float, kStageVoices> wetMix{};
    std::array<Lane, 2> lanes{};
    double sampleRate = 48000.0;
    double bpm = 120.0;
    int capacity = 0;
    float bypassCoef = 0.1f;
    float switchCoef = 0.02f;

    void blend(size_t slot, float* left, float* right, int numSamples, bool enabledNow, Lane& lane) {
        float mix = slot < wetMix.size() ? wetMix[slot] : (enabledNow ? 1.0f : 0.0f);
        const bool fading = slot < switching.size() && switching[slot];
        const float target = enabledNow && !fading ? 1.0f : 0.0f;
        // Switching off is quick; a setting change fades out and back in over 10 ms.
        const float coef = enabledNow ? switchCoef : bypassCoef;
        for (int sample = 0; sample < numSamples; ++sample) {
            mix += coef * (target - mix);
            left[sample] = lane.dryLeft[(size_t)sample] + (left[sample] - lane.dryLeft[(size_t)sample]) * mix;
            right[sample] = lane.dryRight[(size_t)sample] + (right[sample] - lane.dryRight[(size_t)sample]) * mix;
        }
        if (slot < wetMix.size()) {
            wetMix[slot] = mix;
        }
    }
};

FxRack::FxRack(juce::AudioProcessorValueTreeState& apvts)
    : _impl(std::make_unique<Impl>(apvts)) {}

FxRack::~FxRack() = default;

void FxRack::prepare(double sampleRate, int maxBlock) {
    _impl->sampleRate = juce::jmax(8000.0, sampleRate);
    _impl->capacity = juce::jmax(1, maxBlock);
    for (auto& lane : _impl->lanes) {
        lane.dryLeft.assign((size_t)_impl->capacity, 0.0f);
        lane.dryRight.assign((size_t)_impl->capacity, 0.0f);
        lane.scratch.assign((size_t)_impl->capacity, 0.0f);
        lane.feed.assign((size_t)_impl->capacity, 0.0f);
    }
    _impl->bypassCoef = 1.0f - std::exp(-1.0f / (0.002f * (float)_impl->sampleRate));
    _impl->switchCoef = 1.0f - std::exp(-1.0f / (0.01f * (float)_impl->sampleRate));
    _impl->harmonizer.prepare(_impl->sampleRate, maxBlock);
    _impl->octaver.prepare(_impl->sampleRate, maxBlock);
    _impl->plate.prepare(_impl->sampleRate, maxBlock);
    _impl->hall.prepare(_impl->sampleRate, maxBlock);
    _impl->shimmer.prepare(_impl->sampleRate, maxBlock);
    _impl->spring.prepare(_impl->sampleRate, maxBlock);
    _impl->granular.prepare(_impl->sampleRate, maxBlock);
    _impl->tape.prepare(_impl->sampleRate, maxBlock);
    _impl->ping.prepare(_impl->sampleRate, maxBlock);
    _impl->dark.prepare(_impl->sampleRate, maxBlock);
    _impl->reverse.prepare(_impl->sampleRate, maxBlock);
    _impl->drop.prepare(_impl->sampleRate, maxBlock);
    _impl->ensemble.prepare(_impl->sampleRate, maxBlock);
    _impl->lead.prepare(_impl->sampleRate, maxBlock);
    _impl->phaser4.prepare(_impl->sampleRate, maxBlock);
    _impl->phaser8.prepare(_impl->sampleRate, maxBlock);
    _impl->flangerSubtle.prepare(_impl->sampleRate, maxBlock);
    _impl->flangerHard.prepare(_impl->sampleRate, maxBlock);
    _impl->compBlack.prepare(_impl->sampleRate, maxBlock);
    _impl->compBrutal.prepare(_impl->sampleRate, maxBlock);
    _impl->compClear.prepare(_impl->sampleRate, maxBlock);
    _impl->parametric.prepare(_impl->sampleRate, maxBlock);
    _impl->tone.prepare(_impl->sampleRate, maxBlock);
    _impl->dynamic.prepare(_impl->sampleRate, maxBlock);
    _impl->gate.prepare(_impl->sampleRate, maxBlock);
    _impl->tuner.prepare(_impl->sampleRate, maxBlock);
    _impl->tremolo.prepare(_impl->sampleRate, maxBlock);
    _impl->wah.prepare(_impl->sampleRate, maxBlock);
    _impl->vibe.prepare(_impl->sampleRate, maxBlock);
    _impl->analog.prepare(_impl->sampleRate, maxBlock);
    _impl->volume.prepare(_impl->sampleRate, maxBlock);
    _impl->utility.prepare(_impl->sampleRate, maxBlock);
    _impl->metronome.prepare(_impl->sampleRate, maxBlock);
    _impl->looper.prepare(_impl->sampleRate, maxBlock);
    reset();
}

void FxRack::reset() {
    for (auto& value : _impl->meterLevel) {
        value.store(-80.0f, std::memory_order_relaxed);
    }
    _impl->wetMix.fill(1.0f);
    _impl->trailFeed.fill(1.0f);
    _impl->trailQuiet.fill(0);
    _impl->trailDry.fill(0.0f);
    _impl->switching.fill(false);
    for (auto& set : _impl->primed) {
        std::fill(set.begin(), set.end(), 0);
    }
}

void FxRack::setTempo(double bpm) noexcept {
    if (bpm > 1.0) {
        _impl->bpm = bpm;
    }
}

void FxRack::setFxLoopIo(float* sendLeft, float* sendRight, const float* returnLeft, const float* returnRight, int numSamples) noexcept {
    _impl->sendLeft = sendLeft;
    _impl->sendRight = sendRight;
    _impl->returnLeft = returnLeft;
    _impl->returnRight = returnRight != nullptr ? returnRight : returnLeft;
    _impl->ioSamples = numSamples;
}

void FxRack::setBeatPosition(bool valid, double beat) noexcept {
    _impl->beatValid = valid;
    _impl->beat = beat;
}

double FxRack::tempo() const noexcept {
    return _impl->bpm;
}

void FxRack::setLooperWanted(bool wanted) {
    _impl->looper.setWanted(wanted);
}

void FxRack::looperCommand(FxDsp::LooperCommand command) noexcept {
    _impl->looper.command(command);
}

void FxRack::looperCommandNow(FxDsp::LooperCommand command) noexcept {
    _impl->looper.commandNow(command);
}

void FxRack::readLooper(FxDsp::LooperSnapshot& snapshot) const noexcept {
    _impl->looper.snapshot(snapshot);
}

int FxRack::latencySamplesFor(SignalChain::Stage stage) const {
    if (!_impl->enabled(moduleFor(stage) != nullptr ? moduleFor(stage)->bypassId() : "")) {
        return 0;
    }
    switch (stage) {
        case SignalChain::Stage::PitchHarmonizer:
            return _impl->harmonizer.latencySamples(_impl->get("harmLatency", 22.0f));
        case SignalChain::Stage::PitchDrop:
            return _impl->drop.latencySamples(_impl->get("dropLatency", 20.0f));
        case SignalChain::Stage::NoiseGate:
            return _impl->gate.latencySamples(_impl->get("ngtLook", 8.0f));
        default:
            return 0;
    }
}

double FxRack::tailSecondsFor(SignalChain::Stage stage) const {
    if (moduleFor(stage) == nullptr || !_impl->enabled(moduleFor(stage)->bypassId())) {
        return 0.0;
    }
    switch (stage) {
        case SignalChain::Stage::ReverbPlate:
            return _impl->get("plateDecay", 1.4f);
        case SignalChain::Stage::ReverbHall:
            return _impl->get("hallDecay", 3.6f);
        case SignalChain::Stage::ReverbShimmer:
            return _impl->get("shimDecay", 4.5f);
        case SignalChain::Stage::ReverbSpring:
            return _impl->get("springDecay", 1.1f);
        case SignalChain::Stage::ReverbGranular:
            return 8.0;
        case SignalChain::Stage::DelayTape:
        case SignalChain::Stage::DelayPingPong:
            return 1.5;
        case SignalChain::Stage::DelayDark:
            return 4.0;
        case SignalChain::Stage::DelayReverse:
            return 2.5;
        case SignalChain::Stage::DelayAnalog:
            return 2.0 + 4.0 * juce::jlimit(0.0, 1.0, (double)_impl->get("bbdFb", 40.0f) / 110.0);
        default:
            return 0.0;
    }
}

bool FxRack::readTuner(TunerSnapshot& snapshot) const {
    return _impl->tunerLock.read(snapshot);
}

bool FxRack::readMeter(SignalChain::Stage stage, float& levelDb, float& reductionDb) const {
    const auto index = (size_t)juce::jlimit(0, Impl::kStages - 1, (int)stage);
    levelDb = _impl->meterLevel[index].load(std::memory_order_relaxed);
    reductionDb = _impl->meterReduction[index].load(std::memory_order_relaxed);
    return levelDb > -79.0f;
}

void FxRack::process(SignalChain::Stage stage,
                     int instance,
                     float* left,
                     float* right,
                     int numSamples,
                     bool enabled,
                     const float* monitorLeft,
                     const float* monitorRight,
                     int laneIndex) {
    if (left == nullptr || numSamples <= 0 || moduleFor(stage) == nullptr) {
        return;
    }
    if (instance < 0 || instance >= FxDsp::kVoices || _impl->capacity <= 0) {
        return;
    }

    auto& lane = _impl->lanes[static_cast<size_t>(juce::jlimit(0, 1, laneIndex))];
    const bool mono = right == nullptr || right == left;
    int offset = 0;
    while (offset < numSamples) {
        const int count = juce::jmin(_impl->capacity, numSamples - offset);
        float* sliceL = left + offset;
        float* sliceR = mono ? lane.scratch.data() : right + offset;
        if (mono) {
            std::copy(sliceL, sliceL + count, sliceR);
        }
        const bool active = enabled && _impl->enabled(moduleFor(stage)->bypassId());
        const auto mixIndex = (size_t)stage * (size_t)FxDsp::kVoices + (size_t)instance;
        const float mix = mixIndex < _impl->wetMix.size() ? _impl->wetMix[mixIndex] : (active ? 1.0f : 0.0f);
        const char* trailMix = Impl::trailMixId(stage);
        const bool trail = trailMix != nullptr && mixIndex < _impl->trailFeed.size();
        // A switched-off delay or reverb is skipped once its input has faded and its tail is silent.
        const bool idle = trail ? (!active && _impl->trailFeed[mixIndex] <= 0.0008f && _impl->trailQuiet[mixIndex] > (int)(_impl->sampleRate * 0.25))
                                : (!active && mix <= 0.0008f);
        if (idle) {
            if (mono) {
                std::copy(sliceR, sliceR + count, sliceL);
            }
            offset += count;
            continue;
        }

        std::copy(sliceL, sliceL + count, lane.dryLeft.begin());
        std::copy(sliceR, sliceR + count, lane.dryRight.begin());
        auto& fx = *_impl;
        fx.activeInstance = instance;
        fx.trackSwitches(stage, instance, count);
        if (stage == SignalChain::Stage::Tuner) {
            fx.applySwitches(stage, instance);
        } else if (mixIndex < fx.switching.size()) {
            if (fx.switching[mixIndex] && mix <= 0.0008f) {
                fx.applySwitches(stage, instance);
                fx.switching[mixIndex] = false;
            } else if (!fx.switching[mixIndex] && fx.switchPending(stage, instance)) {
                if (mix <= 0.0008f) {
                    fx.applySwitches(stage, instance);
                } else {
                    fx.switching[mixIndex] = true;
                }
            }
        }
        if (trail) {
            float feed = fx.trailFeed[mixIndex];
            const float target = active ? 1.0f : 0.0f;
            for (int sample = 0; sample < count; ++sample) {
                feed += fx.bypassCoef * (target - feed);
                lane.feed[(size_t)sample] = feed;
                sliceL[sample] *= feed;
                sliceR[sample] *= feed;
            }
            fx.trailFeed[mixIndex] = feed;
        }
        const float dryScale = trail ? 0.0f : 1.0f;
        int done = 0;
        while (done < count) {
            const int step = fx.gliding(stage, instance) ? juce::jmin(Impl::kFineStep, count - done) : count - done;
            fx.glide(stage, instance, step);
            float* stepL = sliceL + done;
            float* stepR = sliceR + done;
            switch (stage) {
                case SignalChain::Stage::PitchHarmonizer:
                    fx.harmonizer.process(instance, stepL, stepR, step,
                                          {(int)fx.val("harmMode", 1.0f), fx.val("harmInterval", 0.0f), fx.val("harmMix", 50.0f),
                                           fx.val("harmLatency", 22.0f), fx.flag("harmFormant")});
                    break;
                case SignalChain::Stage::PitchDrop:
                    fx.drop.process(instance, stepL, stepR, step,
                                    {fx.val("dropSemi", -2.0f), fx.val("dropMix", 100.0f), fx.val("dropLatency", 20.0f)});
                    break;
                case SignalChain::Stage::PitchOctaver:
                    fx.octaver.process(instance, stepL, stepR, step,
                                       {(int)fx.val("octMode", 2.0f), fx.val("octMix1", 55.0f), fx.val("octMix2", 30.0f),
                                        fx.val("octHp", 90.0f), fx.val("octTrigger", 35.0f)});
                    break;
                case SignalChain::Stage::ReverbPlate:
                    fx.plate.process(instance, stepL, stepR, step,
                                     {fx.val("plateDecay", 1.4f), fx.val("platePre", 8.0f), fx.val("plateMix", 22.0f),
                                      fx.val("plateDamp", 35.0f), fx.val("plateTone", 62.0f), dryScale});
                    break;
                case SignalChain::Stage::ReverbHall:
                    fx.hall.process(instance, stepL, stepR, step,
                                    {fx.val("hallDecay", 3.6f), fx.val("hallPre", 18.0f), fx.val("hallWidth", 70.0f),
                                     fx.val("hallSize", 55.0f), fx.val("hallTone", 48.0f), fx.val("hallMix", 24.0f), dryScale});
                    break;
                case SignalChain::Stage::ReverbShimmer:
                    fx.shimmer.process(instance, stepL, stepR, step,
                                       {fx.val("shimDecay", 4.5f), fx.val("shimMix", 28.0f), (int)fx.val("shimPitch", 0.0f),
                                        fx.val("shimAmount", 45.0f), fx.val("shimDamp", 40.0f), dryScale});
                    break;
                case SignalChain::Stage::ReverbSpring:
                    fx.spring.process(instance, stepL, stepR, step,
                                      {fx.val("springDecay", 1.1f), fx.val("springMix", 28.0f), fx.val("springBoing", 45.0f),
                                       fx.val("springDamp", 55.0f), dryScale});
                    break;
                case SignalChain::Stage::ReverbGranular:
                    fx.granular.process(instance, stepL, stepR, step,
                                        {fx.val("grainSize", 140.0f), fx.val("grainDensity", 12.0f), fx.val("grainFeedback", 62.0f),
                                         fx.val("grainDiffuse", 70.0f), fx.val("grainTone", 40.0f), fx.val("grainMix", 30.0f), dryScale});
                    break;
                case SignalChain::Stage::DelayTape:
                    fx.tape.process(instance, stepL, stepR, step,
                                    {fx.val("tapeTime", 120.0f), fx.val("tapeFb", 35.0f), fx.val("tapeMix", 28.0f),
                                     fx.val("tapeWow", 30.0f), fx.val("tapeSat", 28.0f), fx.val("tapeTone", 45.0f), dryScale});
                    break;
                case SignalChain::Stage::DelayPingPong:
                    fx.ping.process(instance, stepL, stepR, step,
                                    {fx.val("pingTime", 375.0f), fx.flag("pingSync"), (int)fx.val("pingDiv", 3.0f),
                                     fx.val("pingFb", 35.0f), fx.val("pingMix", 28.0f), fx.val("pingDepth", 100.0f),
                                     fx.val("pingHp", 80.0f), fx.val("pingLp", 9000.0f), fx.bpm, dryScale});
                    break;
                case SignalChain::Stage::DelayDark:
                    fx.dark.process(instance, stepL, stepR, step,
                                    {fx.val("darkTime", 480.0f), fx.val("darkFb", 72.0f), fx.val("darkAmount", 65.0f),
                                     fx.val("darkMix", 30.0f), fx.val("darkTone", 35.0f), dryScale});
                    break;
                case SignalChain::Stage::DelayReverse:
                    fx.reverse.process(instance, stepL, stepR, step,
                                       {fx.val("revdTime", 600.0f), (int)fx.val("revdMode", 1.0f), fx.val("revdFb", 45.0f),
                                        fx.val("revdMix", 40.0f), fx.val("revdTone", 50.0f), dryScale});
                    break;
                case SignalChain::Stage::ChorusEnsemble:
                    fx.ensemble.process(instance, stepL, stepR, step,
                                        {fx.val("ensRate", 0.6f), fx.val("ensDepth", 35.0f), fx.val("ensMix", 40.0f),
                                         fx.val("ensWidth", 75.0f)});
                    break;
                case SignalChain::Stage::ChorusLead:
                    fx.lead.process(instance, stepL, stepR, step,
                                    {fx.val("cmodRate", 2.4f), fx.val("cmodDepth", 55.0f), fx.val("cmodMix", 45.0f),
                                     fx.val("cmodVibe", 30.0f)});
                    break;
                case SignalChain::Stage::Phaser4:
                    fx.phaser4.process(instance, stepL, stepR, step,
                                       {fx.val("ph4Rate", 0.4f), fx.val("ph4Depth", 60.0f), fx.val("ph4Mix", 50.0f),
                                        fx.val("ph4Center", 900.0f)});
                    break;
                case SignalChain::Stage::Phaser8:
                    fx.phaser8.process(instance, stepL, stepR, step,
                                       {fx.val("ph8Rate", 1.2f), fx.val("ph8Depth", 70.0f), fx.val("ph8Mix", 55.0f),
                                        fx.val("ph8Q", 2.8f), fx.val("ph8Sweep", 65.0f)});
                    break;
                case SignalChain::Stage::FlangerSubtle:
                    fx.flangerSubtle.process(instance, stepL, stepR, step,
                                             {fx.val("flsRate", 0.35f), fx.val("flsDepth", 45.0f), fx.val("flsMix", 35.0f),
                                              fx.val("flsFb", 18.0f), 0.0f, false});
                    break;
                case SignalChain::Stage::FlangerHard:
                    fx.flangerHard.process(instance, stepL, stepR, step,
                                           {fx.val("flhRate", 2.8f), fx.val("flhDepth", 70.0f), fx.val("flhMix", 45.0f),
                                            fx.val("flhFb", 62.0f), fx.val("flhRing", 40.0f), true});
                    break;
                case SignalChain::Stage::CompBlack:
                    fx.compBlack.process(instance, stepL, stepR, step,
                                         {fx.val("cbmThr", -18.0f), fx.val("cbmAtk", 3.0f), fx.val("cbmRel", 90.0f),
                                          fx.val("cbmRatio", 6.0f), fx.val("cbmKnee", 1.0f), fx.val("cbmMake", 0.0f),
                                          fx.val("cbmSc", 100.0f), true, true});
                    break;
                case SignalChain::Stage::CompBrutal:
                    fx.compBrutal.process(instance, stepL, stepR, step,
                                          {fx.val("cbrThr", -16.0f), fx.val("cbrAtk", 22.0f), fx.val("cbrRel", 45.0f),
                                           fx.val("cbrRatio", 12.0f), 0.0f, fx.val("cbrMake", 0.0f), 100.0f, false, true});
                    break;
                case SignalChain::Stage::CompClear:
                    fx.compClear.process(instance, stepL, stepR, step,
                                         {fx.val("cgnThr", -20.0f), fx.val("cgnAtk", 15.0f), fx.val("cgnRel", 160.0f),
                                          fx.val("cgnRatio", 2.5f), fx.val("cgnKnee", 10.0f), fx.val("cgnMake", 0.0f),
                                          100.0f, false, false});
                    break;
                case SignalChain::Stage::EqParametric: {
                    FxDsp::ParametricEqSettings eq;
                    const char* freq[4] = {"eqp1F", "eqp2F", "eqp3F", "eqp4F"};
                    const char* gain[4] = {"eqp1G", "eqp2G", "eqp3G", "eqp4G"};
                    const char* q[4] = {"eqp1Q", "eqp2Q", "eqp3Q", "eqp4Q"};
                    for (int band = 0; band < 4; ++band) {
                        eq.frequency[band] = fx.val(freq[band], eq.frequency[band]);
                        eq.gain[band] = fx.val(gain[band], 0.0f);
                        eq.q[band] = fx.val(q[band], eq.q[band]);
                    }
                    fx.parametric.process(instance, stepL, stepR, step, eq);
                    break;
                }
                case SignalChain::Stage::EqTone:
                    fx.tone.process(instance, stepL, stepR, step,
                                    {fx.val("eqtLow", 0.0f), fx.val("eqtMid", 0.0f), fx.val("eqtHigh", 0.0f)});
                    break;
                case SignalChain::Stage::EqDynamic: {
                    FxDsp::DynamicEqSettings eq;
                    const char* freq[4] = {"dyn1F", "dyn2F", "dyn3F", "dyn4F"};
                    const char* q[4] = {"dyn1Q", "dyn2Q", "dyn3Q", "dyn4Q"};
                    const char* thr[4] = {"dyn1Thr", "dyn2Thr", "dyn3Thr", "dyn4Thr"};
                    const char* ratio[4] = {"dyn1Ratio", "dyn2Ratio", "dyn3Ratio", "dyn4Ratio"};
                    for (int band = 0; band < 4; ++band) {
                        eq.frequency[band] = fx.val(freq[band], eq.frequency[band]);
                        eq.q[band] = fx.val(q[band], eq.q[band]);
                        eq.threshold[band] = fx.val(thr[band], eq.threshold[band]);
                        eq.ratio[band] = fx.val(ratio[band], eq.ratio[band]);
                    }
                    fx.dynamic.process(instance, stepL, stepR, step, eq);
                    break;
                }
                case SignalChain::Stage::NoiseGate:
                    fx.gate.process(instance, stepL, stepR, step,
                                    {fx.val("ngtThr", -45.0f), fx.val("ngtAtk", 2.0f), fx.val("ngtRel", 80.0f),
                                     fx.val("ngtRange", -60.0f), fx.val("ngtHold", 25.0f), fx.val("ngtLook", 8.0f),
                                     fx.flag("ngtScOn"), fx.val("ngtSc", 100.0f)});
                    break;
                case SignalChain::Stage::Tremolo:
                    fx.tremolo.process(instance, stepL, stepR, step,
                                       {(int)fx.val("tremMode", 0.0f), fx.val("tremRate", 4.5f), fx.val("tremDepth", 60.0f),
                                        fx.val("tremShape", 30.0f), fx.flag("tremSync"), (int)fx.val("tremDiv", 2.0f), fx.bpm});
                    break;
                case SignalChain::Stage::Wah:
                    fx.wah.process(instance, stepL, stepR, step,
                                   {(int)fx.val("wahMode", 2.0f), fx.val("wahPos", 50.0f), fx.val("wahRate", 1.5f),
                                    fx.val("wahSens", 55.0f), fx.val("wahRes", 55.0f), (int)fx.val("wahModel", 0.0f)});
                    break;
                case SignalChain::Stage::Vibe:
                    fx.vibe.process(instance, stepL, stepR, step,
                                    {(int)fx.val("vibeMode", 0.0f), fx.val("vibeRate", 2.0f), fx.val("vibeInt", 70.0f),
                                     fx.flag("vibeSync"), (int)fx.val("vibeDiv", 1.0f), fx.bpm});
                    break;
                case SignalChain::Stage::DelayAnalog:
                    fx.analog.process(instance, stepL, stepR, step,
                                      {fx.val("bbdTime", 320.0f), fx.flag("bbdSync"), (int)fx.val("bbdDiv", 1.0f),
                                       fx.val("bbdFb", 40.0f), fx.val("bbdMix", 30.0f), fx.val("bbdMod", 25.0f), fx.bpm, dryScale});
                    break;
                case SignalChain::Stage::Volume:
                    fx.volume.process(instance, stepL, stepR, step,
                                      {fx.val("volLevel", 100.0f), (int)fx.val("volTaper", 0.0f), fx.val("volMin", 0.0f)});
                    break;
                case SignalChain::Stage::Utility:
                    fx.utility.process(instance, stepL, stepR, step,
                                       {fx.val("utlGain", 0.0f), fx.val("utlPan", 0.0f), fx.val("utlWidth", 100.0f),
                                        (int)fx.val("utlInvert", 0.0f), fx.flag("utlMono")});
                    break;
                case SignalChain::Stage::Metronome:
                    // One click, however many metronomes are placed.
                    if (instance == 0) {
                        fx.metronome.process(stepL, stepR, step,
                                             {fx.val("metLevel", -12.0f), (int)std::lround(fx.val("metBeats", 4.0f)), fx.flag("metAccent"),
                                              (int)fx.val("metSound", 0.0f), fx.bpm, fx.beatValid && offset + done == 0, fx.beat});
                    }
                    break;
                case SignalChain::Stage::FxLoop:
                    // One pair of jacks: only the first loop block reaches them.
                    if (instance == 0) {
                        const int at = offset + done;
                        const float sendGain = juce::Decibels::decibelsToGain(fx.val("fxlSend", 0.0f));
                        const float returnGain = juce::Decibels::decibelsToGain(fx.val("fxlReturn", 0.0f));
                        const float wet = juce::jlimit(0.0f, 1.0f, fx.val("fxlMix", 100.0f) * 0.01f);
                        for (int sample = 0; sample < step && at + sample < fx.ioSamples; ++sample) {
                            const float l = stepL[sample];
                            const float r = stepR[sample];
                            if (fx.sendLeft != nullptr) {
                                fx.sendLeft[at + sample] = l * sendGain;
                            }
                            if (fx.sendRight != nullptr) {
                                fx.sendRight[at + sample] = r * sendGain;
                            }
                            fx.sendPeak = juce::jmax(fx.sendPeak * 0.9999f, std::abs(l * sendGain));
                            if (fx.returnLeft != nullptr) {
                                const float backL = fx.returnLeft[at + sample] * returnGain;
                                const float backR = fx.returnRight[at + sample] * returnGain;
                                fx.returnPeak = juce::jmax(fx.returnPeak * 0.9999f, std::abs(backL));
                                stepL[sample] = l + wet * (backL - l);
                                stepR[sample] = r + wet * (backR - r);
                            }
                        }
                    }
                    break;
                case SignalChain::Stage::Looper:
                    if (instance == 0) {
                        fx.looper.process(stepL, stepR, step,
                                          {fx.val("loopLevel", 100.0f), fx.val("loopFb", 100.0f), fx.flag("loopHalf"), fx.flag("loopRev")});
                    }
                    break;
                case SignalChain::Stage::Tuner: {
                    TunerSnapshot snapshot;
                    const float* tuneLeft = monitorLeft != nullptr ? monitorLeft + offset + done : stepL;
                    const float* tuneRight = monitorRight != nullptr ? monitorRight + offset + done : stepR;
                    const bool mute = fx.val("tunOut", 0.0f) > 0.5f;
                    fx.tuner.process(instance, tuneLeft, tuneRight, step,
                                     {(int)fx.val("tunMode", 0.0f), true, fx.val("tunRef", 440.0f), mute, (int)fx.val("tunPoly", 0.0f)}, snapshot);
                    fx.tunerLock.publish(snapshot);
                    // Silent tuning on stage: fade the signal out while the tuner mutes it.
                    float& gain = fx.tunerGain[(size_t)instance];
                    const float target = mute ? 0.0f : 1.0f;
                    for (int sample = 0; sample < step; ++sample) {
                        gain += fx.bypassCoef * (target - gain);
                        stepL[sample] *= gain;
                        stepR[sample] *= gain;
                    }
                    break;
                }
                default:
                    break;
            }
            done += step;
        }
        {
            float level = -80.0f;
            float reduction = 0.0f;
            bool metered = true;
            switch (stage) {
                case SignalChain::Stage::CompBlack:
                    fx.compBlack.meter(instance, level, reduction);
                    break;
                case SignalChain::Stage::CompBrutal:
                    fx.compBrutal.meter(instance, level, reduction);
                    break;
                case SignalChain::Stage::CompClear:
                    fx.compClear.meter(instance, level, reduction);
                    break;
                case SignalChain::Stage::NoiseGate:
                    fx.gate.meter(instance, level, reduction);
                    break;
                case SignalChain::Stage::Wah:
                    level = fx.wah.position(instance) * 100.0f;
                    break;
                case SignalChain::Stage::FxLoop:
                    // Send peak as the level; return peak in the second slot, -80 when nothing comes back.
                    level = juce::Decibels::gainToDecibels(fx.sendPeak, -80.0f);
                    reduction = fx.returnLeft != nullptr ? juce::Decibels::gainToDecibels(fx.returnPeak, -79.0f) : -80.0f;
                    break;
                case SignalChain::Stage::Metronome:
                    level = (float)fx.metronome.beat();
                    reduction = fx.metronome.beatPhase();
                    break;
                default:
                    metered = false;
                    break;
            }
            if (metered) {
                fx.meterLevel[(size_t)stage].store(level, std::memory_order_relaxed);
                fx.meterReduction[(size_t)stage].store(reduction, std::memory_order_relaxed);
            }
        }
        if (trail) {
            // Wet alone is in the slice. A mode change fades the wet out and back in.
            float peak = 0.0f;
            float wet = fx.wetMix[mixIndex];
            const float wetTarget = fx.switching[mixIndex] ? 0.0f : 1.0f;
            float dryWet = 0.0f;
            float dryMix = 1.0f;
            FxDsp::pedalMix(fx.val(trailMix, 30.0f), dryMix, dryWet);
            // The mix glides in steps; the dry level ramps across the block between them.
            float& dryFrom = fx.trailDry[mixIndex];
            if (dryFrom <= 0.0f) {
                dryFrom = dryMix;
            }
            const float dryStep = (dryMix - dryFrom) / (float)juce::jmax(1, count);
            for (int sample = 0; sample < count; ++sample) {
                wet += fx.switchCoef * (wetTarget - wet);
                peak = juce::jmax(peak, std::abs(sliceL[sample]), std::abs(sliceR[sample]));
                const float feed = lane.feed[(size_t)sample];
                const float dryNow = dryFrom + dryStep * (float)(sample + 1);
                const float dryLevel = feed * dryNow + (1.0f - feed);
                sliceL[sample] = sliceL[sample] * wet + lane.dryLeft[(size_t)sample] * dryLevel;
                sliceR[sample] = sliceR[sample] * wet + lane.dryRight[(size_t)sample] * dryLevel;
            }
            fx.wetMix[mixIndex] = wet;
            dryFrom = juce::jmax(1.0e-6f, dryMix);
            int& quiet = fx.trailQuiet[mixIndex];
            quiet = peak < 1.0e-5f ? juce::jmin(quiet + count, 1 << 28) : 0;
        } else if (stage != SignalChain::Stage::Tuner) {
            fx.blend(mixIndex, sliceL, sliceR, count, active, lane);
        }
        if (mono) {
            for (int sample = 0; sample < count; ++sample) {
                sliceL[sample] = 0.5f * (sliceL[sample] + sliceR[sample]);
            }
        }
        offset += count;
    }
}
}  // namespace Fx
