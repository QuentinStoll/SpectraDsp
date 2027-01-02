#include "PluginProcessor.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#define RTNEURAL_DEFAULT_STATIC 1
#define RTNEURAL_ENABLE_LSTM 1
#define RTNEURAL_ENABLE_GRU 1
#define RTNEURAL_ENABLE_DENSE 1

#include <RTNeural/RTNeural.h>

#include <tracy/Tracy.hpp>

#include "AmpCapture.h"
#include "Diagnostics.h"
#include "Fx/FxCatalog.h"
#if !(defined(PROFILER_HEADLESS_TESTS) && PROFILER_HEADLESS_TESTS)
#include "PluginEditor.h"
#endif
#include "Localisation.h"
#include "UiSettings.h"

namespace {
const juce::Identifier kChainLayoutId{"chainLayout"};
const juce::Identifier kChainLayoutHighId{"chainLayoutHigh"};
const juce::Identifier kChainLayoutExtraId{"chainLayoutExtra"};
const juce::Identifier kChainBypassId{"chainBypass"};
const juce::Identifier kRouteHeaderId{"routeHeader"};
const juce::Identifier kRoutePathBId{"routePathB"};
const juce::Identifier kRouteBypassId{"routeBypass"};

void writeChainLayout(juce::ValueTree state, std::uint64_t packed, std::uint16_t extra) {
    if (!state.isValid()) {
        return;
    }

    state.setProperty(kChainLayoutExtraId, static_cast<int>(extra), nullptr);
    state.setProperty(kChainLayoutHighId, static_cast<int>((packed >> 32) & 0xFFFFFFFFu), nullptr);
    state.setProperty(kChainLayoutId, static_cast<int>(packed & 0xFFFFFFFFu), nullptr);
}

void writeChainBypass(juce::ValueTree state, std::uint16_t mask) {
    if (!state.isValid()) {
        return;
    }
    state.setProperty(kChainBypassId, static_cast<int>(mask), nullptr);
}

std::uint16_t readChainBypass(const juce::ValueTree& tree) {
    return static_cast<std::uint16_t>(static_cast<int>(tree.getProperty(kChainBypassId, 0)) & 0x0FFF);
}

void writeRouteState(juce::ValueTree state, std::uint32_t header, std::uint32_t pathB, std::uint8_t bypass) {
    if (!state.isValid()) {
        return;
    }
    state.setProperty(kRouteHeaderId, static_cast<int>(header), nullptr);
    state.setProperty(kRoutePathBId, static_cast<int>(pathB), nullptr);
    state.setProperty(kRouteBypassId, static_cast<int>(bypass), nullptr);
}

std::uint32_t readRouteHeader(const juce::ValueTree& tree) {
    return static_cast<std::uint32_t>(static_cast<int>(tree.getProperty(kRouteHeaderId, 0)));
}

std::uint32_t readRoutePathB(const juce::ValueTree& tree) {
    return static_cast<std::uint32_t>(static_cast<int>(tree.getProperty(kRoutePathBId, 0)));
}

std::uint8_t readRouteBypass(const juce::ValueTree& tree) {
    return static_cast<std::uint8_t>(static_cast<int>(tree.getProperty(kRouteBypassId, 0)) & 0x3F);
}

std::uint8_t remapPathBypass(const SignalChain::ForkGraph& before,
                             const SignalChain::ForkGraph& after,
                             std::uint8_t bypass) {
    auto previous = before;
    auto next = after;
    SignalChain::sortForks(previous);
    SignalChain::sortForks(next);

    constexpr int limit = SignalChain::ParallelRoute::pathBCount;
    std::array<int, limit> forkIds{};
    std::array<int, limit> columns{};
    std::array<bool, limit> bypassed{};
    int count = 0;
    for (const auto& fork : previous.forks) {
        for (int column = fork.splitGap; column < fork.mergeGap && count < limit; ++column) {
            forkIds[static_cast<size_t>(count)] = fork.id;
            columns[static_cast<size_t>(count)] = column;
            bypassed[static_cast<size_t>(count)] = (bypass & (1u << count)) != 0;
            ++count;
        }
    }

    std::uint8_t remapped = 0;
    int visual = 0;
    for (const auto& fork : next.forks) {
        for (int column = fork.splitGap; column < fork.mergeGap && visual < limit; ++column, ++visual) {
            for (int old = 0; old < count; ++old) {
                if (forkIds[static_cast<size_t>(old)] == fork.id &&
                    columns[static_cast<size_t>(old)] == column &&
                    bypassed[static_cast<size_t>(old)]) {
                    remapped = static_cast<std::uint8_t>(remapped | (1u << visual));
                }
            }
        }
    }
    return remapped;
}

void splitPathGains(bool ab, float route, float& gainA, float& gainB) noexcept {
    if (!ab) {
        gainA = 1.0f;
        gainB = 1.0f;
        return;
    }
    const auto mix = juce::jlimit(0.0f, 1.0f, route);
    if (mix <= 0.5f) {
        gainA = 1.0f;
        gainB = mix * 2.0f;
    } else {
        gainA = (1.0f - mix) * 2.0f;
        gainB = 1.0f;
    }
}

void stereoBalance(float pan, float& leftGain, float& rightGain) noexcept {
    const auto limited = juce::jlimit(-100.0f, 100.0f, pan) / 100.0f;
    if (limited >= 0.0f) {
        leftGain = 1.0f - limited;
        rightGain = 1.0f;
    } else {
        leftGain = 1.0f;
        rightGain = 1.0f + limited;
    }
}

std::uint16_t readChainLayoutExtra(const juce::ValueTree& tree) {
    return static_cast<std::uint16_t>(static_cast<int>(tree.getProperty(kChainLayoutExtraId, 0)) & 0x0FFF);
}

std::uint64_t readChainLayout(const juce::ValueTree& tree) {
    const auto lowDefault = static_cast<int>(SignalChain::defaultPacked & 0xFFFFFFFFu);
    const auto low = static_cast<std::uint32_t>(static_cast<int>(tree.getProperty(kChainLayoutId, lowDefault)));
    const auto high = static_cast<std::uint32_t>(static_cast<int>(tree.getProperty(kChainLayoutHighId, 0)));
    return (static_cast<std::uint64_t>(high) << 32) | static_cast<std::uint64_t>(low);
}

}  // namespace

struct BranchWorker : public juce::Thread {
    BranchWorker() : juce::Thread("Spectra Branch") {}

    ~BranchWorker() override { stop(); }

    void start() {
        if (isThreadRunning()) {
            return;
        }
        _quit.store(false, std::memory_order_release);
        if (!startRealtimeThread(juce::Thread::RealtimeOptions{}.withPriority(8))) {
            startThread(juce::Thread::Priority::high);
        }
    }

    void stop() {
        _quit.store(true, std::memory_order_release);
        _ready.signal();
        stopThread(2000);
    }

    using Job = void (*)(void*);

    void startJob(Job job, void* context) {
        _done.reset();
        _jobFailed = false;
        _context = context;
        _job = job;
        _ready.signal();
    }

    bool waitJob() {
        _done.wait();
        _job = nullptr;
        _context = nullptr;
        return !_jobFailed;
    }

    void run() override {
        while (!threadShouldExit() && !_quit.load(std::memory_order_acquire)) {
            _ready.wait();
            if (threadShouldExit() || _quit.load(std::memory_order_acquire)) {
                break;
            }
            try {
                if (_job != nullptr) {
                    _job(_context);
                }
            } catch (...) {
                _jobFailed = true;
            }
            _done.signal();
        }
    }

    juce::WaitableEvent _ready;
    juce::WaitableEvent _done;
    std::atomic<bool> _quit{false};
    bool _jobFailed = false;
    Job _job = nullptr;
    void* _context = nullptr;
};

float ProfilerAudioProcessor::getParameterValue(const std::atomic<float>* parameter, float fallback) noexcept {
    const auto value = parameter != nullptr ? parameter->load() : fallback;
    return std::isfinite(value) ? value : fallback;
}

bool ProfilerAudioProcessor::isCompatibleAmpModel(const RTNeural::Model<float>& model) {
    return !model.layers.empty() &&
           model.getInSize() == 1 &&
           model.getOutSize() >= 1;
}

float ProfilerAudioProcessor::getMasterGainLinear(float masterPercent) noexcept {
    const auto percent = juce::jlimit(0.0f, 100.0f, masterPercent);

    if (percent <= 0.0f) {
        return 0.0f;
    }

    if (percent <= 50.0f) {
        return percent / 50.0f;
    }

    return juce::Decibels::decibelsToGain(juce::jmap(percent, 50.0f, 100.0f, 0.0f, 12.0f));
}

namespace {
// Transparent below -1 dBFS. Above it, a tanh knee eases the peaks toward 0 dBFS with a continuous
// slope, so the output never reaches the hard clip of the sound card.
void softLimitOutput(float* samples, int count) noexcept {
    constexpr float kKnee = 0.891f;  // -1 dBFS
    constexpr float kCeiling = 0.999f;
    constexpr float kRoom = kCeiling - kKnee;
    for (int i = 0; i < count; ++i) {
        const float magnitude = std::abs(samples[i]);
        if (magnitude > kKnee) {
            const float limited = kKnee + kRoom * std::tanh((magnitude - kKnee) / kRoom);
            samples[i] = std::copysign(limited, samples[i]);
        }
    }
}
}  // namespace

//==============================================================================
ProfilerAudioProcessor::ProfilerAudioProcessor(juce::File profileDirectory,
                                               juce::File playViewSettingsFile,
                                               juce::File presetDirectory,
                                               juce::File catalogDirectory)
#ifndef JucePlugin_PreferredChannelConfigurations
    : AudioProcessor(
          BusesProperties()
#if !JucePlugin_IsMidiEffect
#if !JucePlugin_IsSynth
              .withInput("Input", juce::AudioChannelSet::mono(), true)
              // The FX loop: what comes back from the player's own pedals. Off until used.
              .withInput("FX Return", juce::AudioChannelSet::mono(), false)
#endif
              .withOutput("Output", juce::AudioChannelSet::stereo(), true)
              .withOutput("FX Send", juce::AudioChannelSet::stereo(), false)
              // The guitar as it came in, for a DI to the desk or a re-amp; off unless the host enables it.
              .withOutput("Direct", juce::AudioChannelSet::stereo(), false)
#endif
              ),
      _fx(_apvts),
      _profileManager(_apvts, std::move(profileDirectory), std::move(playViewSettingsFile)),
      _presetManager(std::move(presetDirectory)),
      _profileCatalog(std::move(catalogDirectory))
#else
    : _fx(_apvts),
      _profileManager(_apvts, std::move(profileDirectory), std::move(playViewSettingsFile)),
      _presetManager(std::move(presetDirectory)),
      _profileCatalog(std::move(catalogDirectory))
#endif
{
    // Les tests construisent le processeur sans hôte : ils gardent les textes anglais.
    if (wrapperType != wrapperType_Undefined) {
        Localisation::apply(Localisation::saved());
    }
    _logSession = std::make_unique<Diagnostics::Session>(getWrapperTypeDescription(wrapperType));
    _masterParam = _apvts.getRawParameterValue("master");
    _gainParam = _apvts.getRawParameterValue("gain");
    _noiseParam = _apvts.getRawParameterValue("noise");
    _noiseDecayParam = _apvts.getRawParameterValue("noiseDecay");
    _noiseDepthParam = _apvts.getRawParameterValue("noiseDepth");
    _inputParam = _apvts.getRawParameterValue("input");
    _outputParam = _apvts.getRawParameterValue("output");
    _tempoParam = _apvts.getRawParameterValue("tempo");
    _tempoHostParam = _apvts.getRawParameterValue("tempoHost");
    _midiMap.load(midiMapFile());

    for (int band = 0; band < EqBands::count; ++band) {
        _eqGainParams[static_cast<size_t>(band)] = _apvts.getRawParameterValue(EqBands::specs[band].gainId);
        _eqFreqParams[static_cast<size_t>(band)] = _apvts.getRawParameterValue(EqBands::specs[band].freqId);
    }

    _isMuteParam = _apvts.getRawParameterValue("isMute");
    _isEqEnabledParam = _apvts.getRawParameterValue("isEqEnabled");
    _isGateEnabledParam = _apvts.getRawParameterValue("isGateEnabled");
    _isAmpEnabledParam = _apvts.getRawParameterValue("isAmpEnabled");
    _ampLevelMatchParam = _apvts.getRawParameterValue("ampLevelMatch");
    _outputLimiterParam = _apvts.getRawParameterValue("outputLimiter");
    // A pedal clone sits in front of the amp: its level sets the drive, so it is never matched.
    _spectraPedal.setLevelMatch(false);
    setNeuralQuality(static_cast<SpectraAmp::Quality>(UiSettings::loadNeuralQualitySetting()));
    _isCabEnabledParam = _apvts.getRawParameterValue("isCabEnabled");
    _cabLowCutParam = _apvts.getRawParameterValue("cabLowCut");
    _isPedalEnabledParam = _apvts.getRawParameterValue("isPedalEnabled");
    _pedalDriveParam = _apvts.getRawParameterValue("pedalDrive");
    _pedalToneParam = _apvts.getRawParameterValue("pedalTone");
    _pedalLevelParam = _apvts.getRawParameterValue("pedalLevel");
    _pedalModelParam = _apvts.getRawParameterValue("pedalModel");
    _conditionProfileParam = _apvts.getRawParameterValue("conditionProfile");
    _conditionAmountParam = _apvts.getRawParameterValue("conditionAmount");
    _splitModeParam = _apvts.getRawParameterValue("splitMode");
    _splitRouteParam = _apvts.getRawParameterValue("splitRoute");
    _routeALevelParam = _apvts.getRawParameterValue("routeALevel");
    _routeAPanParam = _apvts.getRawParameterValue("routeAPan");
    _routeBLevelParam = _apvts.getRawParameterValue("routeBLevel");
    _routeBPanParam = _apvts.getRawParameterValue("routeBPan");
    _routeBPolarityParam = _apvts.getRawParameterValue("routeBPolarity");
    _routeLevelParam = _apvts.getRawParameterValue("routeLevel");
    writeChainLayout(_apvts.state, _chainLayoutPacked.load(), 0);
    writeChainBypass(_apvts.state, 0);
    writeRouteState(_apvts.state, 0, 0, 0);
    for (auto& mix : _ampWetMix) {
        mix.setCurrentAndTargetValue(1.0f);
    }
    _spectra.open();
    _applicationLog.flush(_spectra.isLoaded());
    // Handle stage events and pending diagnostics on the message thread.
    startTimerHz(100);
}

ProfilerAudioProcessor::~ProfilerAudioProcessor() {
    stopTimer();
    stopBranchWorker();
    _applicationLog.flush(_spectra.isLoaded(), true);
}

//==============================================================================
const juce::String ProfilerAudioProcessor::getName() const {
    return JucePlugin_Name;
}

bool ProfilerAudioProcessor::acceptsMidi() const {
#if JucePlugin_WantsMidiInput
    return true;
#else
    return false;
#endif
}

bool ProfilerAudioProcessor::producesMidi() const {
#if JucePlugin_ProducesMidiOutput
    return true;
#else
    return false;
#endif
}

bool ProfilerAudioProcessor::isMidiEffect() const {
#if JucePlugin_IsMidiEffect
    return true;
#else
    return false;
#endif
}

double ProfilerAudioProcessor::getTailLengthSeconds() const {
    const auto layout = getChainLayout();
    double tail = 0.0;
    for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
        tail = juce::jmax(tail, _fx.tailSecondsFor(layout.atSlot(SignalChain::chainSlotForMovableIndex(index))));
    }
    for (const auto stage : getParallelRoute().pathB) {
        tail = juce::jmax(tail, _fx.tailSecondsFor(stage));
    }
    return tail;
}
int ProfilerAudioProcessor::getNumPrograms() { return 1; }
int ProfilerAudioProcessor::getCurrentProgram() { return 0; }
void ProfilerAudioProcessor::setCurrentProgram(int /*index*/) {}
const juce::String ProfilerAudioProcessor::getProgramName(int /*index*/) { return {}; }
void ProfilerAudioProcessor::changeProgramName(int /*index*/, const juce::String& /*newName*/) {}

//==============================================================================
void ProfilerAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    ZoneScopedN("Prepare audio");
    _applicationLog.audioReady(sampleRate, samplesPerBlock, getTotalNumInputChannels(), getTotalNumOutputChannels());
    for (auto* scratch : {&_dryLeft, &_returnLeft, &_returnRight, &_sendLeft, &_sendRight}) {
        scratch->assign((size_t)juce::jmax(1, samplesPerBlock) * 2, 0.0f);
    }
    _stageSampleRate = sampleRate > 0.0 ? sampleRate : 48000.0;
    // A device restart breaks the timeline between send and return.
    stopAmpCapture();
    if (_ampCapture.state.load(std::memory_order_acquire) == static_cast<int>(AmpCaptureState::Stopping)) {
        _ampCapture.state.store(static_cast<int>(AmpCaptureState::Stopped), std::memory_order_release);
    }

    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = (juce::uint32)samplesPerBlock;
    spec.numChannels = 1;

    for (auto& convolver : _cabConvolvers) {
        convolver.prepare(spec);
    }
    if (_irBytes.getSize() > 0) {
        const int irSlot = _cabOwner.load(std::memory_order_relaxed) >= 0 ? _cabOwner.load(std::memory_order_relaxed)
                                                                          : firstChainSlot(SignalChain::Stage::Cab);
        if (irSlot >= 0) {
            loadIrAtSlot(irSlot, _irBytes.getData(), _irBytes.getSize());
        }
    }
    reloadSlotIrs();

    _inputTrim.prepare(spec);
    _inputTrim.setRampDurationSeconds(PARAMETER_RAMP_SECONDS);
    _inputTrim.setGainDecibels(getParameterValue(_inputParam, 0.0f));

    _chain.reset();
    _chain.prepare(spec);

    _chain.get<Gain>().setGainDecibels(getParameterValue(_gainParam, 0.0f));
    _chain.get<Gain>().setRampDurationSeconds(PARAMETER_RAMP_SECONDS);

    _masterVolume.prepare(spec);
    _masterVolume.setRampDurationSeconds(PARAMETER_RAMP_SECONDS);
    _masterVolume.setGainLinear(getMasterGainLinear(getParameterValue(_masterParam, 50.0f)));

    _outputTrim.prepare(spec);
    _outputTrim.setRampDurationSeconds(PARAMETER_RAMP_SECONDS);
    _outputTrim.setGainDecibels(getParameterValue(_outputParam, 0.0f));

    _chain.get<NoiseGate>().setThreshold(getParameterValue(_noiseParam, 10.0f) - 60.0f);
    // The gate sits before the amp model. A hard 10:1 expander with a 100 ms release cut the
    // sustain tail of high-gain tones (the amp lifts that tail by tens of dB) and softened the
    // pick attack. The defaults (3:1, 250 ms) only remove the noise floor between notes.
    _chain.get<NoiseGate>().setAttack(kGateAttackMs);
    _chain.get<NoiseGate>().setRelease(juce::jlimit(5.0f, 1000.0f, getParameterValue(_noiseDecayParam, kGateDefaultDecayMs)));
    _chain.get<NoiseGate>().setRatio(juce::jmax(1.0f, getParameterValue(_noiseDepthParam, kGateDefaultDepth)));
    _chain.setBypassed<NoiseGate>(getParameterValue(_isGateEnabledParam, 1.0f) <= 0.5f || getParameterValue(_noiseParam, 0.0f) <= 0.0f);

    for (auto& eqChain : _eqChains) {
        eqChain.reset();
        eqChain.prepare(spec);
    }
    setEqBypassed(false);

    for (int band = 0; band < EqBands::count; ++band) {
        const auto index = static_cast<size_t>(band);
        _eqGainSmoothed[index].reset(sampleRate, PARAMETER_RAMP_SECONDS);
        _eqFreqSmoothed[index].reset(sampleRate, PARAMETER_RAMP_SECONDS);
        _eqGainSmoothed[index].setCurrentAndTargetValue(
            getParameterValue(_eqGainParams[index], EqBands::specs[band].defaultDb));
        _eqFreqSmoothed[index].setCurrentAndTargetValue(
            getParameterValue(_eqFreqParams[index], EqBands::specs[band].defaultHz));
    }
    updateEqCoefficients();
    _eqCoeffsDirty = false;
    for (auto& eqChain : _eqChains) {
        eqChain.reset();
    }

    _cabLowCutSmoothed.reset(sampleRate, PARAMETER_RAMP_SECONDS);
    _cabLowCutSmoothed.setCurrentAndTargetValue(getParameterValue(_cabLowCutParam, 80.0f));
    for (auto& lowCut : _cabLowCuts) {
        lowCut.reset();
        lowCut.prepare(spec);
    }
    updateCabLowCutCoefficients();
    for (auto& lowCut : _cabLowCuts) {
        lowCut.reset();
    }

    for (auto& drive : _pedalDrives) {
        drive.prepare(sampleRate, samplesPerBlock);
    }
    const auto conditionSalt = static_cast<std::uint32_t>(juce::Random::getSystemRandom().nextInt());
    for (int instance = 0; instance < kChainCopies; ++instance) {
        _ampConditions[static_cast<std::size_t>(instance)].prepare(
            sampleRate, conditionSalt + static_cast<std::uint32_t>(instance) * 0x9E3779B9u);
    }
    const auto scratchFrames = static_cast<std::size_t>(juce::jmax(1, samplesPerBlock));
    for (auto& scratch : _ampInputScratch) {
        scratch.assign(scratchFrames, 0.0f);
    }
    for (auto& scratch : _ampWetScratch) {
        scratch.assign(scratchFrames, 0.0f);
    }
    for (auto& scratch : _pedalInputScratch) {
        scratch.assign(scratchFrames, 0.0f);
    }
    for (auto& scratch : _pedalWetScratch) {
        scratch.assign(scratchFrames, 0.0f);
    }

    for (auto& blocker : _dcBlockers) {
        *blocker.state = juce::dsp::IIR::ArrayCoefficients<float>::makeHighPass(sampleRate, 35.0f);
        blocker.prepare(spec);
        blocker.reset();
    }

    const auto ampMix = getParameterValue(_isAmpEnabledParam, 1.0f) > 0.5f ? 1.0f : 0.0f;
    for (auto& mix : _ampWetMix) {
        mix.reset(sampleRate, AMP_BYPASS_CROSSFADE_SECONDS);
        mix.setCurrentAndTargetValue(ampMix);
    }
    _directInputLeft.assign(static_cast<std::size_t>(juce::jmax(1, samplesPerBlock)), 0.0f);
    _directInputRight.assign(static_cast<std::size_t>(juce::jmax(1, samplesPerBlock)), 0.0f);
    _fx.prepare(sampleRate, samplesPerBlock);
    for (auto& channel : _splitLeft) {
        channel.assign(scratchFrames, 0.0f);
    }
    for (auto& channel : _splitRight) {
        channel.assign(scratchFrames, 0.0f);
    }
    for (int lane = 0; lane < 2; ++lane) {
        _alignLeft[static_cast<size_t>(lane)].assign(48000, 0.0f);
        _alignRight[static_cast<size_t>(lane)].assign(48000, 0.0f);
        _alignWrite[static_cast<size_t>(lane)] = 0;
    }
    _spectraAmp.prepare(sampleRate, samplesPerBlock);
    _spectraPedal.prepare(sampleRate, samplesPerBlock);
    for (auto& engine : _slotPedal) {
        if (engine != nullptr) {
            engine->prepare(sampleRate, samplesPerBlock);
        }
    }
    for (auto& engine : _slotAmp) {
        if (engine != nullptr) {
            engine->prepare(sampleRate, samplesPerBlock);
        }
    }
    startBranchWorker();
    updateReportedLatency();

    {
        const juce::ScopedLock ampLock(_ampModelLock);
        if (_neuralAmp != nullptr) {
            _neuralAmp->reset();
            _ampLoaded = true;
        }
        for (auto& copy : _ampCopies) {
            if (copy != nullptr) {
                copy->reset();
            }
        }
    }
}

void ProfilerAudioProcessor::releaseResources() {
    stopBranchWorker();
    _chain.reset();
    for (auto& eqChain : _eqChains) {
        eqChain.reset();
    }
    for (auto& lowCut : _cabLowCuts) {
        lowCut.reset();
    }
    for (auto& drive : _pedalDrives) {
        drive.reset();
    }
    _inputTrim.reset();
    _masterVolume.reset();
    _outputTrim.reset();
    _fx.reset();
}

#ifndef JucePlugin_PreferredChannelConfigurations
bool ProfilerAudioProcessor::isBusesLayoutSupported(
    const BusesLayout& layouts) const {
#if JucePlugin_IsMidiEffect
    juce::ignoreUnused(layouts);
    return true;
#else
    // This is the place where you check if the layout is supported.
    // In this template code we only support mono or stereo.
    // Some plugin hosts, such as certain GarageBand versions, will only
    // load plugins that support stereo bus layouts.
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::mono() && layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo()) {
        return false;
    }

    // The processor accepts one mono input and exposes a stereo output so the
    // processed mono amp signal can be heard identically on both sides.
#if !JucePlugin_IsSynth
    if (layouts.getMainInputChannelSet() != juce::AudioChannelSet::mono() ||
        layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;
#endif

    // The FX send and return and the direct output are optional: off, mono or stereo.
    auto optional = [](const juce::AudioChannelSet& set) {
        return set.isDisabled() || set == juce::AudioChannelSet::mono() || set == juce::AudioChannelSet::stereo();
    };
    for (int bus = 1; bus < layouts.inputBuses.size(); ++bus) {
        if (!optional(layouts.inputBuses[bus])) {
            return false;
        }
    }
    for (int bus = 1; bus < layouts.outputBuses.size(); ++bus) {
        if (!optional(layouts.outputBuses[bus])) {
            return false;
        }
    }
    return true;
#endif
}
#endif

/**
    Performs the real-time audio processing.
    This implementation handles gain scaling, a main Dsp chain,
    an oversampled non-linear amp stage, and an IR convolution stage.
*/
void ProfilerAudioProcessor::processBlock(juce::AudioBuffer<float>& buffer,
                                          juce::MidiBuffer& midiMessages) {
    // One Tracy frame per audio block: the profiler then shows late blocks directly.
    FrameMarkNamed("Audio block");
    ZoneScopedN("Audio block");
    const int numSamples = buffer.getNumSamples();
    ZoneValue(static_cast<std::uint64_t>(numSamples));
    // The foot controller first, so a switch pressed in this block acts in it.
    _midiMap.process(midiMessages, numSamples, _stageSampleRate, *this);
    midiMessages.clear();

    auto enabledBus = [this](bool input, int index) {
        auto* bus = getBus(input, index);
        return bus != nullptr && bus->isEnabled() && bus->getNumberOfChannels() > 0;
    };
    const bool returnBus = enabledBus(true, 1);
    const bool sendBus = enabledBus(false, 1);
    const bool directBus = enabledBus(false, 2);
    const int routing = _outputRouting.load(std::memory_order_relaxed);
    const bool fits = numSamples > 0 && (int)_dryLeft.size() >= numSamples && buffer.getNumChannels() > 0;
    const bool keepDry = fits && (directBus || routing == 1);
    if (keepDry) {
        std::copy(buffer.getReadPointer(0), buffer.getReadPointer(0) + numSamples, _dryLeft.begin());
    }
    // The return shares its channels with the outputs: read it before anything is written.
    const bool haveReturn = fits && returnBus;
    if (haveReturn) {
        auto back = getBusBuffer(buffer, true, 1);
        std::copy(back.getReadPointer(0), back.getReadPointer(0) + numSamples, _returnLeft.begin());
        const auto* right = back.getReadPointer(back.getNumChannels() > 1 ? 1 : 0);
        std::copy(right, right + numSamples, _returnRight.begin());
    }
    const bool wantSend = fits && (sendBus || routing == 2);
    if (wantSend) {
        std::fill(_sendLeft.begin(), _sendLeft.begin() + numSamples, 0.0f);
        std::fill(_sendRight.begin(), _sendRight.begin() + numSamples, 0.0f);
    }
    _fx.setFxLoopIo(wantSend ? _sendLeft.data() : nullptr,
                    wantSend ? _sendRight.data() : nullptr,
                    haveReturn ? _returnLeft.data() : nullptr,
                    haveReturn ? _returnRight.data() : nullptr,
                    fits ? numSamples : 0);
    // Only the guitar goes into the chain; the other inputs have been read.
    for (int channel = 1; channel < buffer.getNumChannels(); ++channel) {
        buffer.clear(channel, 0, numSamples);
    }

    processMain(buffer);

    // A capture plays its test signal as it is: no routing on top of it.
    if (!fits || _captureRendering) {
        return;
    }
    if ((routing == 1 || routing == 2) && getMainBusNumOutputChannels() >= 2 && buffer.getNumChannels() >= 2) {
        // Left: the processed sound summed to mono. Right: the dry guitar (DI) or the FX send.
        auto* left = buffer.getWritePointer(0);
        auto* right = buffer.getWritePointer(1);
        const float* source = routing == 1 ? _dryLeft.data() : _sendLeft.data();
        for (int sample = 0; sample < numSamples; ++sample) {
            left[sample] = 0.5f * (left[sample] + right[sample]);
            right[sample] = keepDry || routing == 2 ? source[sample] : 0.0f;
        }
    }
    if (sendBus) {
        auto send = getBusBuffer(buffer, false, 1);
        send.copyFrom(0, 0, _sendLeft.data(), numSamples);
        if (send.getNumChannels() > 1) {
            send.copyFrom(1, 0, _sendRight.data(), numSamples);
        }
    }
    if (directBus) {
        auto direct = getBusBuffer(buffer, false, 2);
        for (int channel = 0; channel < direct.getNumChannels(); ++channel) {
            direct.copyFrom(channel, 0, _dryLeft.data(), numSamples);
        }
    }
}

void ProfilerAudioProcessor::processMain(juce::AudioBuffer<float>& buffer) {
    ZoneScopedN("Main chain");

    juce::ScopedNoDenormals noDenormals;

    const auto numChannels = buffer.getNumChannels();
    const auto numSamples = buffer.getNumSamples();
    if (numChannels <= 0 || numSamples <= 0) {
        return;
    }

    _captureRendering = renderIrCapture(buffer) || renderAmpCapture(buffer);
    if (_captureRendering) {
        return;
    }

    _rmsLevelInput.store(juce::Decibels::gainToDecibels(buffer.getRMSLevel(0, 0, numSamples), -60.0f),
                         std::memory_order_relaxed);

    // Handle Mute
    if (getParameterValue(_isMuteParam, 0.0f) > 0.5f) {
        buffer.clear();
        _rmsLevelOutput.store(-60.0f, std::memory_order_relaxed);
        return;
    }

    // Handle any incoming MIDI messages (e.g., for parameter automation)
    for (auto i = getTotalNumInputChannels(); i < juce::jmin(getTotalNumOutputChannels(), numChannels); ++i)
        buffer.clear(i, 0, numSamples);

    _inputTrim.setGainDecibels(getParameterValue(_inputParam, 0.0f));
    _chain.get<Gain>().setGainDecibels(getParameterValue(_gainParam, 0.0f));
    const auto noiseGateValue = getParameterValue(_noiseParam, 0.0f);
    const bool gateEnabled = getParameterValue(_isGateEnabledParam, 1.0f) > 0.5f;
    _chain.get<NoiseGate>().setThreshold(noiseGateValue - 60.0f);
    _chain.get<NoiseGate>().setRelease(juce::jlimit(5.0f, 1000.0f, getParameterValue(_noiseDecayParam, kGateDefaultDecayMs)));
    _chain.get<NoiseGate>().setRatio(juce::jmax(1.0f, getParameterValue(_noiseDepthParam, kGateDefaultDepth)));
    // A zero control value is a true bypass, rather than a -60 dB gate.
    _chain.setBypassed<NoiseGate>(!gateEnabled || noiseGateValue <= 0.0f);

    bool eqSmoothing = false;
    for (int band = 0; band < EqBands::count; ++band) {
        const auto index = static_cast<size_t>(band);
        _eqGainSmoothed[index].setTargetValue(getParameterValue(_eqGainParams[index], EqBands::specs[band].defaultDb));
        _eqFreqSmoothed[index].setTargetValue(
            getParameterValue(_eqFreqParams[index], EqBands::specs[band].defaultHz));
        eqSmoothing = eqSmoothing || _eqGainSmoothed[index].isSmoothing() || _eqFreqSmoothed[index].isSmoothing();
    }

    if (_eqCoeffsDirty || eqSmoothing) {
        updateEqCoefficients();
        _eqCoeffsDirty = eqSmoothing;
    }

    if (static_cast<int>(_directInputLeft.size()) < numSamples) {
        _directInputLeft.resize(static_cast<std::size_t>(numSamples));
        _directInputRight.resize(static_cast<std::size_t>(numSamples));
    }
    std::copy(buffer.getReadPointer(0), buffer.getReadPointer(0) + numSamples, _directInputLeft.begin());
    if (numChannels > 1) {
        std::copy(buffer.getReadPointer(1), buffer.getReadPointer(1) + numSamples, _directInputRight.begin());
    } else {
        std::copy(_directInputLeft.begin(), _directInputLeft.begin() + numSamples, _directInputRight.begin());
    }

    juce::dsp::AudioBlock<float> block(buffer);
    auto monoBlock = block.getSingleChannelBlock(0);
    juce::dsp::ProcessContextReplacing<float> context(monoBlock);
    _inputTrim.process(context);
    processGateStage(context);

    float* left = buffer.getWritePointer(0);
    float* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;
    if (right != nullptr) {
        juce::FloatVectorOperations::copy(right, left, numSamples);
    }

    double bpm = juce::jlimit(40.0, 300.0, (double)getParameterValue(_tempoParam, 120.0f));
    bool beatValid = false;
    double beat = 0.0;
    if (getParameterValue(_tempoHostParam, 1.0f) > 0.5f) {
        if (auto* hostPlayHead = getPlayHead()) {
            if (auto position = hostPlayHead->getPosition()) {
                if (auto value = position->getBpm()) {
                    if (*value > 1.0) {
                        bpm = *value;
                    }
                }
                if (position->getIsPlaying()) {
                    if (auto ppq = position->getPpqPosition()) {
                        beatValid = true;
                        beat = *ppq;
                    }
                }
            }
        }
    }
    _fx.setTempo(bpm);
    _fx.setBeatPosition(beatValid, beat);

    _cabLowCutSmoothed.setTargetValue(getParameterValue(_cabLowCutParam, 80.0f));
    updateCabLowCutCoefficients();
    ensureAudioScratch(numSamples);
    const auto layout = getChainLayout();
    const auto graph = getForkGraph();
    const auto route = getParallelRoute();
    const float ampGain = juce::Decibels::decibelsToGain(getParameterValue(_gainParam, 0.0f));
    if (graph.forks.size() > 1) {
        processForkSequence(layout, graph, left, right, numSamples, ampGain);
    } else if (!route.active()) {
        BranchTask serial;
        serial.processor = this;
        serial.layout = layout;
        serial.left = left;
        serial.right = right;
        serial.numSamples = numSamples;
        serial.begin = 0;
        serial.end = SignalChain::movableSlotCount;
        serial.sharedGain = true;
        serial.ampGain = ampGain;
        processBranch(serial);
    } else {
        auto mixedRoute = route;
        if (!graph.forks.empty()) {
            mixedRoute.mix = graph.forks.front().mix;
        }
        processParallel(layout, mixedRoute, left, right, numSamples, ampGain);
    }

    _cabLowCutSmoothed.skip(numSamples);
    for (auto& smoothed : _eqGainSmoothed) {
        smoothed.skip(numSamples);
    }
    for (auto& smoothed : _eqFreqSmoothed) {
        smoothed.skip(numSamples);
    }

    _masterVolume.setGainLinear(getMasterGainLinear(getParameterValue(_masterParam, 50.0f)));
    _outputTrim.setGainDecibels(getParameterValue(_outputParam, 0.0f));
    {
        juce::dsp::AudioBlock<float> outputBlock(buffer);
        juce::dsp::ProcessContextReplacing<float> outputContext(outputBlock);
        _masterVolume.process(outputContext);
        _outputTrim.process(outputContext);
    }
    // Soft knee above -1 dBFS: keeps high-gain peaks off the hard clip of the sound card / host.
    if (getParameterValue(_outputLimiterParam, 1.0f) > 0.5f) {
        for (int channel = 0; channel < numChannels; ++channel) {
            softLimitOutput(buffer.getWritePointer(channel), numSamples);
        }
    }
    updateReportedLatency();

    _rmsLevelOutput.store(juce::Decibels::gainToDecibels(buffer.getRMSLevel(0, 0, numSamples), -60.0f),
                          std::memory_order_relaxed);
}

float ProfilerAudioProcessor::getRmsLevelInput() const noexcept {
    return _rmsLevelInput.load(std::memory_order_relaxed);
}

float ProfilerAudioProcessor::getRmsLevelOutput() const noexcept {
    return _rmsLevelOutput.load(std::memory_order_relaxed);
}

bool ProfilerAudioProcessor::readTuner(Fx::TunerSnapshot& snapshot) const {
    return _fx.readTuner(snapshot);
}

void ProfilerAudioProcessor::tapTempo() {
    // Four taps at most; a pause over two seconds starts a new count.
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (!_tapTimes.empty() && now - _tapTimes.back() > 2000.0) {
        _tapTimes.clear();
    }
    _tapTimes.push_back(now);
    while (_tapTimes.size() > 5) {
        _tapTimes.erase(_tapTimes.begin());
    }
    if (_tapTimes.size() < 2) {
        return;
    }
    const double interval = (_tapTimes.back() - _tapTimes.front()) / (double)(_tapTimes.size() - 1);
    if (interval <= 0.0) {
        return;
    }
    setTempo(60000.0 / interval);
}

void ProfilerAudioProcessor::setTempo(double bpm) {
    if (!std::isfinite(bpm)) {
        return;
    }
    if (auto* parameter = _apvts.getParameter("tempo")) {
        const auto value = (float)juce::jlimit(40.0, 300.0, bpm);
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
        parameter->endChangeGesture();
    }
}

double ProfilerAudioProcessor::currentTempo() const noexcept {
    return _fx.tempo();
}

namespace {
const juce::Identifier kScenesId{"Scenes"};
const juce::Identifier kSceneId{"Scene"};
const juce::Identifier kSceneIndexId{"sceneIndex"};
const juce::Identifier kSceneSlotsId{"sceneSlotBypass"};
const juce::Identifier kSceneRouteId{"sceneRouteBypass"};

// What a scene holds: every sound setting, not the rig (tempo, input, routing, mute).
bool sceneHolds(const juce::String& id) {
    static const juce::StringArray excluded{"tempo", "tempoHost", "isMute", "input", "conditionProfile",
                                            "splitMode", "splitRoute", "ampLevelMatch", "outputLimiter"};
    return !excluded.contains(id);
}
}  // namespace

juce::ValueTree ProfilerAudioProcessor::scenesTree() {
    return _apvts.state.getOrCreateChildWithName(kScenesId, nullptr);
}

void ProfilerAudioProcessor::storeScene(int index) {
    if (index < 0 || index >= kSceneCount) {
        logAction(Log::LogLevel::Warning, Log::LogCategory::Ui, "Scene save rejected: invalid slot.");
        return;
    }
    auto scenes = scenesTree();
    for (int child = scenes.getNumChildren() - 1; child >= 0; --child) {
        if ((int)scenes.getChild(child).getProperty(kSceneIndexId, -1) == index) {
            scenes.removeChild(child, nullptr);
        }
    }
    juce::ValueTree scene(kSceneId);
    scene.setProperty(kSceneIndexId, index, nullptr);
    for (auto* parameter : getParameters()) {
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter)) {
            if (sceneHolds(ranged->getParameterID())) {
                scene.setProperty(juce::Identifier(ranged->getParameterID()), (double)ranged->getValue(), nullptr);
            }
        }
    }
    scene.setProperty(kSceneSlotsId, (int)_slotBypassMask.load(), nullptr);
    scene.setProperty(kSceneRouteId, (int)_routeBypass.load(), nullptr);
    scenes.appendChild(scene, nullptr);
    _currentScene.store(index);
    logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Scene " + juce::String(index + 1) + " saved.");
    _stageBroadcaster.sendChangeMessage();
}

bool ProfilerAudioProcessor::isSceneStored(int index) const {
    const auto scenes = _apvts.state.getChildWithName(kScenesId);
    for (const auto& scene : scenes) {
        if ((int)scene.getProperty(kSceneIndexId, -1) == index) {
            return true;
        }
    }
    return false;
}

bool ProfilerAudioProcessor::recallScene(int index) {
    if (index < 0 || index >= kSceneCount) {
        logAction(Log::LogLevel::Warning, Log::LogCategory::Ui, "Scene recall rejected: invalid slot.");
        return false;
    }
    const auto scenes = _apvts.state.getChildWithName(kScenesId);
    juce::ValueTree scene;
    for (const auto& child : scenes) {
        if ((int)child.getProperty(kSceneIndexId, -1) == index) {
            scene = child;
        }
    }
    if (!scene.isValid()) {
        logAction(Log::LogLevel::Warning, Log::LogCategory::Ui, "Scene " + juce::String(index + 1) + " is empty.");
        return false;
    }
    // Only what differs moves; the effects glide to their new values.
    for (int property = 0; property < scene.getNumProperties(); ++property) {
        const auto name = scene.getPropertyName(property);
        if (name == kSceneIndexId || name == kSceneSlotsId || name == kSceneRouteId) {
            continue;
        }
        if (!sceneHolds(name.toString())) {
            continue;
        }
        if (auto* parameter = _apvts.getParameter(name.toString())) {
            const auto normalized = static_cast<double>(scene.getProperty(name));
            if (!(normalized >= 0.0 && normalized <= 1.0)) {
                continue;
            }
            const auto value = static_cast<float>(normalized);
            if (std::abs(parameter->getValue() - value) > 1.0e-6f) {
                parameter->beginChangeGesture();
                parameter->setValueNotifyingHost(value);
                parameter->endChangeGesture();
            }
        }
    }
    const auto slots = (std::uint32_t)(int)scene.getProperty(kSceneSlotsId, (int)_slotBypassMask.load());
    for (int movable = 0; movable < SignalChain::movableSlotCount; ++movable) {
        const bool bypassed = (slots & (1u << movable)) != 0;
        const auto slot = SignalChain::chainSlotForMovableIndex(movable);
        if (isChainSlotBypassed(slot) != bypassed) {
            setChainSlotBypassed(slot, bypassed);
        }
    }
    const auto route = (std::uint32_t)(int)scene.getProperty(kSceneRouteId, (int)_routeBypass.load());
    for (int path = 0; path < SignalChain::ParallelRoute::pathBCount; ++path) {
        const bool bypassed = (route & (1u << path)) != 0;
        const auto slot = SignalChain::pathBSlotForIndex(path);
        if (isChainSlotBypassed(slot) != bypassed) {
            setChainSlotBypassed(slot, bypassed);
        }
    }
    _currentScene.store(index);
    _stageBroadcaster.sendChangeMessage();
    logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Scene " + juce::String(index + 1) + " recalled.");
    return true;
}

juce::AudioProcessor::BusesLayout ProfilerAudioProcessor::layoutForRouting(int routing) const {
    auto layout = getBusesLayout();
    // 2: the send on output 2 and the return on input 2 (a two-in, two-out interface).
    // 3: the send on outputs 3-4 and the return on input 2.
    if (layout.inputBuses.size() > 1) {
        layout.inputBuses.getReference(1) = routing >= 2 ? juce::AudioChannelSet::mono() : juce::AudioChannelSet::disabled();
    }
    if (layout.outputBuses.size() > 1) {
        layout.outputBuses.getReference(1) = routing == 3 ? juce::AudioChannelSet::stereo() : juce::AudioChannelSet::disabled();
    }
    return layout;
}

bool ProfilerAudioProcessor::stepSetlist(int delta) {
    auto ids = _presetManager.getSetlist();
    if (ids.isEmpty()) {
        for (int index = 0; index < _presetManager.getCount(); ++index) {
            ids.add(_presetManager.getPreset(index)->id);
        }
    }
    if (ids.isEmpty() || delta == 0) {
        return false;
    }
    const int position = ids.indexOf(_presetManager.getCurrentId());
    const int next = position < 0 ? (delta > 0 ? 0 : ids.size() - 1) : juce::jlimit(0, ids.size() - 1, position + delta);
    if (next == position) {
        return false;
    }
    if (!applyPreset(_presetManager.indexOfId(ids[next]))) {
        return false;
    }
    _stageBroadcaster.sendChangeMessage();
    return true;
}

bool ProfilerAudioProcessor::loadProgram(int program) {
    auto ids = _presetManager.getSetlist();
    if (ids.isEmpty()) {
        for (int index = 0; index < _presetManager.getCount(); ++index) {
            ids.add(_presetManager.getPreset(index)->id);
        }
    }
    if (program < 0 || program >= ids.size() || !applyPreset(_presetManager.indexOfId(ids[program]))) {
        return false;
    }
    _stageBroadcaster.sendChangeMessage();
    return true;
}

juce::File ProfilerAudioProcessor::midiMapFile() const {
    return _presetManager.storageDirectory().getSiblingFile("midi-map.xml");
}

void ProfilerAudioProcessor::logAction(Log::LogLevel level, Log::LogCategory category, const juce::String& message) const {
    _applicationLog.action(level, category, message);
}

void ProfilerAudioProcessor::saveMidiMap() const {
    if (_midiMap.save(midiMapFile()))
        logAction(Log::LogLevel::Info, Log::LogCategory::Io, "MIDI mapping saved.");
    else
        logAction(Log::LogLevel::Error, Log::LogCategory::Io, "MIDI mapping save failed. Check write permissions.");
}

void ProfilerAudioProcessor::setOutputRouting(int routing) {
    const int value = juce::jlimit(0, 3, routing);
    const auto previous = _outputRouting.exchange(value);
    _apvts.state.setProperty("outputRouting", value, nullptr);
    if (previous != value) {
        constexpr const char* modes[] = {"stereo", "mono + DI", "mono + FX send", "stereo + FX send"};
        logAction(Log::LogLevel::Info, Log::LogCategory::Ui, juce::String("Output routing: ") + modes[previous] + " -> " + modes[value]);
    }
}

void ProfilerAudioProcessor::stageParameter(int index) noexcept {
    _applicationLog.midiParameter(index);
}

void ProfilerAudioProcessor::stageLooper(StageControl::Action action) {
    switch (action) {
        case StageControl::Action::LooperMain:
            _applicationLog.record(Log::Event::MidiLooperMain);
            _fx.looperCommandNow(FxDsp::LooperCommand::RecordPlayDub);
            break;
        case StageControl::Action::LooperStop:
            _applicationLog.record(Log::Event::MidiLooperStop);
            _fx.looperCommandNow(FxDsp::LooperCommand::Stop);
            break;
        case StageControl::Action::LooperUndo:
            _applicationLog.record(Log::Event::MidiLooperUndo);
            _fx.looperCommandNow(FxDsp::LooperCommand::Undo);
            break;
        case StageControl::Action::LooperClear:
            _applicationLog.record(Log::Event::MidiLooperClear);
            _fx.looperCommandNow(FxDsp::LooperCommand::Clear);
            break;
        default:
            break;
    }
}

void ProfilerAudioProcessor::stageTap(double seconds) {
    const double bpm = _midiTap.tap(seconds);
    if (bpm > 0.0) {
        if (auto* parameter = _apvts.getParameter("tempo")) {
            _applicationLog.record(Log::Event::MidiTempo);
            parameter->setValueNotifyingHost(parameter->convertTo0to1((float)bpm));
        }
    }
}

void ProfilerAudioProcessor::timerCallback() {
    handleStageEvents();
}

void ProfilerAudioProcessor::handleStageEvents() {
    StageControl::Event event;
    while (_midiMap.nextEvent(event)) {
        switch (event.action) {
            case StageControl::Action::Scene:
                logAction(Log::LogLevel::Info, Log::LogCategory::Host, "MIDI scene recall requested.");
                recallScene(event.value);
                break;
            case StageControl::Action::PresetNext:
                logAction(Log::LogLevel::Info, Log::LogCategory::Host, "MIDI next preset requested.");
                stepSetlist(1);
                break;
            case StageControl::Action::PresetPrevious:
                logAction(Log::LogLevel::Info, Log::LogCategory::Host, "MIDI previous preset requested.");
                stepSetlist(-1);
                break;
            case StageControl::Action::Program:
                logAction(Log::LogLevel::Info, Log::LogCategory::Host, "MIDI program change: " + juce::String(event.value));
                loadProgram(event.value);
                break;
            default:
                break;
        }
    }
    _applicationLog.flush(_spectra.isLoaded());
}

void ProfilerAudioProcessor::looperCommand(FxDsp::LooperCommand command) {
    _fx.looperCommand(command);
    constexpr const char* commands[] = {"record/play/overdub", "stop", "play", "undo", "clear"};
    const auto index = static_cast<int>(command) - 1;
    if (index >= 0 && index < static_cast<int>(std::size(commands)))
        logAction(Log::LogLevel::Info, Log::LogCategory::Ui, juce::String("Looper: ") + commands[index]);
}

void ProfilerAudioProcessor::readLooper(FxDsp::LooperSnapshot& snapshot) const noexcept {
    _fx.readLooper(snapshot);
}

bool ProfilerAudioProcessor::readFxMeter(SignalChain::Stage stage, float& levelDb, float& reductionDb) const {
    return _fx.readMeter(stage, levelDb, reductionDb);
}

void ProfilerAudioProcessor::updateReportedLatency() {
    const auto layout = getChainLayout();
    const auto route = getParallelRoute();
    int latency = 0;
    if (!route.active()) {
        latency = latencyRange(layout, 0, SignalChain::movableSlotCount, false);
    } else {
        latency = latencyRange(layout, 0, route.splitAfter + 1, true);
        const auto pathA = latencyRange(layout, route.splitAfter + 1, route.mergeAfter + 1, true);
        const auto pathB = latencyPathB(route, true);
        latency += juce::jmax(pathA, pathB);
        latency += latencyRange(layout, route.mergeAfter + 1, SignalChain::movableSlotCount, true);
    }
    if (latency != _reportedLatency) {
        _reportedLatency = latency;
        setLatencySamples(latency);
    }
}

SignalChain::Layout ProfilerAudioProcessor::getChainLayout() const noexcept {
    std::uint64_t packed = 0;
    std::uint16_t extra = 0;
    for (int attempt = 0; attempt < 8; ++attempt) {
        const auto first = _chainLayoutSequence.load(std::memory_order_acquire);
        packed = _chainLayoutPacked.load(std::memory_order_relaxed);
        extra = _chainLayoutExtra.load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if ((first & 1u) == 0u && _chainLayoutSequence.load(std::memory_order_relaxed) == first) {
            break;
        }
    }
    return SignalChain::Layout::fromPacked(packed, extra);
}

void ProfilerAudioProcessor::updateLooperNeed(const SignalChain::Layout& layout) {
    bool wanted = layout.contains(SignalChain::Stage::Looper);
    for (const auto& fork : getForkGraph().forks) {
        for (const auto stage : fork.laneB) {
            wanted = wanted || stage == SignalChain::Stage::Looper;
        }
    }
    _fx.setLooperWanted(wanted);
}

void ProfilerAudioProcessor::storeChainLayout(const SignalChain::Layout& layout) {
    _chainLayoutSequence.fetch_add(1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    _chainLayoutPacked.store(layout.packed(), std::memory_order_relaxed);
    _chainLayoutExtra.store(layout.packedExtra(), std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    _chainLayoutSequence.fetch_add(1, std::memory_order_release);
    updateLooperNeed(layout);
}

SignalChain::ParallelRoute ProfilerAudioProcessor::getParallelRoute() const noexcept {
    return SignalChain::ParallelRoute::fromPacked(_routeHeader.load(std::memory_order_relaxed),
                                                  _routePathB.load(std::memory_order_relaxed));
}

void ProfilerAudioProcessor::setParallelRoute(const SignalChain::ParallelRoute& route) {
    SignalChain::ParallelRoute clean;
    clean.splitAfter = juce::jlimit(-1, SignalChain::movableSlotCount - 1, route.splitAfter);
    clean.mergeAfter = juce::jlimit(-1, SignalChain::movableSlotCount - 1, route.mergeAfter);
    if (clean.mergeAfter < 0 || clean.mergeAfter >= SignalChain::movableSlotCount ||
        clean.mergeAfter <= clean.splitAfter) {
        clean.splitAfter = -1;
        clean.mergeAfter = -1;
    }
    for (int index = 0; index < SignalChain::ParallelRoute::pathBCount; ++index) {
        const auto stage = route.pathBAt(index);
        clean.pathB[static_cast<size_t>(index)] =
            SignalChain::isEffectStage(stage) ? stage : SignalChain::Stage::Empty;
    }

    const auto previous = getParallelRoute();
    auto bypass = _routeBypass.load(std::memory_order_relaxed);
    for (int index = 0; index < SignalChain::ParallelRoute::pathBCount; ++index) {
        if (previous.pathBAt(index) != clean.pathBAt(index)) {
            bypass = static_cast<std::uint8_t>(bypass & ~(1u << index));
        }
    }
    _routeBypass.store(bypass, std::memory_order_relaxed);
    SignalChain::ForkGraph previousGraph;
    {
        const juce::ScopedLock lock(_forkLock);
        previousGraph = _forkGraph;
        clean.mix = juce::jlimit(0.0f, 1.0f, route.mix);
        _forkGraph = SignalChain::graphFromRoute(clean);
        SignalChain::pruneEmptyForks(_forkGraph);
    }
    suspendProcessing(true);
    diffPathBSlots(previousGraph, getForkGraph());
    bindSharedOwners();
    suspendProcessing(false);
    if (getForkGraph().forks.empty()) {
        clean.splitAfter = -1;
        clean.mergeAfter = -1;
        clean.clearPathB();
    }
    _routeHeader.store(clean.packedHeader(), std::memory_order_relaxed);
    _routePathB.store(clean.packedPathB(), std::memory_order_relaxed);
    writeRouteState(_apvts.state, clean.packedHeader(), clean.packedPathB(), bypass);
    syncAmpCopies();
}

void ProfilerAudioProcessor::clearParallelRoute() {
    _routeHeader.store(0, std::memory_order_relaxed);
    _routePathB.store(0, std::memory_order_relaxed);
    _routeBypass.store(0, std::memory_order_relaxed);
    writeRouteState(_apvts.state, 0, 0, 0);
    {
        const juce::ScopedLock lock(_forkLock);
        _forkGraph = {};
    }
    syncAmpCopies();
}

SignalChain::ForkGraph ProfilerAudioProcessor::getForkGraph() const {
    const juce::ScopedLock lock(_forkLock);
    return _forkGraph;
}

void ProfilerAudioProcessor::setForkGraph(const SignalChain::ForkGraph& graph) {
    SignalChain::ForkGraph valid;
    auto sorted = graph;
    SignalChain::pruneEmptyForks(sorted);
    SignalChain::sortForks(sorted);
    for (auto fork : sorted.forks) {
        fork.mix = juce::jlimit(0.0f, 1.0f, fork.mix);
        if (!SignalChain::forkIntervalFits(valid, fork.row, fork.splitGap, fork.mergeGap)) {
            continue;
        }
        valid.forks.push_back(fork);
    }
    SignalChain::ForkGraph previous;
    {
        const juce::ScopedLock lock(_forkLock);
        previous = _forkGraph;
        _forkGraph = valid;
    }
    const auto bypass = remapPathBypass(previous, valid, _routeBypass.load(std::memory_order_relaxed));
    _routeBypass.store(bypass, std::memory_order_relaxed);
    if (valid.forks.empty()) {
        _routeHeader.store(0, std::memory_order_relaxed);
        _routePathB.store(0, std::memory_order_relaxed);
        writeRouteState(_apvts.state, 0, 0, bypass);
    } else {
        const auto route = SignalChain::routeFromFork(valid.forks.front());
        _routeHeader.store(route.packedHeader(), std::memory_order_relaxed);
        _routePathB.store(route.packedPathB(), std::memory_order_relaxed);
        writeRouteState(_apvts.state, route.packedHeader(), route.packedPathB(), bypass);
    }
    suspendProcessing(true);
    diffPathBSlots(previous, valid);
    bindSharedOwners();
    suspendProcessing(false);
    syncAmpCopies();
    updateLooperNeed(getChainLayout());
}

void ProfilerAudioProcessor::replacePathBStage(int visualIndex, SignalChain::Stage stage) {
    auto graph = getForkGraph();
    const auto stored = SignalChain::isEffectStage(stage) ? stage : SignalChain::Stage::Empty;
    const auto previous = SignalChain::forkLaneStage(graph, visualIndex);
    if (previous == stored) {
        return;
    }
    if (!SignalChain::setForkLaneStage(graph, visualIndex, stored)) {
        logAction(Log::LogLevel::Warning, Log::LogCategory::Ui, "Block placement rejected: no parallel route at this position.");
        return;
    }
    logSlotChange(SignalChain::pathBSlotForIndex(visualIndex), previous, stored);
    if (visualIndex >= 0 && visualIndex < SignalChain::ParallelRoute::pathBCount) {
        const auto mask = static_cast<std::uint8_t>(_routeBypass.load(std::memory_order_relaxed) & ~(1u << visualIndex));
        _routeBypass.store(mask, std::memory_order_relaxed);
    }
    SignalChain::pruneEmptyForks(graph);
    setForkGraph(graph);
}

void ProfilerAudioProcessor::setChainLayout(const SignalChain::Layout& layout) {
    const auto valid = layout.isValid() ? layout : SignalChain::Layout{};
    const auto stored = SignalChain::Layout::fromPacked(valid.packed(), valid.packedExtra());
    const auto previous = getChainLayout();
    auto mask = _slotBypassMask.load(std::memory_order_relaxed);
    for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
        const auto slot = SignalChain::chainSlotForMovableIndex(index);
        if (previous.atSlot(slot) != stored.atSlot(slot)) {
            mask = static_cast<std::uint16_t>(mask & ~(1u << index));
        }
    }
    _slotBypassMask.store(mask, std::memory_order_relaxed);
    storeChainLayout(stored);
    writeChainLayout(_apvts.state, stored.packed(), stored.packedExtra());
    writeChainBypass(_apvts.state, mask);
    suspendProcessing(true);
    diffChainSlots(previous, stored);
    bindSharedOwners();
    suspendProcessing(false);
    syncAmpCopies();
}

namespace {
juce::String blockPosition(SignalChain::BlockRef ref) {
    return juce::String(ref.laneB ? "B" : "A") + juce::String(SignalChain::movableForFork(ref.row, ref.column) + 1);
}

SignalChain::BlockRef mainBlock(int index) {
    return {false, SignalChain::forkRowForMovable(index), SignalChain::forkColumnForMovable(index)};
}

SignalChain::BlockRef pathBlock(const SignalChain::ForkGraph& graph, int index) {
    for (const auto& fork : graph.forks) {
        if (index < fork.columnCount())
            return {true, fork.row, fork.splitGap + index, fork.id};
        index -= fork.columnCount();
    }
    return {true, -1, -1};
}
}  // namespace

void ProfilerAudioProcessor::logBlockMove(SignalChain::Stage stage, SignalChain::BlockRef from, SignalChain::BlockRef to, bool swapped) {
    logAction(Log::LogLevel::Info, Log::LogCategory::Ui, juce::String(swapped ? "Swapped " : "Moved ") + Fx::captionFor(stage) + " from " + blockPosition(from) + " to " + blockPosition(to));
}

void ProfilerAudioProcessor::logSlotChange(int slot, SignalChain::Stage before, SignalChain::Stage after) {
    if (before == after)
        return;
    const auto pathB = SignalChain::pathBIndexForSlot(slot);
    const auto position = blockPosition(pathB >= 0 ? pathBlock(getForkGraph(), pathB)
                                                   : mainBlock(SignalChain::movableIndexForSlot(slot)));
    juce::String message;
    if (before == SignalChain::Stage::Empty)
        message = juce::String("Added ") + Fx::captionFor(after) + " at " + position;
    else if (after == SignalChain::Stage::Empty)
        message = juce::String("Removed ") + Fx::captionFor(before) + " from " + position;
    else
        message = juce::String("Replaced ") + Fx::captionFor(before) + " with " + Fx::captionFor(after) + " at " + position;
    logAction(Log::LogLevel::Info, Log::LogCategory::Ui, message);
}

void ProfilerAudioProcessor::swapChainSlots(int fromSlot, int toSlot) {
    const int fromBit = SignalChain::movableIndexForSlot(fromSlot);
    const int toBit = SignalChain::movableIndexForSlot(toSlot);
    if (fromBit < 0 || toBit < 0 || fromBit == toBit) {
        if (fromBit < 0 || toBit < 0)
            logAction(Log::LogLevel::Warning, Log::LogCategory::Ui, "Block move rejected: invalid slot.");
        return;
    }

    auto mask = _slotBypassMask.load(std::memory_order_relaxed);
    const bool fromBypassed = (mask & (1u << fromBit)) != 0;
    const bool toBypassed = (mask & (1u << toBit)) != 0;
    if (fromBypassed) {
        mask = static_cast<std::uint16_t>(mask | (1u << toBit));
    } else {
        mask = static_cast<std::uint16_t>(mask & ~(1u << toBit));
    }
    if (toBypassed) {
        mask = static_cast<std::uint16_t>(mask | (1u << fromBit));
    } else {
        mask = static_cast<std::uint16_t>(mask & ~(1u << fromBit));
    }
    _slotBypassMask.store(mask, std::memory_order_relaxed);

    auto layout = getChainLayout();
    const auto source = layout.atSlot(fromSlot);
    const auto destination = layout.atSlot(toSlot);
    layout.moveSlot(fromSlot, toSlot);
    storeChainLayout(layout);
    writeChainLayout(_apvts.state, layout.packed(), layout.packedExtra());
    writeChainBypass(_apvts.state, mask);
    swapSlotPrograms(fromSlot, toSlot);
    syncAmpCopies();
    if (source != SignalChain::Stage::Empty)
        logBlockMove(source, mainBlock(fromBit), mainBlock(toBit), destination != SignalChain::Stage::Empty);
    else if (destination != SignalChain::Stage::Empty)
        logBlockMove(destination, mainBlock(toBit), mainBlock(fromBit), false);
}

bool ProfilerAudioProcessor::isChainSlotBypassed(int chainSlot) const noexcept {
    const auto pathB = SignalChain::pathBIndexForSlot(chainSlot);
    if (pathB >= 0) {
        return isPathBBypassed(pathB);
    }
    const int bit = SignalChain::movableIndexForSlot(chainSlot);
    if (bit < 0) {
        return false;
    }
    return (_slotBypassMask.load(std::memory_order_relaxed) & (1u << bit)) != 0;
}

void ProfilerAudioProcessor::setChainSlotBypassed(int chainSlot, bool bypassed) {
    const auto pathB = SignalChain::pathBIndexForSlot(chainSlot);
    if (isChainSlotBypassed(chainSlot) != bypassed) {
        const auto graph = pathB >= 0 ? getForkGraph() : SignalChain::ForkGraph{};
        const auto stage = pathB >= 0 ? SignalChain::forkLaneStage(graph, pathB) : getChainLayout().atSlot(chainSlot);
        if (stage != SignalChain::Stage::Empty)
            logAction(Log::LogLevel::Info, Log::LogCategory::Ui, juce::String(bypassed ? "Bypassed " : "Enabled ") + Fx::captionFor(stage) + " at " + blockPosition(pathB >= 0 ? pathBlock(graph, pathB) : mainBlock(SignalChain::movableIndexForSlot(chainSlot))));
    }
    if (pathB >= 0) {
        auto mask = _routeBypass.load(std::memory_order_relaxed);
        if (bypassed) {
            mask = static_cast<std::uint8_t>(mask | (1u << pathB));
        } else {
            mask = static_cast<std::uint8_t>(mask & ~(1u << pathB));
        }
        _routeBypass.store(mask, std::memory_order_relaxed);
        writeRouteState(_apvts.state,
                        _routeHeader.load(std::memory_order_relaxed),
                        _routePathB.load(std::memory_order_relaxed),
                        mask);
        return;
    }
    const int bit = SignalChain::movableIndexForSlot(chainSlot);
    if (bit < 0) {
        return;
    }
    auto mask = _slotBypassMask.load(std::memory_order_relaxed);
    if (bypassed) {
        mask = static_cast<std::uint16_t>(mask | (1u << bit));
    } else {
        mask = static_cast<std::uint16_t>(mask & ~(1u << bit));
    }
    _slotBypassMask.store(mask, std::memory_order_relaxed);
    writeChainBypass(_apvts.state, mask);
}

void ProfilerAudioProcessor::toggleChainSlotBypass(int chainSlot) {
    setChainSlotBypassed(chainSlot, !isChainSlotBypassed(chainSlot));
}

void ProfilerAudioProcessor::clearChainSlot(int slot) {
    const auto pathB = SignalChain::pathBIndexForSlot(slot);
    if (pathB >= 0) {
        replacePathBStage(pathB, SignalChain::Stage::Empty);
        return;
    }
    auto layout = getChainLayout();
    logSlotChange(slot, layout.atSlot(slot), SignalChain::Stage::Empty);
    layout.clear(slot);
    setChainLayout(layout);
}

void ProfilerAudioProcessor::clearAllChainBlocks() {
    auto layout = getChainLayout();
    layout.clearAll();
    setChainLayout(layout);
    clearParallelRoute();
    logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Cleared all chain blocks.");
}

void ProfilerAudioProcessor::setEqBypassed(bool bypassed) {
    for (auto& eqChain : _eqChains) {
        eqChain.setBypassed<LowShelf>(bypassed);
        eqChain.setBypassed<Peak1>(bypassed);
        eqChain.setBypassed<Peak2>(bypassed);
        eqChain.setBypassed<Peak3>(bypassed);
        eqChain.setBypassed<Peak4>(bypassed);
        eqChain.setBypassed<HighShelf>(bypassed);
    }
}

void ProfilerAudioProcessor::syncAmpCopies(bool force) {
    juce::ignoreUnused(force);
    {
        const juce::ScopedLock ampLock(_ampModelLock);
        _ampCopies.clear();
    }

    // Each block owns its own engine. Extra chain copies of one shared network would make
    // two amp blocks play the same model.
    _spectraAmp.setInstanceCount(1);
    _spectraPedal.setInstanceCount(1);
    for (auto& engine : _slotPedal) {
        if (engine != nullptr) {
            engine->setInstanceCount(1);
        }
    }
    for (auto& engine : _slotAmp) {
        if (engine != nullptr) {
            engine->setInstanceCount(1);
        }
    }
}

void ProfilerAudioProcessor::resetChainLayout() {
    setChainLayout({});
    clearParallelRoute();
    logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Reset signal chain.");
}

void ProfilerAudioProcessor::placeChainStage(SignalChain::Stage stage, int slot) {
    const auto pathB = SignalChain::pathBIndexForSlot(slot);
    if (!SignalChain::isEffectStage(stage) || (!SignalChain::isMovableSlot(slot) && pathB < 0)) {
        logAction(Log::LogLevel::Warning, Log::LogCategory::Ui, "Block placement rejected: invalid block or slot.");
        return;
    }
    if (pathB >= 0) {
        replacePathBStage(pathB, stage);
        return;
    }
    auto layout = getChainLayout();
    logSlotChange(slot, layout.atSlot(slot), stage);
    layout.place(stage, slot);
    setChainLayout(layout);
}

void ProfilerAudioProcessor::processGateStage(juce::dsp::ProcessContextReplacing<float>& context) {
    if (!_chain.isBypassed<NoiseGate>()) {
        _chain.get<NoiseGate>().process(context);
    }
}

void ProfilerAudioProcessor::processAmpStage(float* channel,
                                             int numSamples,
                                             int instance,
                                             int slot,
                                             bool slotEnabled,
                                             bool sharedGain,
                                             float ampGain) {
    juce::ignoreUnused(ampGain);
    if (channel == nullptr || numSamples <= 0) {
        return;
    }

    const bool slotKnown = slot >= 0 && slot < kSlotPrograms;
    const auto& audio = _slotAudio[static_cast<size_t>(slotKnown ? slot : 0)];
    const float gainDb = stageKnob(SignalChain::Stage::Amp, slot, _gainParam, audio.ampGain);
    float* channels[] = {channel};
    juce::dsp::AudioBlock<float> block(channels, 1, static_cast<size_t>(numSamples));
    juce::dsp::ProcessContextReplacing<float> context(block);
    if (sharedGain && readsLiveSlot(SignalChain::Stage::Amp, slot)) {
        auto& gain = _chain.get<Gain>();
        for (int sample = 0; sample < numSamples; ++sample) {
            channel[sample] = gain.processSample(channel[sample]);
        }
    } else {
        juce::FloatVectorOperations::multiply(channel, juce::Decibels::decibelsToGain(gainDb), numSamples);
    }

    const auto mixIndex = static_cast<size_t>(juce::jlimit(0, kChainCopies - 1, instance));
    auto& wetMix = _ampWetMix[mixIndex];
    const bool ampEnabled = slotEnabled && stageKnob(SignalChain::Stage::Amp, slot, _isAmpEnabledParam, audio.ampOn) > 0.5f;
    wetMix.setTargetValue(ampEnabled ? 1.0f : 0.0f);

    auto& condition = _ampConditions[mixIndex];
    condition.set(static_cast<int>(std::lround(stageKnob(SignalChain::Stage::Amp, slot, _conditionProfileParam, audio.conditionProfile))),
                  stageKnob(SignalChain::Stage::Amp, slot, _conditionAmountParam, audio.conditionAmount) * 0.01f);
    auto& driven = _ampInputScratch[mixIndex];
    auto& wetBuffer = _ampWetScratch[mixIndex];
    if (static_cast<int>(driven.size()) < numSamples || static_cast<int>(wetBuffer.size()) < numSamples) {
        wetMix.skip(numSamples);
        _dcBlockers[mixIndex].process(context);
        return;
    }

    auto mixConditioned = [&]() {
        condition.processPost(wetBuffer.data(), numSamples);
        for (int i = 0; i < numSamples; ++i) {
            const float dry = channel[i];
            float wet = wetBuffer[static_cast<size_t>(i)];
            if (!std::isfinite(wet)) {
                wet = dry;
            }
            const float mix = wetMix.getNextValue();
            channel[i] = dry + (wet - dry) * mix;
        }
    };

    SpectraAmp* spectra = ampEngineFor(slot);
    if (spectra != nullptr && spectra->isLoaded()) {
        spectra->setLevelMatch(stageKnob(SignalChain::Stage::Amp, slot, _ampLevelMatchParam, audio.ampMatch) > 0.5f);
        juce::FloatVectorOperations::copy(driven.data(), channel, numSamples);
        condition.processPre(driven.data(), numSamples);
        if (spectra->render(0, driven.data(), wetBuffer.data(), numSamples)) {
            mixConditioned();
        } else {
            wetMix.skip(numSamples);
        }
        _dcBlockers[mixIndex].process(context);
        return;
    }

    {
        const bool sharedAmp = usesSharedAmp(slot);
        const juce::ScopedLock ampLock(_ampModelLock);
        auto* model = sharedAmp ? _neuralAmp.get() : nullptr;
        auto inputSkip = _ampInputSkip;
        auto inputGain = _ampInputGain;
        auto outputGain = _ampOutputGain;
        bool neuralLoaded = sharedAmp && _ampLoaded && model != nullptr;
        if (!sharedAmp && slotKnown && _slotAudio[static_cast<size_t>(slot)].ampNeural.load(std::memory_order_acquire)) {
            model = _slotNeural[static_cast<size_t>(slot)].get();
            inputSkip = _slotAudio[static_cast<size_t>(slot)].ampSkip.load(std::memory_order_relaxed);
            inputGain = _slotAudio[static_cast<size_t>(slot)].ampIn.load(std::memory_order_relaxed);
            outputGain = _slotAudio[static_cast<size_t>(slot)].ampOut.load(std::memory_order_relaxed);
            neuralLoaded = model != nullptr;
        }

        if (neuralLoaded && model != nullptr) {
            // Keep the recurrent state tracking the input while the block is bypassed.
            // Freezing it makes the amp take seconds to recover when it is switched back on.
            for (int i = 0; i < numSamples; ++i) {
                driven[static_cast<size_t>(i)] = channel[i] * inputGain;
            }
            condition.processPre(driven.data(), numSamples);
            for (int i = 0; i < numSamples; ++i) {
                const float inputSample[] = {driven[static_cast<size_t>(i)]};
                model->forward(inputSample);
                float wet = model->getOutputs()[0];

                if (!std::isfinite(wet)) {
                    model->reset();
                    wet = 0.0f;
                }

                // CoreAudioML / AIDA models store a residual in in_skip: the network
                // predicts the difference, and the input channels are added back.
                if (inputSkip > 0) {
                    wet += channel[i] * inputGain;
                }
                wet *= outputGain;
                wetBuffer[static_cast<size_t>(i)] = std::isfinite(wet) ? wet : channel[i];
            }
            mixConditioned();
        } else {
            wetMix.skip(numSamples);
        }
    }

    _dcBlockers[mixIndex].process(context);
}

void ProfilerAudioProcessor::processCabStage(float* channel, int numSamples, int instance, int slot, bool slotEnabled) {
    juce::ignoreUnused(instance);
    const bool slotKnown = slot >= 0 && slot < kSlotPrograms;
    const auto& audio = _slotAudio[static_cast<size_t>(slotKnown ? slot : 0)];
    const bool cabEnabled = slotEnabled && stageKnob(SignalChain::Stage::Cab, slot, _isCabEnabledParam, audio.cabOn) > 0.5f;
    if (channel == nullptr || numSamples <= 0 || !slotKnown || !isIrLoadedAt(slot) || !cabEnabled) {
        return;
    }

    float* channels[] = {channel};
    juce::dsp::AudioBlock<float> block(channels, 1, static_cast<size_t>(numSamples));
    juce::dsp::ProcessContextReplacing<float> context(block);
    _cabConvolvers[static_cast<size_t>(slot)].process(context);
    _cabLowCuts[static_cast<size_t>(slot)].process(context);
}

void ProfilerAudioProcessor::processEqStage(float* channel, int numSamples, int instance, int slot, bool slotEnabled) {
    juce::ignoreUnused(instance);
    if (channel == nullptr || numSamples <= 0 || !slotEnabled || slot < 0 || slot >= kSlotPrograms) {
        return;
    }
    if (stageKnob(SignalChain::Stage::Eq, slot, _isEqEnabledParam, _slotAudio[static_cast<size_t>(slot)].eqOn) <= 0.5f) {
        return;
    }
    float* channels[] = {channel};
    juce::dsp::AudioBlock<float> block(channels, 1, static_cast<size_t>(numSamples));
    juce::dsp::ProcessContextReplacing<float> context(block);
    _eqChains[static_cast<size_t>(slot)].process(context);
}

void ProfilerAudioProcessor::processPedalStage(float* channel,
                                               int numSamples,
                                               int instance,
                                               int slot,
                                               bool slotEnabled) {
    const bool slotKnown = slot >= 0 && slot < kSlotPrograms;
    const auto& audio = _slotAudio[static_cast<size_t>(slotKnown ? slot : 0)];
    if (channel == nullptr || numSamples <= 0 || !slotEnabled ||
        stageKnob(SignalChain::Stage::Pedal, slot, _isPedalEnabledParam, audio.pedalOn) <= 0.5f) {
        return;
    }

    const auto index = static_cast<size_t>(juce::jlimit(0, kChainCopies - 1, instance));
    if (auto* engine = pedalEngineFor(slot); engine != nullptr && engine->isLoaded()) {
        auto& input = _pedalInputScratch[index];
        auto& wet = _pedalWetScratch[index];
        if (static_cast<int>(input.size()) < numSamples || static_cast<int>(wet.size()) < numSamples) {
            return;
        }
        juce::FloatVectorOperations::copy(input.data(), channel, numSamples);
        if (!engine->render(0, input.data(), wet.data(), numSamples)) {
            return;
        }
        const auto level = juce::Decibels::decibelsToGain(stageKnob(SignalChain::Stage::Pedal, slot, _pedalLevelParam, audio.pedalLevel));
        for (int i = 0; i < numSamples; ++i) {
            const float sample = wet[static_cast<size_t>(i)];
            if (std::isfinite(sample)) {
                channel[i] = sample * level;
            }
        }
        return;
    }

    const auto driveIndex = static_cast<size_t>(juce::jlimit(0, kSlotPrograms - 1, slotKnown ? slot : 0));
    const auto model = (int)std::lround(stageKnob(SignalChain::Stage::Pedal, slot, _pedalModelParam, audio.pedalModel));
    _pedalDrives[driveIndex].process(channel,
                                     numSamples,
                                     model,
                                     stageKnob(SignalChain::Stage::Pedal, slot, _pedalDriveParam, audio.pedalDrive),
                                     stageKnob(SignalChain::Stage::Pedal, slot, _pedalToneParam, audio.pedalTone),
                                     stageKnob(SignalChain::Stage::Pedal, slot, _pedalLevelParam, audio.pedalLevel));
}

void ProfilerAudioProcessor::noteStage(SignalChain::Stage stage, StageCursor& cursor) const noexcept {
    switch (stage) {
        case SignalChain::Stage::Amp:
            ++cursor.amp;
            break;
        case SignalChain::Stage::Cab:
            ++cursor.cab;
            break;
        case SignalChain::Stage::Eq:
            ++cursor.eq;
            break;
        case SignalChain::Stage::Pedal:
            ++cursor.pedal;
            break;
        case SignalChain::Stage::Empty:
            break;
        default: {
            const auto index = static_cast<size_t>(static_cast<int>(stage));
            if (index < cursor.fx.size()) {
                ++cursor.fx[index];
            }
            break;
        }
    }
}

void ProfilerAudioProcessor::advanceCursor(const SignalChain::Layout& layout,
                                           int begin,
                                           int end,
                                           StageCursor& cursor) const noexcept {
    for (int index = begin; index < end; ++index) {
        noteStage(layout.atSlot(SignalChain::chainSlotForMovableIndex(index)), cursor);
    }
}

int ProfilerAudioProcessor::latencyFor(SignalChain::Stage stage, bool slotBypassed, bool includeCab, int slot) const {
    if (slotBypassed || stage == SignalChain::Stage::Empty) {
        return 0;
    }
    int latency = _fx.latencySamplesFor(stage);
    if (stage == SignalChain::Stage::Amp) {
        if (const auto* engine = ampEngineFor(slot); engine != nullptr && engine->isLoaded()) {
            latency += engine->latencySamples();
        }
    }
    if (stage == SignalChain::Stage::Pedal && isStageEnabledAt(slot, SignalChain::Stage::Pedal)) {
        if (const auto* engine = pedalEngineFor(slot); engine != nullptr && engine->isLoaded()) {
            latency += engine->latencySamples();
        } else if (slot >= 0 && slot < kSlotPrograms) {
            latency += _pedalDrives[static_cast<size_t>(slot)].latencySamples();
        }
    }
    if (includeCab && stage == SignalChain::Stage::Cab && isIrLoadedAt(slot) &&
        isStageEnabledAt(slot, SignalChain::Stage::Cab) && slot >= 0 && slot < kSlotPrograms) {
        latency += _cabConvolvers[static_cast<size_t>(slot)].getLatency();
    }
    return latency;
}

int ProfilerAudioProcessor::latencyRange(const SignalChain::Layout& layout,
                                         int begin,
                                         int end,
                                         bool includeCab) const {
    int latency = 0;
    for (int index = begin; index < end; ++index) {
        const auto slot = SignalChain::chainSlotForMovableIndex(index);
        latency += latencyFor(layout.atSlot(slot), isChainSlotBypassed(slot), includeCab, slot);
    }
    return latency;
}

int ProfilerAudioProcessor::latencyPathB(const SignalChain::ParallelRoute& route, bool includeCab) const {
    int latency = 0;
    for (int index = 0; index < SignalChain::ParallelRoute::pathBCount; ++index) {
        latency += latencyFor(route.pathBAt(index), isPathBBypassed(index), includeCab, SignalChain::pathBSlotForIndex(index));
    }
    return latency;
}

bool ProfilerAudioProcessor::rangeHas(const SignalChain::Layout& layout,
                                      int begin,
                                      int end,
                                      SignalChain::Stage stage) const noexcept {
    for (int index = begin; index < end; ++index) {
        if (layout.atSlot(SignalChain::chainSlotForMovableIndex(index)) == stage) {
            return true;
        }
    }
    return false;
}

bool ProfilerAudioProcessor::pathBHas(const SignalChain::ParallelRoute& route, SignalChain::Stage stage) const noexcept {
    for (const auto candidate : route.pathB) {
        if (candidate == stage) {
            return true;
        }
    }
    return false;
}

bool ProfilerAudioProcessor::rangeIsHeavy(const SignalChain::Layout& layout, int begin, int end) const {
    for (int index = begin; index < end; ++index) {
        const auto slot = SignalChain::chainSlotForMovableIndex(index);
        const auto stage = layout.atSlot(slot);
        if (stage == SignalChain::Stage::Amp && isAmpLoadedAt(slot)) {
            return true;
        }
        if (stage == SignalChain::Stage::Pedal && !isChainSlotBypassed(slot) && isPedalLoadedAt(slot) &&
            isStageEnabledAt(slot, SignalChain::Stage::Pedal)) {
            return true;
        }
        if (stage == SignalChain::Stage::Cab && !isChainSlotBypassed(slot) && isIrLoadedAt(slot) &&
            isStageEnabledAt(slot, SignalChain::Stage::Cab)) {
            return true;
        }
    }
    return false;
}

bool ProfilerAudioProcessor::pathBIsHeavy(const SignalChain::ParallelRoute& route) const {
    for (int index = 0; index < SignalChain::ParallelRoute::pathBCount; ++index) {
        const auto stage = route.pathBAt(index);
        const auto slot = SignalChain::pathBSlotForIndex(index);
        if (stage == SignalChain::Stage::Amp && isAmpLoadedAt(slot)) {
            return true;
        }
        if (stage == SignalChain::Stage::Pedal && !isPathBBypassed(index) && isPedalLoadedAt(slot) &&
            isStageEnabledAt(slot, SignalChain::Stage::Pedal)) {
            return true;
        }
        if (stage == SignalChain::Stage::Cab && !isPathBBypassed(index) && isIrLoadedAt(slot) &&
            isStageEnabledAt(slot, SignalChain::Stage::Cab)) {
            return true;
        }
    }
    return false;
}

bool ProfilerAudioProcessor::isPathBBypassed(int index) const noexcept {
    if (index < 0 || index >= SignalChain::ParallelRoute::pathBCount) {
        return false;
    }
    return (_routeBypass.load(std::memory_order_relaxed) & (1u << index)) != 0;
}

void ProfilerAudioProcessor::ensureAudioScratch(int numSamples) {
    const auto frames = static_cast<std::size_t>(juce::jmax(1, numSamples));
    for (auto& scratch : _ampInputScratch) {
        if (scratch.size() < frames) {
            scratch.resize(frames);
        }
    }
    for (auto& scratch : _ampWetScratch) {
        if (scratch.size() < frames) {
            scratch.resize(frames);
        }
    }
    for (auto& scratch : _pedalInputScratch) {
        if (scratch.size() < frames) {
            scratch.resize(frames);
        }
    }
    for (auto& scratch : _pedalWetScratch) {
        if (scratch.size() < frames) {
            scratch.resize(frames);
        }
    }
    for (int lane = 0; lane < 2; ++lane) {
        if (_splitLeft[static_cast<size_t>(lane)].size() < frames) {
            _splitLeft[static_cast<size_t>(lane)].resize(frames);
        }
        if (_splitRight[static_cast<size_t>(lane)].size() < frames) {
            _splitRight[static_cast<size_t>(lane)].resize(frames);
        }
    }
}

void ProfilerAudioProcessor::applyAlign(int lane, float* left, float* right, int numSamples, int delaySamples) {
    if (left == nullptr || numSamples <= 0 || delaySamples <= 0) {
        return;
    }
    const auto index = static_cast<size_t>(juce::jlimit(0, 1, lane));
    auto& historyL = _alignLeft[index];
    auto& historyR = _alignRight[index];
    if (historyL.empty() || historyR.empty()) {
        return;
    }
    const int capacity = static_cast<int>(historyL.size());
    const int delay = juce::jmin(delaySamples, capacity - 1);
    int write = _alignWrite[index];
    for (int sample = 0; sample < numSamples; ++sample) {
        historyL[static_cast<size_t>(write)] = left[sample];
        historyR[static_cast<size_t>(write)] = right != nullptr ? right[sample] : left[sample];
        auto read = write - delay;
        if (read < 0) {
            read += capacity;
        }
        left[sample] = historyL[static_cast<size_t>(read)];
        if (right != nullptr) {
            right[sample] = historyR[static_cast<size_t>(read)];
        }
        write = (write + 1) % capacity;
    }
    _alignWrite[index] = write;
}

void ProfilerAudioProcessor::startBranchWorker() {
    if (_branchWorker == nullptr) {
        _branchWorker = std::make_unique<BranchWorker>();
    }
    _branchWorker->start();
}

void ProfilerAudioProcessor::stopBranchWorker() {
    if (_branchWorker != nullptr) {
        _branchWorker->stop();
    }
}

void ProfilerAudioProcessor::runBranchJob(void* raw) {
    auto* task = static_cast<BranchTask*>(raw);
    if (task != nullptr && task->processor != nullptr) {
        task->processor->processBranch(*task);
    }
}

void ProfilerAudioProcessor::processBranch(BranchTask& task) {
    ZoneScopedN("Signal path");
    auto foldToMono = [&task]() {
        if (task.right == nullptr) {
            return;
        }
        for (int sample = 0; sample < task.numSamples; ++sample) {
            task.left[sample] = 0.5f * (task.left[sample] + task.right[sample]);
        }
        juce::FloatVectorOperations::copy(task.right, task.left, task.numSamples);
    };
    auto mirror = [&task]() {
        if (task.right != nullptr) {
            juce::FloatVectorOperations::copy(task.right, task.left, task.numSamples);
        }
    };

    auto runStage = [&](SignalChain::Stage stage, bool slotEnabled, int slot) {
        switch (stage) {
            case SignalChain::Stage::Cab:
                foldToMono();
                processCabStage(task.left, task.numSamples, task.cursor.cab++, slot, slotEnabled);
                mirror();
                break;
            case SignalChain::Stage::Eq:
                foldToMono();
                processEqStage(task.left, task.numSamples, task.cursor.eq++, slot, slotEnabled);
                mirror();
                break;
            case SignalChain::Stage::Pedal:
                foldToMono();
                processPedalStage(task.left, task.numSamples, task.cursor.pedal++, slot, slotEnabled);
                mirror();
                break;
            case SignalChain::Stage::Amp:
                foldToMono();
                processAmpStage(task.left,
                                task.numSamples,
                                task.cursor.amp++,
                                slot,
                                slotEnabled,
                                task.sharedGain,
                                task.ampGain);
                mirror();
                break;
            case SignalChain::Stage::Empty:
                break;
            default: {
                const auto stageIndex = static_cast<size_t>(static_cast<int>(stage));
                const int instance = stageIndex < task.cursor.fx.size() ? task.cursor.fx[stageIndex]++ : 0;
                _fx.process(stage,
                            instance,
                            task.left,
                            task.right != nullptr ? task.right : task.left,
                            task.numSamples,
                            slotEnabled,
                            _directInputLeft.data(),
                            _directInputRight.data(),
                            task.lane);
                break;
            }
        }
    };

    if (task.pathB) {
        for (int index = 0; index < SignalChain::ParallelRoute::pathBCount; ++index) {
            const auto slot = SignalChain::pathBSlotForIndex(task.pathBypassOffset + index);
            runStage(task.route.pathBAt(index), !isPathBBypassed(task.pathBypassOffset + index), slot);
        }
        return;
    }

    for (int index = task.begin; index < task.end; ++index) {
        const auto slot = SignalChain::chainSlotForMovableIndex(index);
        runStage(task.layout.atSlot(slot), !isChainSlotBypassed(slot), slot);
    }
}

void ProfilerAudioProcessor::processForkSequence(const SignalChain::Layout& layout,
                                                 const SignalChain::ForkGraph& graph,
                                                 float* left,
                                                 float* right,
                                                 int numSamples,
                                                 float ampGain) {
    auto ordered = graph;
    SignalChain::sortForks(ordered);
    int cursor = 0;
    int visual = 0;
    StageCursor stageCursor{};
    ensureAudioScratch(numSamples);
    for (const auto& fork : ordered.forks) {
        const auto bypassOffset = visual;
        visual += fork.columnCount();
        const auto begin = SignalChain::movableForFork(fork.row, fork.splitGap);
        const auto end = SignalChain::movableForFork(fork.row, fork.mergeGap);
        if (begin < cursor || end <= begin || end > SignalChain::movableSlotCount) {
            continue;
        }
        if (begin > cursor) {
            BranchTask head;
            head.processor = this;
            head.layout = layout;
            head.left = left;
            head.right = right;
            head.numSamples = numSamples;
            head.begin = cursor;
            head.end = begin;
            head.sharedGain = true;
            head.ampGain = ampGain;
            head.cursor = stageCursor;
            processBranch(head);
            stageCursor = head.cursor;
        }

        auto& leftA = _splitLeft[0];
        auto& rightA = _splitRight[0];
        auto& leftB = _splitLeft[1];
        auto& rightB = _splitRight[1];
        std::copy(left, left + numSamples, leftA.begin());
        if (right != nullptr) {
            std::copy(right, right + numSamples, rightA.begin());
        } else {
            std::copy(left, left + numSamples, rightA.begin());
        }
        std::copy(leftA.begin(), leftA.begin() + numSamples, leftB.begin());
        std::copy(rightA.begin(), rightA.begin() + numSamples, rightB.begin());

        float gainA = 1.0f;
        float gainB = 1.0f;
        splitPathGains(std::lround(getParameterValue(_splitModeParam, 0.0f)) >= 1,
                       getParameterValue(_splitRouteParam, 0.5f),
                       gainA,
                       gainB);
        const bool runA = gainA > 0.0001f;
        const bool runB = gainB > 0.0001f;
        if (runA) {
            juce::FloatVectorOperations::multiply(leftA.data(), gainA, numSamples);
            juce::FloatVectorOperations::multiply(rightA.data(), gainA, numSamples);
        } else {
            juce::FloatVectorOperations::clear(leftA.data(), numSamples);
            juce::FloatVectorOperations::clear(rightA.data(), numSamples);
        }
        if (runB) {
            juce::FloatVectorOperations::multiply(leftB.data(), gainB, numSamples);
            juce::FloatVectorOperations::multiply(rightB.data(), gainB, numSamples);
        } else {
            juce::FloatVectorOperations::clear(leftB.data(), numSamples);
            juce::FloatVectorOperations::clear(rightB.data(), numSamples);
        }

        BranchTask pathA;
        pathA.processor = this;
        pathA.layout = layout;
        pathA.left = leftA.data();
        pathA.right = rightA.data();
        pathA.numSamples = numSamples;
        pathA.begin = begin;
        pathA.end = end;
        pathA.sharedGain = false;
        pathA.ampGain = ampGain;
        pathA.lane = 0;
        pathA.cursor = stageCursor;

        auto cursorB = stageCursor;
        advanceCursor(layout, begin, end, cursorB);
        BranchTask pathB;
        pathB.processor = this;
        pathB.layout = layout;
        pathB.route = SignalChain::routeFromFork(fork);
        pathB.left = leftB.data();
        pathB.right = rightB.data();
        pathB.numSamples = numSamples;
        pathB.pathB = true;
        pathB.pathBypassOffset = bypassOffset;
        pathB.sharedGain = false;
        pathB.ampGain = ampGain;
        pathB.lane = 1;
        pathB.cursor = cursorB;
        if (runA) {
            processBranch(pathA);
        } else {
            advanceCursor(layout, begin, end, pathA.cursor);
        }
        if (runB) {
            processBranch(pathB);
        }

        float balanceAL = 1.0f;
        float balanceAR = 1.0f;
        float balanceBL = 1.0f;
        float balanceBR = 1.0f;
        stereoBalance(getParameterValue(_routeAPanParam, 0.0f), balanceAL, balanceAR);
        stereoBalance(getParameterValue(_routeBPanParam, 0.0f), balanceBL, balanceBR);
        const float levelA = juce::Decibels::decibelsToGain(getParameterValue(_routeALevelParam, 0.0f));
        const float levelB = juce::Decibels::decibelsToGain(getParameterValue(_routeBLevelParam, 0.0f)) *
                             (getParameterValue(_routeBPolarityParam, 0.0f) > 0.5f ? -1.0f : 1.0f);
        const float levelMerge = juce::Decibels::decibelsToGain(getParameterValue(_routeLevelParam, 0.0f));
        const auto mix = juce::jlimit(0.0f, 1.0f, fork.mix);
        const float mixA = runA && runB ? 1.0f - mix : 1.0f;
        const float mixB = runA && runB ? mix : 1.0f;
        for (int sample = 0; sample < numSamples; ++sample) {
            left[sample] = (mixA * leftA[static_cast<size_t>(sample)] * balanceAL * levelA +
                            mixB * leftB[static_cast<size_t>(sample)] * balanceBL * levelB) *
                           levelMerge;
            if (right != nullptr) {
                right[sample] = (mixA * rightA[static_cast<size_t>(sample)] * balanceAR * levelA +
                                 mixB * rightB[static_cast<size_t>(sample)] * balanceBR * levelB) *
                                levelMerge;
            }
        }
        stageCursor = pathA.cursor;
        for (int index = 0; index < fork.columnCount(); ++index) {
            noteStage(fork.laneAt(index), stageCursor);
        }
        cursor = end;
    }
    if (cursor < SignalChain::movableSlotCount) {
        BranchTask tail;
        tail.processor = this;
        tail.layout = layout;
        tail.left = left;
        tail.right = right;
        tail.numSamples = numSamples;
        tail.begin = cursor;
        tail.end = SignalChain::movableSlotCount;
        tail.sharedGain = true;
        tail.ampGain = ampGain;
        tail.cursor = stageCursor;
        processBranch(tail);
    }
}

void ProfilerAudioProcessor::processParallel(const SignalChain::Layout& layout,
                                             const SignalChain::ParallelRoute& route,
                                             float* left,
                                             float* right,
                                             int numSamples,
                                             float ampGain) {
    BranchTask trunk;
    trunk.processor = this;
    trunk.layout = layout;
    trunk.left = left;
    trunk.right = right;
    trunk.numSamples = numSamples;
    trunk.begin = 0;
    trunk.end = route.splitAfter + 1;
    trunk.sharedGain = true;
    trunk.ampGain = ampGain;
    processBranch(trunk);

    float gainA = 1.0f;
    float gainB = 1.0f;
    splitPathGains(std::lround(getParameterValue(_splitModeParam, 0.0f)) >= 1,
                   getParameterValue(_splitRouteParam, 0.5f),
                   gainA,
                   gainB);
    const bool runA = gainA > 0.0001f;
    const bool runB = gainB > 0.0001f;

    auto& leftA = _splitLeft[0];
    auto& rightA = _splitRight[0];
    auto& leftB = _splitLeft[1];
    auto& rightB = _splitRight[1];
    std::copy(left, left + numSamples, leftA.begin());
    if (right != nullptr) {
        std::copy(right, right + numSamples, rightA.begin());
    } else {
        std::copy(left, left + numSamples, rightA.begin());
    }
    std::copy(leftA.begin(), leftA.begin() + numSamples, leftB.begin());
    std::copy(rightA.begin(), rightA.begin() + numSamples, rightB.begin());
    if (runA) {
        juce::FloatVectorOperations::multiply(leftA.data(), gainA, numSamples);
        juce::FloatVectorOperations::multiply(rightA.data(), gainA, numSamples);
    } else {
        juce::FloatVectorOperations::clear(leftA.data(), numSamples);
        juce::FloatVectorOperations::clear(rightA.data(), numSamples);
    }
    if (runB) {
        juce::FloatVectorOperations::multiply(leftB.data(), gainB, numSamples);
        juce::FloatVectorOperations::multiply(rightB.data(), gainB, numSamples);
    } else {
        juce::FloatVectorOperations::clear(leftB.data(), numSamples);
        juce::FloatVectorOperations::clear(rightB.data(), numSamples);
    }

    BranchTask pathA;
    pathA.processor = this;
    pathA.layout = layout;
    pathA.left = leftA.data();
    pathA.right = rightA.data();
    pathA.numSamples = numSamples;
    pathA.begin = route.splitAfter + 1;
    pathA.end = route.mergeAfter + 1;
    pathA.sharedGain = false;
    pathA.ampGain = ampGain;
    pathA.lane = 0;
    advanceCursor(layout, 0, pathA.begin, pathA.cursor);

    BranchTask pathB;
    pathB.processor = this;
    pathB.layout = layout;
    pathB.route = route;
    pathB.left = leftB.data();
    pathB.right = rightB.data();
    pathB.numSamples = numSamples;
    pathB.pathB = true;
    pathB.sharedGain = false;
    pathB.ampGain = ampGain;
    pathB.lane = 1;
    advanceCursor(layout, 0, SignalChain::movableSlotCount, pathB.cursor);

    const bool legacyAmp = !_spectraAmp.isLoaded() && _ampLoaded &&
                           ((runA && rangeHas(layout, pathA.begin, pathA.end, SignalChain::Stage::Amp)) ||
                            (runB && pathBHas(route, SignalChain::Stage::Amp)));
    const bool dualTuner = runA && runB && rangeHas(layout, pathA.begin, pathA.end, SignalChain::Stage::Tuner) &&
                           pathBHas(route, SignalChain::Stage::Tuner);
    const bool heavyA = runA && rangeIsHeavy(layout, pathA.begin, pathA.end);
    const bool heavyB = runB && pathBIsHeavy(route);
    const bool useWorker = heavyA && heavyB && !legacyAmp && !dualTuner && _branchWorker != nullptr &&
                           _branchWorker->isThreadRunning();

    if (useWorker) {
        ZoneScopedN("Parallel paths");
        _branchWorker->startJob(&ProfilerAudioProcessor::runBranchJob, &pathB);
        try {
            processBranch(pathA);
        } catch (...) {
            _branchWorker->waitJob();
            throw;
        }
        if (!_branchWorker->waitJob()) {
            _applicationLog.record(Log::Event::BranchFailed);
            juce::FloatVectorOperations::clear(leftB.data(), numSamples);
            juce::FloatVectorOperations::clear(rightB.data(), numSamples);
        }
    } else {
        if (runA) {
            processBranch(pathA);
        }
        if (runB) {
            processBranch(pathB);
        }
    }

    const int latencyA = latencyRange(layout, pathA.begin, pathA.end, true);
    const int latencyB = latencyPathB(route, true);
    applyAlign(0, leftA.data(), rightA.data(), numSamples, latencyB - latencyA);
    applyAlign(1, leftB.data(), rightB.data(), numSamples, latencyA - latencyB);

    float balanceAL = 1.0f;
    float balanceAR = 1.0f;
    float balanceBL = 1.0f;
    float balanceBR = 1.0f;
    stereoBalance(getParameterValue(_routeAPanParam, 0.0f), balanceAL, balanceAR);
    stereoBalance(getParameterValue(_routeBPanParam, 0.0f), balanceBL, balanceBR);
    const float levelA = juce::Decibels::decibelsToGain(getParameterValue(_routeALevelParam, 0.0f));
    const float levelB = juce::Decibels::decibelsToGain(getParameterValue(_routeBLevelParam, 0.0f)) *
                         (getParameterValue(_routeBPolarityParam, 0.0f) > 0.5f ? -1.0f : 1.0f);
    const float levelMerge = juce::Decibels::decibelsToGain(getParameterValue(_routeLevelParam, 0.0f));
    const float forkMix = juce::jlimit(0.0f, 1.0f, route.mix);
    const float mixA = runA && runB ? 1.0f - forkMix : 1.0f;
    const float mixB = runA && runB ? forkMix : 1.0f;
    for (int sample = 0; sample < numSamples; ++sample) {
        const auto mixedL = (mixA * leftA[static_cast<size_t>(sample)] * balanceAL * levelA +
                             mixB * leftB[static_cast<size_t>(sample)] * balanceBL * levelB) *
                            levelMerge;
        const auto mixedR = (mixA * rightA[static_cast<size_t>(sample)] * balanceAR * levelA +
                             mixB * rightB[static_cast<size_t>(sample)] * balanceBR * levelB) *
                            levelMerge;
        left[sample] = mixedL;
        if (right != nullptr) {
            right[sample] = mixedR;
        }
    }

    BranchTask tail;
    tail.processor = this;
    tail.layout = layout;
    tail.left = left;
    tail.right = right;
    tail.numSamples = numSamples;
    tail.begin = route.mergeAfter + 1;
    tail.end = SignalChain::movableSlotCount;
    tail.sharedGain = true;
    tail.ampGain = ampGain;
    advanceCursor(layout, 0, tail.begin, tail.cursor);
    processBranch(tail);
}

void ProfilerAudioProcessor::updateEqCoefficients() {
    const auto sampleRate = getSampleRate();
    if (sampleRate <= 0.0) {
        return;
    }

    const auto nyquist = static_cast<float>(sampleRate * 0.45);

    auto freqFor = [nyquist](float hz) {
        return juce::jlimit(EqBands::minHz, nyquist, hz);
    };

    auto gainFor = [](float db) {
        return juce::Decibels::decibelsToGain(db);
    };

    for (int slot = 0; slot < kSlotPrograms; ++slot) {
        const bool live = readsLiveSlot(SignalChain::Stage::Eq, slot);
        const auto& audio = _slotAudio[static_cast<size_t>(slot)];
        auto bandGain = [&](int band) {
            if (live) {
                return _eqGainSmoothed[static_cast<size_t>(band)].getCurrentValue();
            }
            return audio.eqGain[band].load(std::memory_order_relaxed);
        };
        auto bandFreq = [&](int band) {
            if (live) {
                return _eqFreqSmoothed[static_cast<size_t>(band)].getCurrentValue();
            }
            return audio.eqFreq[band].load(std::memory_order_relaxed);
        };
        auto& eqChain = _eqChains[static_cast<size_t>(slot)];
        *eqChain.get<LowShelf>().state = juce::dsp::IIR::ArrayCoefficients<float>::makeLowShelf(
            sampleRate, freqFor(bandFreq(0)), SHELF_Q, gainFor(bandGain(0)));
        *eqChain.get<Peak1>().state = juce::dsp::IIR::ArrayCoefficients<float>::makePeakFilter(
            sampleRate, freqFor(bandFreq(1)), PEAK_Q, gainFor(bandGain(1)));
        *eqChain.get<Peak2>().state = juce::dsp::IIR::ArrayCoefficients<float>::makePeakFilter(
            sampleRate, freqFor(bandFreq(2)), PEAK_Q, gainFor(bandGain(2)));
        *eqChain.get<Peak3>().state = juce::dsp::IIR::ArrayCoefficients<float>::makePeakFilter(
            sampleRate, freqFor(bandFreq(3)), PEAK_Q, gainFor(bandGain(3)));
        *eqChain.get<Peak4>().state = juce::dsp::IIR::ArrayCoefficients<float>::makePeakFilter(
            sampleRate, freqFor(bandFreq(4)), PEAK_Q, gainFor(bandGain(4)));
        *eqChain.get<HighShelf>().state = juce::dsp::IIR::ArrayCoefficients<float>::makeHighShelf(
            sampleRate, freqFor(bandFreq(5)), SHELF_Q, gainFor(bandGain(5)));
    }
}

void ProfilerAudioProcessor::updateCabLowCutCoefficients() {
    if (!(getSampleRate() > 0.0)) {
        return;
    }
    for (int slot = 0; slot < kSlotPrograms; ++slot) {
        const auto& audio = _slotAudio[static_cast<size_t>(slot)];
        const float hz = readsLiveSlot(SignalChain::Stage::Cab, slot) ? _cabLowCutSmoothed.getCurrentValue()
                                                                      : audio.cabLowCut.load(std::memory_order_relaxed);
        *_cabLowCuts[static_cast<size_t>(slot)].state = juce::dsp::IIR::ArrayCoefficients<float>::makeHighPass(
            getSampleRate(), juce::jlimit(20.0f, 250.0f, hz), SHELF_Q);
    }
}

//==============================================================================
bool ProfilerAudioProcessor::hasEditor() const {
#if defined(PROFILER_HEADLESS_TESTS) && PROFILER_HEADLESS_TESTS
    return false;
#else
    return true;
#endif
}

juce::AudioProcessorEditor* ProfilerAudioProcessor::createEditor() {
#if defined(PROFILER_HEADLESS_TESTS) && PROFILER_HEADLESS_TESTS
    return nullptr;
#else
    return new ProfilerAudioProcessorEditor(*this);
#endif
}

//==============================================================================
void ProfilerAudioProcessor::getStateInformation(juce::MemoryBlock& destData) {
    {
        const auto layout = getChainLayout();
        writeChainLayout(_apvts.state, layout.packed(), layout.packedExtra());
    }
    writeChainBypass(_apvts.state, _slotBypassMask.load(std::memory_order_relaxed));
    writeRouteState(_apvts.state,
                    _routeHeader.load(std::memory_order_relaxed),
                    _routePathB.load(std::memory_order_relaxed),
                    _routeBypass.load(std::memory_order_relaxed));
    _apvts.state.setProperty("blockPrograms", encodeBlockPrograms(), nullptr);
    if (auto xml = _apvts.copyState().createXml())
        copyXmlToBinary(*xml, destData);
}

void ProfilerAudioProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (data == nullptr || sizeInBytes <= 0 || sizeInBytes > 4 * 1024 * 1024) {
        _applicationLog.record(Log::Event::InvalidState);
        return;
    }
    if (auto xml = getXmlFromBinary(data, sizeInBytes)) {
        if (xml->hasTagName(_apvts.state.getType())) {
            auto tree = juce::ValueTree::fromXml(*xml);
            for (auto child : tree) {
                if (auto* parameter = _apvts.getParameter(child.getProperty("id").toString())) {
                    const auto text = child.getProperty("value").toString().trim();
                    auto cursor = text.getCharPointer();
                    const auto value = juce::CharacterFunctions::readDoubleValue(cursor);
                    const auto& range = parameter->getNormalisableRange();
                    if (text.isEmpty() || !cursor.isEmpty() || !std::isfinite(value) ||
                        std::abs(value) > std::numeric_limits<float>::max()) {
                        child.setProperty("value", parameter->convertFrom0to1(parameter->getValue()), nullptr);
                    } else {
                        // XML round trips can put a double just outside a float endpoint.
                        const auto physical = static_cast<float>(value);
                        child.setProperty("value", juce::jlimit(range.start, range.end, physical), nullptr);
                    }
                }
            }
            const auto blockPrograms = tree.getProperty("blockPrograms").toString();
            storeChainLayout(SignalChain::Layout::fromPacked(readChainLayout(tree), readChainLayoutExtra(tree)));
            _slotBypassMask.store(readChainBypass(tree), std::memory_order_relaxed);
            _routeHeader.store(readRouteHeader(tree), std::memory_order_relaxed);
            _routePathB.store(readRoutePathB(tree), std::memory_order_relaxed);
            _routeBypass.store(readRouteBypass(tree), std::memory_order_relaxed);
            syncAmpCopies();
            _outputRouting.store(juce::jlimit(0, 3, (int)tree.getProperty("outputRouting", 0)));
            _apvts.replaceState(std::move(tree));
            readBlockPrograms(blockPrograms);
            _currentScene.store(-1);
            _applicationLog.record(Log::Event::StateRestored);
            return;
        }
    }
    _applicationLog.record(Log::Event::InvalidState);
}

juce::AudioProcessorValueTreeState::ParameterLayout ProfilerAudioProcessor::createParameterLayout() {
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    // ==============================================================================
    // Master parameters
    // ==============================================================================
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"master", 1}, "Master Volume", juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 50.0f));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"gain", 1}, "Gain", juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"noise", 1}, "Noise Gate", juce::NormalisableRange<float>(0.0f, 60.0f, 0.1f), 10.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"noiseDecay", 1}, "Gate Decay", juce::NormalisableRange<float>(20.0f, 500.0f, 1.0f), kGateDefaultDecayMs));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"noiseDepth", 1}, "Gate Depth", juce::NormalisableRange<float>(1.5f, 10.0f, 0.1f), kGateDefaultDepth));

    // Fix P0: Add missing Input and Output parameters
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"input", 1}, "Input Trim", juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));

    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"output", 1}, "Output Trim", juce::NormalisableRange<float>(-12.0f, 12.0f, 0.1f), 0.0f));

    // ==============================================================================
    // EQ parameters
    // ==============================================================================
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"depth", 1}, "Low Shelf", EqBands::gainRange(), EqBands::specs[0].defaultDb));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"bass", 1}, "EQ Band 1", EqBands::gainRange(), EqBands::specs[1].defaultDb));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"mid", 1}, "EQ Band 2", EqBands::gainRange(), EqBands::specs[2].defaultDb));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"highMid", 1}, "EQ Band 3", EqBands::gainRange(), EqBands::specs[3].defaultDb));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"treble", 1}, "EQ Band 4", EqBands::gainRange(), EqBands::specs[4].defaultDb));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"presence", 1}, "High Shelf", EqBands::gainRange(), EqBands::specs[5].defaultDb));

    for (const auto& band : EqBands::specs) {
        layout.add(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{band.freqId, 1},
            juce::String(band.label) + " Freq",
            EqBands::freqRange(),
            band.defaultHz));
    }

    // ==============================================================================
    // Other parameters
    // ==============================================================================
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"isMute", 1}, "Mute", false));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"isEqEnabled", 1}, "EQ", true));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"isGateEnabled", 1}, "Gate Enabled", true));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"isAmpEnabled", 1}, "Amp Enabled", true));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"ampLevelMatch", 1}, "Amp Level Match", true));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"outputLimiter", 1}, "Output Limiter", true));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"isCabEnabled", 1}, "Cab Enabled", true));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"cabLowCut", 1}, "Cab Low Cut", juce::NormalisableRange<float>(20.0f, 250.0f, 1.0f), 80.0f));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"isPedalEnabled", 1}, "Pedal Enabled", true));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"pedalDrive", 1}, "Pedal Drive", juce::NormalisableRange<float>(0.0f, 10.0f, 0.1f), 4.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"pedalTone", 1}, "Pedal Tone", juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f), 65.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"pedalLevel", 1}, "Pedal Level", juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f), 0.0f));
    layout.add(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"pedalModel", 1},
        "Pedal Model",
        [] {
            juce::StringArray names;
            for (int model = 0; model < PedalDrive::kModelCount; ++model) {
                names.add(PedalDrive::info(model).name);
            }
            return names;
        }(),
        0));
    layout.add(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"conditionProfile", 1},
        "Condition",
        juce::StringArray{"Off", "Black", "Death", "Raw"},
        0));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"conditionAmount", 1},
        "Condition Amount",
        juce::NormalisableRange<float>(0.0f, 100.0f, 1.0f),
        0.0f));

    layout.add(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"splitMode", 1}, "Split Mode", juce::StringArray{"Y", "A/B"}, 0));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"splitRoute", 1},
        "Split Route",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f),
        0.5f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"routeALevel", 1},
        "Path A Level",
        juce::NormalisableRange<float>(-24.0f, 12.0f, 0.1f),
        0.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"routeAPan", 1},
        "Path A Pan",
        juce::NormalisableRange<float>(-100.0f, 100.0f, 1.0f),
        0.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"routeBLevel", 1},
        "Path B Level",
        juce::NormalisableRange<float>(-24.0f, 12.0f, 0.1f),
        0.0f));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"routeBPan", 1},
        "Path B Pan",
        juce::NormalisableRange<float>(-100.0f, 100.0f, 1.0f),
        0.0f));
    layout.add(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"routeBPolarity", 1}, "Path B Polarity", false));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"routeLevel", 1},
        "Merge Level",
        juce::NormalisableRange<float>(-24.0f, 12.0f, 0.1f),
        0.0f));

    // Tempo of the synced effects and the metronome when the host gives none (or is ignored).
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"tempo", 1},
        "Tempo",
        juce::NormalisableRange<float>(40.0f, 300.0f, 0.1f),
        120.0f));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"tempoHost", 1}, "Follow host tempo", true));

    Fx::addParameters(layout);
    return layout;
}

//==============================================================================
// This creates new instances of the plugin..
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new ProfilerAudioProcessor();
}

bool ProfilerAudioProcessor::loadIrFromMemory(const void* data, size_t size) {
    ZoneScopedN("Load cabinet IR");
    if (data == nullptr || size == 0) {
        _applicationLog.record(Log::Event::IrRejected);
        return false;
    }

    const int slot = targetSlot(SignalChain::Stage::Cab);
    if (!loadIrAtSlot(slot, data, size)) {
        _applicationLog.record(Log::Event::IrRejected);
        return false;
    }

    if (slot < 0) {
        _irBytes.replaceAll(data, static_cast<size_t>(size));
        _irLoaded = true;
        _currentIRFile = juce::File{};
        return true;
    }

    if (claimsSharedEngine(SignalChain::Stage::Cab, slot)) {
        _irBytes.replaceAll(data, static_cast<size_t>(size));
        _irLoaded = true;
        _cabOwner.store(slot, std::memory_order_relaxed);
        _currentIRFile = juce::File{};
    }
    return true;
}

bool ProfilerAudioProcessor::loadIRFile(const juce::File& file) {
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Loading IR file.");
    if (!file.existsAsFile() || file.getSize() > static_cast<juce::int64>(kMaxIrBytes)) {
        _applicationLog.action(Log::Event::IrUnreadable);
        return false;
    }

    juce::MemoryBlock bytes;
    if (!file.loadFileAsData(bytes)) {
        _applicationLog.action(Log::Event::IrUnreadable);
        return false;
    }

    const auto loaded = loadIrFromMemory(bytes.getData(), bytes.getSize());
    bytes.fillWith(0);
    if (!loaded) {
        _applicationLog.action(Log::Event::IrInvalid);
        return false;
    }

    _currentIRFile = file;
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "IR file loaded: " + file.getFullPathName());
    const int slot = targetSlot(SignalChain::Stage::Cab);
    if (slot >= 0 && !claimsSharedEngine(SignalChain::Stage::Cab, slot)) {
        _slotMeta[static_cast<size_t>(slot)].irId.clear();
    } else {
        _activeIrProfileId.clear();
    }
    return true;
}

bool ProfilerAudioProcessor::loadProtectedIr(const void* data, size_t size) {
    juce::MemoryBlock plain;
    if (!_spectra.decryptIr(data, size, plain)) {
        return false;
    }

    const auto loaded = loadIrFromMemory(plain.getData(), plain.getSize());
    plain.fillWith(0);
    return loaded;
}

void ProfilerAudioProcessor::unloadIRFile() {
    if (isIRLoaded())
        logAction(Log::LogLevel::Info, Log::LogCategory::Io, "IR unloaded.");
    const int slot = targetSlot(SignalChain::Stage::Cab);
    if (slot >= 0) {
        clearCabSlot(slot);
        return;
    }

    _irLoaded = false;
    _currentIRFile = juce::File{};
    _activeIrProfileId.clear();
    _irBytes.reset();
    _cabOwner.store(-1, std::memory_order_relaxed);
    for (auto& convolver : _cabConvolvers) {
        convolver.reset();
    }
}

std::unique_ptr<RTNeural::Model<float>> ProfilerAudioProcessor::parseAmpModel(const void* data,
                                                                              size_t size,
                                                                              AmpModelMetadata* metadata) const {
    if (metadata != nullptr) {
        *metadata = {};
    }
    if (data == nullptr || size == 0) {
        return nullptr;
    }

    std::vector<char> bytes(size);
    std::memcpy(bytes.data(), data, size);
    std::unique_ptr<RTNeural::Model<float>> loadedAmp;
    try {
        const auto parsed = nlohmann::json::parse(bytes.begin(), bytes.end());
        // RTNeural constructs layers from the declared shapes before checking the weights.
        const auto dimensions = [](const nlohmann::json& shape) {
            if (!shape.is_array() || shape.empty()) {
                return 0;
            }
            const auto checked = [](const nlohmann::json& value) {
                return value.is_number_integer() && value >= 1 && value <= 4096 ? value.get<int>() : 0;
            };
            const auto width = checked(shape.back());
            return shape.size() == 4 ? width * checked(shape[2]) : width;
        };
        const auto& layers = parsed.at("layers");
        if (dimensions(parsed.at("in_shape")) != 1 || !layers.is_array() || layers.empty() || layers.size() > 256) {
            return nullptr;
        }
        const auto validWeights = [](const auto& self, const nlohmann::json& weights, int depth) -> bool {
            if (weights.is_number()) {
                return std::abs(weights.get<double>()) <= std::numeric_limits<float>::max();
            }
            return depth < 8 && weights.is_array() && !weights.empty() &&
                   std::all_of(weights.begin(), weights.end(), [&](const auto& child) {
                       return self(self, child, depth + 1);
                   });
        };
        int inputs = 1;
        for (const auto& layer : layers) {
            const int outputs = dimensions(layer.at("shape"));
            if (outputs <= 0 || outputs > 4096) {
                return nullptr;
            }
            const auto& weights = layer.at("weights");
            if (layer.at("type") == "activation") {
                if (!weights.is_array() || !weights.empty() || outputs != inputs) {
                    return nullptr;
                }
                continue;
            }
            if (!weights.is_array() || !validWeights(validWeights, weights, 0)) {
                return nullptr;
            }
            if (layer.at("type") == "dense" || layer.at("type") == "time-distributed-dense") {
                const auto& matrix = weights.at(0);
                if (!matrix.is_array() || matrix.size() != static_cast<size_t>(inputs) ||
                    !std::all_of(matrix.begin(), matrix.end(), [outputs](const auto& row) {
                        return row.is_array() && row.size() == static_cast<size_t>(outputs);
                    }) ||
                    (weights.size() > 1 && (!weights.at(1).is_array() || weights.at(1).size() != static_cast<size_t>(outputs)))) {
                    return nullptr;
                }
            }
            inputs = outputs;
        }
        if (metadata != nullptr) {
            const auto inputGain = parsed.value("in_gain", 0.0);
            const auto outputGain = parsed.value("out_gain", 0.0);
            const auto skip = parsed.value("in_skip", 0.0);
            if (std::abs(inputGain) > 120.0 || std::abs(outputGain) > 120.0 || skip < 0.0 || skip > 1.0) {
                return nullptr;
            }
            metadata->inputSkip = juce::roundToInt(skip);
            metadata->inputGain = juce::Decibels::decibelsToGain(static_cast<float>(inputGain));
            metadata->outputGain = juce::Decibels::decibelsToGain(static_cast<float>(outputGain));
        }
        loadedAmp = RTNeural::json_parser::parseJson<float>(parsed);
    } catch (const std::exception&) {
        loadedAmp.reset();
    }
    std::fill(bytes.begin(), bytes.end(), '\0');

    if (loadedAmp == nullptr) {
        return nullptr;
    }

    if (!isCompatibleAmpModel(*loadedAmp)) {
        return nullptr;
    }

    loadedAmp->reset();
    return loadedAmp;
}

bool ProfilerAudioProcessor::publishAmpModel(std::unique_ptr<RTNeural::Model<float>> model,
                                             const juce::File& sourceFile,
                                             const AmpModelMetadata& metadata) {
    if (model == nullptr) {
        return false;
    }

    const juce::ScopedLock ampLock(_ampModelLock);
    _neuralAmp = std::move(model);
    _ampInputSkip = metadata.inputSkip;
    _ampInputGain = metadata.inputGain;
    _ampOutputGain = metadata.outputGain;
    _ampLoaded = true;
    _currentAmpFile = sourceFile;
    _ampFileLoaded = sourceFile.existsAsFile();
    return true;
}

juce::String ProfilerAudioProcessor::fidelityNoteFromModel(const void* data, size_t size) {
    if (data == nullptr || size < 2 || size > SpectraAmp::kMaxModelBytes) {
        return {};
    }
    const auto* bytes = static_cast<const char*>(data);
    if (bytes[0] != '{') {
        return {};
    }
    if (!juce::CharPointer_UTF8::isValidString(bytes, static_cast<int>(size))) {
        return {};
    }
    const auto parsed = juce::JSON::parse(juce::String::fromUTF8(bytes, static_cast<int>(size)));
    if (!parsed.isObject()) {
        return {};
    }
    const auto metadata = parsed.getProperty("metadata", {});
    if (!metadata.isObject()) {
        return {};
    }

    juce::StringArray parts;
    const auto sizes = metadata.getProperty("spectra_esr", {});
    if (auto* rows = sizes.getArray()) {
        for (const auto& item : *rows) {
            if (!item.isObject()) {
                continue;
            }
            const auto esr = static_cast<double>(item.getProperty("esr", 0.0));
            const auto name = item.getProperty("name", {}).toString();
            parts.add(juce::String(esr, 4) + (name.isNotEmpty() ? " (" + name + ")" : juce::String()));
        }
    }
    if (parts.isEmpty()) {
        const auto training = metadata.getProperty("training", {});
        if (training.isObject() && training.getDynamicObject()->hasProperty("validation_esr")) {
            parts.add(juce::String(static_cast<double>(training.getProperty("validation_esr", 0.0)), 4));
        }
    }
    if (parts.isEmpty()) {
        return {};
    }
    return tr("Fidelity ESR {0}. Under 0.01 is a close match. Above 0.1 is a poor clone.", {parts.joinIntoString(", ")});
}

bool ProfilerAudioProcessor::installAmpPayload(const void* data, size_t size, const juce::File& sourceFile) {
    ZoneScopedN("Load amp model");
    if (data == nullptr || size == 0 || size > SpectraAmp::kMaxModelBytes) {
        return false;
    }
    const int slot = targetSlot(SignalChain::Stage::Amp);
    if (slot >= 0 && !claimsSharedEngine(SignalChain::Stage::Amp, slot)) {
        return installAmpAtSlot(slot, data, size, sourceFile);
    }
    const auto status = _spectraAmp.load(data, size);
    if (status == SpectraAmp::LoadStatus::Loaded) {
        _ampFidelity = fidelityNoteFromModel(data, size);
        _ampOwner.store(slot, std::memory_order_relaxed);
        {
            const juce::ScopedLock ampLock(_ampModelLock);
            _neuralAmp = nullptr;
            _ampCopies.clear();
            _ampLoaded = false;
            _ampInputSkip = 0;
            _ampInputGain = 1.0f;
            _ampOutputGain = 1.0f;
            _currentAmpFile = sourceFile;
            _ampFileLoaded = sourceFile.existsAsFile();
        }
        syncAmpCopies(true);
        updateReportedLatency();
        return true;
    }

    if (status == SpectraAmp::LoadStatus::Invalid) {
        return false;
    }

    AmpModelMetadata metadata;
    auto loadedAmp = parseAmpModel(data, size, &metadata);
    if (loadedAmp == nullptr) {
        return false;
    }

    _spectraAmp.clear();
    const auto loaded = publishAmpModel(std::move(loadedAmp), sourceFile, metadata);
    if (loaded) {
        _ampFidelity = fidelityNoteFromModel(data, size);
        _ampOwner.store(slot, std::memory_order_relaxed);
        syncAmpCopies(true);
        updateReportedLatency();
    }
    return loaded;
}

juce::String ProfilerAudioProcessor::ampFidelityNote() const {
    const int live = _liveAmp.load(std::memory_order_relaxed);
    if (live >= 0 && live < kSlotPrograms && !claimsSharedEngine(SignalChain::Stage::Amp, live)) {
        return _slotMeta[static_cast<size_t>(live)].ampNote;
    }
    return _ampFidelity;
}

juce::String ProfilerAudioProcessor::pedalFidelityNote() const {
    const int live = _livePedal.load(std::memory_order_relaxed);
    if (live >= 0 && live < kSlotPrograms && !claimsSharedEngine(SignalChain::Stage::Pedal, live)) {
        return _slotMeta[static_cast<size_t>(live)].pedalNote;
    }
    return _pedalFidelity;
}

bool ProfilerAudioProcessor::loadAmpFromMemory(const void* data, size_t size) {
    const bool loaded = installAmpPayload(data, size, {});
    if (!loaded)
        _applicationLog.record(Log::Event::ModelRejected);
    return loaded;
}

bool ProfilerAudioProcessor::loadPedalFromMemory(const void* data, size_t size) {
    ZoneScopedN("Load pedal model");
    const int slot = targetSlot(SignalChain::Stage::Pedal);
    const bool shared = claimsSharedEngine(SignalChain::Stage::Pedal, slot);
    if (data == nullptr || size == 0 || size > SpectraAmp::kMaxModelBytes) {
        _applicationLog.record(Log::Event::PedalRejected);
        return false;
    }

    SpectraAmp* engine = &_spectraPedal;
    if (!shared) {
        if (_slotPedal[static_cast<size_t>(slot)] == nullptr) {
            _slotPedal[static_cast<size_t>(slot)] = std::make_unique<SpectraAmp>();
        }
        engine = _slotPedal[static_cast<size_t>(slot)].get();
    }

    if (engine->load(data, size) != SpectraAmp::LoadStatus::Loaded) {
        _applicationLog.record(Log::Event::PedalRejected);
        return false;
    }

    if (shared && slot >= 0) {
        _pedalOwner.store(slot, std::memory_order_relaxed);
    }

    const auto note = fidelityNoteFromModel(data, size);
    if (shared) {
        _pedalFidelity = note;
    } else {
        _slotMeta[static_cast<size_t>(slot)].pedalNote = note;
        prepareExtraEngine(*engine, true);
    }
    syncAmpCopies(true);
    updateReportedLatency();
    return true;
}

void ProfilerAudioProcessor::unloadPedal() {
    if (isPedalModelLoaded())
        logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Pedal model unloaded.");
    const int slot = targetSlot(SignalChain::Stage::Pedal);
    if (slot >= 0) {
        clearPedalSlot(slot);
        updateReportedLatency();
        return;
    }

    _spectraPedal.clear();
    _pedalFidelity.clear();
    _activePedalProfileId.clear();
    _pedalOwner.store(-1, std::memory_order_relaxed);
    updateReportedLatency();
}

bool ProfilerAudioProcessor::isPedalModelLoaded() const noexcept {
    const int live = _livePedal.load(std::memory_order_relaxed);
    if (live >= 0) {
        return isPedalLoadedAt(live);
    }
    return _spectraPedal.isLoaded();
}

void ProfilerAudioProcessor::setNeuralQuality(SpectraAmp::Quality quality) {
    _spectraAmp.setQuality(quality);
    _spectraPedal.setQuality(quality);
    for (auto& engine : _slotPedal) {
        if (engine != nullptr) {
            engine->setQuality(quality);
        }
    }
    for (auto& engine : _slotAmp) {
        if (engine != nullptr) {
            engine->setQuality(quality);
        }
    }
}

SpectraAmp::Quality ProfilerAudioProcessor::getNeuralQuality() const noexcept {
    return _spectraAmp.quality();
}

void ProfilerAudioProcessor::ensurePedalInChain() {
    auto layout = getChainLayout();
    if (layout.contains(SignalChain::Stage::Pedal)) {
        return;
    }

    int ampIndex = -1;
    for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
        if (layout.atSlot(SignalChain::chainSlotForMovableIndex(index)) == SignalChain::Stage::Amp) {
            ampIndex = index;
            break;
        }
    }

    int target = -1;
    if (ampIndex > 0) {
        const auto previous = SignalChain::chainSlotForMovableIndex(ampIndex - 1);
        if (layout.atSlot(previous) == SignalChain::Stage::Empty) {
            target = previous;
        }
    }
    if (target < 0) {
        for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
            const auto slot = SignalChain::chainSlotForMovableIndex(index);
            if (layout.atSlot(slot) == SignalChain::Stage::Empty) {
                target = slot;
                break;
            }
        }
    }
    if (target >= 0) {
        layout.place(SignalChain::Stage::Pedal, target);
        setChainLayout(layout);
    }
}

bool ProfilerAudioProcessor::loadAmpFile(const juce::File& file) {
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Loading amp model.");
    if (!file.existsAsFile() || file.getSize() > SpectraAmp::kMaxModelBytes) {
        _applicationLog.action(Log::Event::AmpUnreadable);
        return false;
    }

    juce::MemoryBlock bytes;
    if (!file.loadFileAsData(bytes)) {
        _applicationLog.action(Log::Event::AmpUnreadable);
        return false;
    }

    const auto loaded = installAmpPayload(bytes.getData(), bytes.getSize(), file);
    bytes.fillWith(0);
    if (loaded) {
        _activeAmpProfileId.clear();
        setAmpCondition(AmpCondition::kOff, 0.0f);
        logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Amp model loaded: " + file.getFullPathName());
    } else {
        _applicationLog.action(Log::Event::AmpInvalid);
    }
    return loaded;
}

void ProfilerAudioProcessor::setAmpCondition(int profile, float amountPercent) {
    if (!std::isfinite(amountPercent)) {
        return;
    }
    const auto index = static_cast<float>(juce::jlimit(AmpCondition::kOff, AmpCondition::kRaw, profile));
    const auto amount = juce::jlimit(0.0f, 100.0f, amountPercent);
    if (auto* parameter = _apvts.getParameter("conditionProfile")) {
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->convertTo0to1(index));
        parameter->endChangeGesture();
    }
    if (auto* parameter = _apvts.getParameter("conditionAmount")) {
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->convertTo0to1(amount));
        parameter->endChangeGesture();
    }
}

bool ProfilerAudioProcessor::loadSpectraModel(const void* cipher, size_t cipherSize, const uint8_t* key, size_t keySize) {
    juce::MemoryBlock plain;
    if (!_spectra.openModel(key, keySize, cipher, cipherSize, plain)) {
        return false;
    }

    const auto loaded = loadAmpFromMemory(plain.getData(), plain.getSize());
    plain.fillWith(0);
    return loaded;
}

bool ProfilerAudioProcessor::loadProtectedAmp(const void* data, size_t size) {
    juce::MemoryBlock plain;
    if (!_spectra.decryptModel(data, size, plain)) {
        return false;
    }

    const auto loaded = installAmpPayload(plain.getData(), plain.getSize(), {});
    plain.fillWith(0);
    return loaded;
}

bool ProfilerAudioProcessor::isSpectraLoaded() const noexcept {
    return _spectra.isLoaded();
}

bool ProfilerAudioProcessor::unlockSpectraSession(const juce::String& accessToken) {
    return _spectra.unlock(accessToken);
}

juce::String ProfilerAudioProcessor::spectraDeviceId() const {
    return _spectra.deviceId();
}

void ProfilerAudioProcessor::lockSpectraSession() {
    _spectra.lock();
}

bool ProfilerAudioProcessor::beginIrCapture(juce::String* errorMessage) {
    const auto fail = [this, errorMessage](const juce::String& message, const char* reason) {
        logAction(Log::LogLevel::Error, Log::LogCategory::Io, juce::String("IR capture could not start: ") + reason);
        if (errorMessage != nullptr)
            *errorMessage = message;
        return false;
    };
    const auto sampleRate = getSampleRate();
    std::size_t recordFrames = 0;
    std::vector<float> sweep;
    if (_irCapture.state.load(std::memory_order_acquire) == static_cast<int>(IrCaptureState::Recording)) {
        return fail(tr("A capture is already running."), "another capture is running.");
    }
    if (wrapperType != juce::AudioProcessor::wrapperType_Standalone) {
        return fail(tr("IR capture runs in the standalone."), "use the standalone application.");
    }
    if (!_spectra.isLoaded()) {
        return fail(tr("The Spectra engine is unavailable. Reinstall Spectra and restart it."), "engine unavailable.");
    }
    if (sampleRate < 8000.0) {
        return fail(tr("The audio device is not running."), "audio device unavailable.");
    }
    if (!_spectra.prepareIrSweep(sampleRate, sweep, recordFrames) || sweep.empty() || recordFrames < sweep.size()) {
        return fail(tr("Could not prepare the sweep."), "sweep preparation failed.");
    }

    _irCapture.state.store(static_cast<int>(IrCaptureState::Idle), std::memory_order_release);
    _irCapture.sweep = std::move(sweep);
    _irCapture.recorded.assign(recordFrames, 0.0f);
    _irCapture.sweepFrames = _irCapture.sweep.size();
    _irCapture.sampleRate = sampleRate;
    _irCapture.index.store(0, std::memory_order_relaxed);
    _irCapture.state.store(static_cast<int>(IrCaptureState::Recording), std::memory_order_release);
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "IR capture started.");
    return true;
}

bool ProfilerAudioProcessor::irCaptureFinished() const noexcept {
    return _irCapture.state.load(std::memory_order_acquire) == static_cast<int>(IrCaptureState::Complete);
}

bool ProfilerAudioProcessor::sealIrCapture(juce::MemoryBlock& sealed, std::array<std::uint8_t, 32>& key, juce::String* errorMessage) {
    sealed.reset();
    key.fill(0);
    if (_irCapture.state.load(std::memory_order_acquire) != static_cast<int>(IrCaptureState::Complete)) {
        if (errorMessage != nullptr) {
            *errorMessage = tr("The sweep has not finished.");
        }
        return false;
    }

    const auto sealedOk = _spectra.sealIr(_irCapture.recorded.data(), _irCapture.recorded.size(), _irCapture.sampleRate, key, sealed);
    std::fill(_irCapture.sweep.begin(), _irCapture.sweep.end(), 0.0f);
    std::fill(_irCapture.recorded.begin(), _irCapture.recorded.end(), 0.0f);
    _irCapture.sweep.clear();
    _irCapture.recorded.clear();
    _irCapture.sweepFrames = 0;
    _irCapture.state.store(static_cast<int>(IrCaptureState::Idle), std::memory_order_release);
    if (!sealedOk) {
        logAction(Log::LogLevel::Error, Log::LogCategory::Io, "IR capture sealing failed.");
        key.fill(0);
        sealed.reset();
        if (errorMessage != nullptr) {
            *errorMessage = tr("Could not seal the impulse response.");
        }
        return false;
    }
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "IR capture sealed.");
    return true;
}

bool ProfilerAudioProcessor::storeCapturedIr(const juce::String& title,
                                             const std::array<std::uint8_t, 32>& key,
                                             const juce::MemoryBlock& sealed,
                                             juce::String* errorMessage) {
    auto name = title.trim();
    if (name.isEmpty()) {
        name = tr("Captured IR");
    }

    juce::MemoryBlock keyBlock(key.data(), key.size());
    const auto id = "capture-" + juce::Uuid().toDashedString();
    const auto stored = importEncryptedProfile(ProfileCatalog::Kind::Ir,
                                               id,
                                               name,
                                               sealed,
                                               keyBlock,
                                               0,
                                               0.0f,
                                               true,
                                               errorMessage);
    keyBlock.fillWith(0);
    return stored;
}

bool ProfilerAudioProcessor::renderIrCapture(juce::AudioBuffer<float>& buffer) {
    if (_irCapture.state.load(std::memory_order_acquire) != static_cast<int>(IrCaptureState::Recording)) {
        return false;
    }

    const auto numChannels = buffer.getNumChannels();
    const auto numSamples = buffer.getNumSamples();
    const auto* input = buffer.getReadPointer(0);
    auto index = _irCapture.index.load(std::memory_order_relaxed);
    const auto recordFrames = static_cast<std::uint32_t>(_irCapture.recorded.size());
    const auto sweepFrames = static_cast<std::uint32_t>(_irCapture.sweepFrames);
    for (int sample = 0; sample < numSamples; ++sample) {
        float output = 0.0f;
        if (index < recordFrames) {
            _irCapture.recorded[index] = input[sample];
            if (index < sweepFrames) {
                output = _irCapture.sweep[index];
            }
            ++index;
        }
        for (int channel = 0; channel < numChannels; ++channel) {
            buffer.getWritePointer(channel)[sample] = output;
        }
    }

    _irCapture.index.store(index, std::memory_order_release);
    if (index >= recordFrames) {
        _irCapture.state.store(static_cast<int>(IrCaptureState::Complete), std::memory_order_release);
    }
    _rmsLevelInput.store(juce::Decibels::gainToDecibels(buffer.getRMSLevel(0, 0, numSamples), -60.0f),
                         std::memory_order_relaxed);
    _rmsLevelOutput.store(juce::Decibels::gainToDecibels(buffer.getRMSLevel(0, 0, numSamples), -60.0f),
                          std::memory_order_relaxed);
    return true;
}

bool ProfilerAudioProcessor::beginAmpCapture(std::vector<float> send, juce::String* errorMessage) {
    const auto fail = [this, errorMessage](const juce::String& message, const char* reason) {
        logAction(Log::LogLevel::Error, Log::LogCategory::Io, juce::String("Amp/pedal capture could not start: ") + reason);
        if (errorMessage != nullptr) {
            *errorMessage = message;
        }
        return false;
    };

    releaseStoppedAmpCapture();
    if (_ampCapture.state.load(std::memory_order_acquire) != static_cast<int>(AmpCaptureState::Idle) ||
        _irCapture.state.load(std::memory_order_acquire) == static_cast<int>(IrCaptureState::Recording)) {
        return fail(tr("A capture is already running."), "another capture is running.");
    }
    if (wrapperType != juce::AudioProcessor::wrapperType_Standalone) {
        return fail(tr("Capture runs in the standalone."), "use the standalone application.");
    }
    if (std::abs(getSampleRate() - AmpCapture::kSampleRate) > 0.5) {
        return fail(tr("Set the audio device to 48 kHz."), "set the device to 48 kHz.");
    }
    if (send.empty()) {
        return fail(tr("The reamp signal is empty."), "empty reamp signal.");
    }

    const auto recordFrames = send.size() + static_cast<std::size_t>(AmpCapture::kTailFrames);
    _ampCapture.send = std::move(send);
    _ampCapture.recorded.assign(recordFrames, 0.0f);
    _ampCapture.index.store(0, std::memory_order_relaxed);
    _ampCapture.state.store(static_cast<int>(AmpCaptureState::Recording), std::memory_order_release);
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Amp/pedal capture started.");
    return true;
}

bool ProfilerAudioProcessor::isAmpCaptureRunning() const noexcept {
    const auto state = _ampCapture.state.load(std::memory_order_acquire);
    return state == static_cast<int>(AmpCaptureState::Recording) || state == static_cast<int>(AmpCaptureState::Stopping);
}

float ProfilerAudioProcessor::getAmpCaptureProgress() const noexcept {
    const auto frames = _ampCapture.recorded.size();
    if (frames == 0) {
        return 0.0f;
    }
    return static_cast<float>(_ampCapture.index.load(std::memory_order_acquire)) / static_cast<float>(frames);
}

bool ProfilerAudioProcessor::ampCaptureFinished() const noexcept {
    return _ampCapture.state.load(std::memory_order_acquire) == static_cast<int>(AmpCaptureState::Complete);
}

bool ProfilerAudioProcessor::takeAmpCapture(std::vector<float>& sent, std::vector<float>& recorded) {
    if (!ampCaptureFinished()) {
        return false;
    }
    sent = std::move(_ampCapture.send);
    recorded = std::move(_ampCapture.recorded);
    _ampCapture.send.clear();
    _ampCapture.recorded.clear();
    _ampCapture.state.store(static_cast<int>(AmpCaptureState::Idle), std::memory_order_release);
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Amp/pedal capture completed.");
    return true;
}

void ProfilerAudioProcessor::stopAmpCapture() {
    auto expected = static_cast<int>(AmpCaptureState::Recording);
    if (_ampCapture.state.compare_exchange_strong(expected, static_cast<int>(AmpCaptureState::Stopping),
                                                  std::memory_order_acq_rel))
        _applicationLog.record(Log::Event::CaptureStopped);
}

bool ProfilerAudioProcessor::releaseStoppedAmpCapture() {
    if (_ampCapture.state.load(std::memory_order_acquire) != static_cast<int>(AmpCaptureState::Stopped)) {
        return false;
    }
    _ampCapture.send.clear();
    _ampCapture.recorded.clear();
    _ampCapture.state.store(static_cast<int>(AmpCaptureState::Idle), std::memory_order_release);
    return true;
}

bool ProfilerAudioProcessor::renderAmpCapture(juce::AudioBuffer<float>& buffer) {
    const auto state = _ampCapture.state.load(std::memory_order_acquire);
    if (state == static_cast<int>(AmpCaptureState::Stopping)) {
        _ampCapture.state.store(static_cast<int>(AmpCaptureState::Stopped), std::memory_order_release);
    }
    if (state == static_cast<int>(AmpCaptureState::Stopping) || state == static_cast<int>(AmpCaptureState::Stopped)) {
        buffer.clear();
        return true;
    }
    if (state != static_cast<int>(AmpCaptureState::Recording)) {
        return false;
    }

    const auto numChannels = buffer.getNumChannels();
    const auto numSamples = buffer.getNumSamples();
    const auto* input = buffer.getReadPointer(0);
    auto index = _ampCapture.index.load(std::memory_order_relaxed);
    const auto recordFrames = static_cast<std::uint32_t>(_ampCapture.recorded.size());
    const auto sendFrames = static_cast<std::uint32_t>(_ampCapture.send.size());
    const auto inputRms = buffer.getRMSLevel(0, 0, numSamples);
    for (int sample = 0; sample < numSamples; ++sample) {
        float output = 0.0f;
        if (index < recordFrames) {
            _ampCapture.recorded[index] = input[sample];
            if (index < sendFrames) {
                output = _ampCapture.send[index];
            }
            ++index;
        }
        for (int channel = 0; channel < numChannels; ++channel) {
            buffer.getWritePointer(channel)[sample] = output;
        }
    }

    _ampCapture.index.store(index, std::memory_order_release);
    if (index >= recordFrames) {
        _ampCapture.state.store(static_cast<int>(AmpCaptureState::Complete), std::memory_order_release);
    }
    _rmsLevelInput.store(juce::Decibels::gainToDecibels(inputRms, -60.0f), std::memory_order_relaxed);
    _rmsLevelOutput.store(juce::Decibels::gainToDecibels(buffer.getRMSLevel(0, 0, numSamples), -60.0f),
                          std::memory_order_relaxed);
    return true;
}

void ProfilerAudioProcessor::unloadAmpFile() {
    if (isAmpModelLoaded())
        logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Amp model unloaded.");
    {
        const juce::ScopedLock ampLock(_ampModelLock);
        _ampLoaded = false;
        _ampInputSkip = 0;
        _ampInputGain = 1.0f;
        _ampOutputGain = 1.0f;
        _neuralAmp = nullptr;
        _ampCopies.clear();
        _ampFileLoaded = false;
        _currentAmpFile = juce::File{};
        _activeAmpProfileId.clear();
    }
    _spectraAmp.clear();
    _ampFidelity.clear();
    updateReportedLatency();
}

bool ProfilerAudioProcessor::isIRLoaded() const noexcept {
    const int live = _liveCab.load(std::memory_order_relaxed);
    if (live >= 0) {
        return isIrLoadedAt(live);
    }
    return _irLoaded;
}

bool ProfilerAudioProcessor::isAmpFileLoaded() const noexcept {
    const juce::ScopedLock ampLock(_ampModelLock);
    return _ampFileLoaded;
}

bool ProfilerAudioProcessor::isAmpModelLoaded() const noexcept {
    const int live = _liveAmp.load(std::memory_order_relaxed);
    if (live >= 0) {
        return isAmpLoadedAt(live);
    }
    if (_spectraAmp.isLoaded()) {
        return true;
    }
    const juce::ScopedLock ampLock(_ampModelLock);
    return _ampLoaded || _ampFileLoaded;
}

juce::File ProfilerAudioProcessor::getCurrentIRFile() const {
    return _currentIRFile;
}

juce::File ProfilerAudioProcessor::getCurrentAmpFile() const {
    const juce::ScopedLock ampLock(_ampModelLock);
    return _currentAmpFile;
}

bool ProfilerAudioProcessor::applyProfile(int profileIndex, juce::String* errorMessage) {
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Loading local profile.");
    if (!_profileManager.applyProfile(profileIndex, errorMessage)) {
        logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Local profile could not be applied.");
        return false;
    }

    const auto* profile = _profileManager.getProfile(profileIndex);
    const auto values = _profileManager.getProfileValues(profileIndex);
    applyProfileFileValues(values, errorMessage);

    _appliedProfileId = profile != nullptr ? profile->id : juce::String{};
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Local profile settings applied.");
    return true;
}

void ProfilerAudioProcessor::syncLoadedFilesWithCurrentProfile() {
    const auto currentProfileIndex = _profileManager.getCurrentProfileIndex();
    const auto* profile = _profileManager.getProfile(currentProfileIndex);

    if (profile == nullptr) {
        unloadIRFile();
        unloadAmpFile();
        clearAppliedProfile();
        return;
    }

    applyProfileFileValues(_profileManager.getProfileValues(currentProfileIndex));
    _appliedProfileId = profile->id;
}

void ProfilerAudioProcessor::applyProfileFileValues(const juce::NamedValueSet& values, juce::String* warning) {
    juce::StringArray failed;
    const auto irPath = values["irPath"].toString().trim();
    if (irPath.isEmpty() || !loadIRFile(juce::File(irPath))) {
        unloadIRFile();
        if (irPath.isNotEmpty()) {
            _currentIRFile = juce::File(irPath);
            failed.add(_currentIRFile.getFileName());
        }
    }

    const auto ampPath = values["ampPath"].toString().trim();
    if (ampPath.isEmpty() || !loadAmpFile(juce::File(ampPath))) {
        const auto slot = targetSlot(SignalChain::Stage::Amp);
        if (slot >= 0) {
            clearAmpSlot(slot);
        } else {
            unloadAmpFile();
        }
        if (ampPath.isNotEmpty()) {
            _currentAmpFile = juce::File(ampPath);
            failed.add(_currentAmpFile.getFileName());
        }
    }
    if (warning != nullptr) {
        *warning = failed.isEmpty() ? juce::String{}
                                    : tr("Could not load {0}. Check the files and reload the profile.", {failed.joinIntoString(", ")});
    }
}

juce::String ProfilerAudioProcessor::getAppliedProfileId() const {
    return _appliedProfileId;
}

void ProfilerAudioProcessor::clearAppliedProfile() {
    _appliedProfileId.clear();
}

Preset ProfilerAudioProcessor::capturePreset(const juce::String& name) const {
    Preset preset;
    preset.name = name;

    for (auto* parameter : getParameters()) {
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter)) {
            preset.parameters.set(ranged->getParameterID(),
                                  static_cast<double>(ranged->convertFrom0to1(ranged->getValue())));
        }
    }

    {
        const auto layout = getChainLayout();
        preset.chainLayout = layout.packed();
        preset.chainLayoutExtra = layout.packedExtra();
    }
    preset.chainBypass = _slotBypassMask.load(std::memory_order_relaxed);
    preset.routeHeader = _routeHeader.load(std::memory_order_relaxed);
    preset.routePathB = _routePathB.load(std::memory_order_relaxed);
    preset.routeBypass = _routeBypass.load(std::memory_order_relaxed);
    preset.ampProfileId = _activeAmpProfileId;
    preset.irProfileId = _activeIrProfileId;
    preset.pedalProfileId = _activePedalProfileId;
    preset.blockPrograms = encodeBlockPrograms();
    const auto scenes = _apvts.state.getChildWithName("Scenes");
    if (scenes.isValid() && scenes.getNumChildren() > 0) {
        preset.scenes = scenes.toXmlString();
    }

    return annotatePreset(std::move(preset));
}

Preset ProfilerAudioProcessor::annotatePreset(Preset preset) const {
    // Titles travel with the ids, so a missing capture can be named on another computer.
    auto captures = PresetManager::referencedCaptures(preset);
    for (auto& capture : captures) {
        if (const auto* entry = _profileCatalog.find(capture.id, ProfileCatalog::kindFromName(capture.kind))) {
            capture.title = entry->title;
        }
        for (const auto& known : preset.captures) {
            if (capture.title.isEmpty() && known.id == capture.id) {
                capture.title = known.title;
            }
        }
    }
    preset.captures = std::move(captures);
    preset.chain = describeChain(preset);
    return preset;
}

juce::StringArray ProfilerAudioProcessor::describeChain(const Preset& preset) const {
    const auto layout = SignalChain::Layout::fromPacked(preset.chainLayout, preset.chainLayoutExtra);
    auto titleOf = [&](const juce::String& kind, const juce::String& fallback) {
        for (const auto& capture : preset.captures) {
            if (capture.kind == kind && capture.title.isNotEmpty()) {
                return capture.title;
            }
        }
        return fallback;
    };
    juce::StringArray names;
    for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
        const auto stage = layout.atSlot(SignalChain::chainSlotForMovableIndex(index));
        switch (stage) {
            case SignalChain::Stage::Empty:
                break;
            case SignalChain::Stage::Amp:
                names.add(titleOf("amp", "Amp"));
                break;
            case SignalChain::Stage::Pedal:
                names.add(titleOf("pedal", "Pedal"));
                break;
            case SignalChain::Stage::Cab:
                names.add(titleOf("ir", "Cab"));
                break;
            case SignalChain::Stage::Eq:
                names.add("EQ");
                break;
            default:
                if (const auto* module = Fx::moduleFor(stage)) {
                    names.add(juce::String::fromUTF8(module->name));
                }
                break;
        }
    }
    return names;
}

std::vector<PresetCapture> ProfilerAudioProcessor::missingCaptures(const Preset& preset) const {
    std::vector<PresetCapture> missing;
    for (auto capture : PresetManager::referencedCaptures(preset)) {
        const auto* entry = _profileCatalog.find(capture.id, ProfileCatalog::kindFromName(capture.kind));
        if (entry != nullptr && entry->cipherOnDisk) {
            continue;
        }
        for (const auto& known : preset.captures) {
            if (known.id == capture.id && known.title.isNotEmpty()) {
                capture.title = known.title;
            }
        }
        if (capture.title.isEmpty() && entry != nullptr) {
            capture.title = entry->title;
        }
        missing.push_back(capture);
    }
    return missing;
}

void ProfilerAudioProcessor::applyPresetDocument(const Preset& preset) {
    // A preset brings its own scenes, or none.
    _apvts.state.removeChild(_apvts.state.getChildWithName("Scenes"), nullptr);
    if (preset.scenes.isNotEmpty()) {
        if (auto xml = juce::parseXML(preset.scenes)) {
            auto scenes = juce::ValueTree::fromXml(*xml);
            if (scenes.hasType("Scenes")) {
                _apvts.state.appendChild(scenes, nullptr);
            }
        }
    }
    _currentScene.store(-1);
    for (int index = 0; index < preset.parameters.size(); ++index) {
        const auto id = preset.parameters.getName(index).toString();
        const auto value = preset.parameters.getValueAt(index);
        if (!(value.isInt() || value.isInt64() || value.isDouble())) {
            continue;
        }
        if (auto* parameter = _apvts.getParameter(id)) {
            const auto numeric = static_cast<double>(value);
            const auto& range = parameter->getNormalisableRange();
            if (!(std::abs(numeric) <= std::numeric_limits<float>::max())) {
                continue;
            }
            const auto physical = static_cast<float>(numeric);
            if (physical < range.start || physical > range.end) {
                continue;
            }
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(parameter->convertTo0to1(physical));
            parameter->endChangeGesture();
        }
    }

    setChainLayout(SignalChain::Layout::fromPacked(preset.chainLayout, preset.chainLayoutExtra));
    setParallelRoute(SignalChain::ParallelRoute::fromPacked(preset.routeHeader, preset.routePathB));

    for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
        const auto slot = SignalChain::chainSlotForMovableIndex(index);
        setChainSlotBypassed(slot, (preset.chainBypass & (1u << index)) != 0);
    }
    for (int index = 0; index < SignalChain::ParallelRoute::pathBCount; ++index) {
        setChainSlotBypassed(SignalChain::pathBSlotForIndex(index), (preset.routeBypass & (1u << index)) != 0);
    }
}

bool ProfilerAudioProcessor::saveCurrentPreset(const juce::String& name, juce::String* errorMessage) {
    auto preset = capturePreset(name);
    if (!_presetManager.savePreset(preset, errorMessage)) {
        logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Preset save failed.");
        return false;
    }

    _presetManager.setCurrentPresetId(preset.id);
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Preset saved.");
    return true;
}

bool ProfilerAudioProcessor::overwritePresetWithCurrentChain(int presetIndex, juce::String* errorMessage) {
    const auto* target = _presetManager.getPreset(presetIndex);
    if (target == nullptr) {
        if (errorMessage != nullptr) {
            *errorMessage = tr("Preset not found.");
        }
        return false;
    }

    if (target->readOnly) {
        if (errorMessage != nullptr) {
            *errorMessage = tr("Factory presets cannot be changed. Save a copy instead.");
        }
        return false;
    }

    auto preset = capturePreset(target->name);
    preset.id = target->id;
    preset.createdAt = target->createdAt;
    preset.author = target->author;
    preset.description = target->description;
    preset.tags = target->tags;
    preset.sourceKind = target->sourceKind;
    preset.sourceId = target->sourceId;
    if (!_presetManager.savePreset(preset, errorMessage)) {
        logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Preset overwrite failed.");
        return false;
    }

    _presetManager.setCurrentPresetId(preset.id);
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Preset overwritten.");
    return true;
}

bool ProfilerAudioProcessor::resetPresetToEmpty(int presetIndex, juce::String* errorMessage) {
    const auto* target = _presetManager.getPreset(presetIndex);
    if (target == nullptr) {
        if (errorMessage != nullptr) {
            *errorMessage = tr("Preset not found.");
        }
        return false;
    }

    if (target->readOnly) {
        if (errorMessage != nullptr) {
            *errorMessage = tr("Factory presets cannot be changed. Save a copy instead.");
        }
        return false;
    }

    Preset preset;
    preset.id = target->id;
    preset.name = target->name;
    preset.createdAt = target->createdAt;
    for (auto* parameter : getParameters()) {
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter)) {
            preset.parameters.set(ranged->getParameterID(),
                                  static_cast<double>(ranged->convertFrom0to1(ranged->getDefaultValue())));
        }
    }
    SignalChain::Layout empty;
    empty.clearAll();
    preset.chainLayout = empty.packed();
    const bool saved = _presetManager.savePreset(preset, errorMessage);
    logAction(saved ? Log::LogLevel::Info : Log::LogLevel::Error, Log::LogCategory::Io,
              saved ? "Preset reset to an empty chain." : "Preset reset failed.");
    return saved;
}

bool ProfilerAudioProcessor::presetMatchesCurrentChain(int presetIndex) const {
    const auto* stored = _presetManager.getPreset(presetIndex);
    if (stored == nullptr) {
        return false;
    }

    const auto current = capturePreset(stored->name);
    if (current.chainLayout != stored->chainLayout || current.chainLayoutExtra != stored->chainLayoutExtra ||
        current.chainBypass != stored->chainBypass ||
        current.routeHeader != stored->routeHeader || current.routePathB != stored->routePathB ||
        current.routeBypass != stored->routeBypass || current.ampProfileId != stored->ampProfileId ||
        current.irProfileId != stored->irProfileId || current.pedalProfileId != stored->pedalProfileId ||
        current.blockPrograms != stored->blockPrograms) {
        return false;
    }

    for (int index = 0; index < current.parameters.size(); ++index) {
        const auto name = current.parameters.getName(index);
        const auto* savedValue = stored->parameters.getVarPointer(name);
        if (savedValue == nullptr) {
            return false;
        }
        const auto live = static_cast<double>(current.parameters.getValueAt(index));
        const auto saved = static_cast<double>(*savedValue);
        if (std::abs(live - saved) > 1.0e-4 * juce::jmax(1.0, std::abs(saved))) {
            return false;
        }
    }
    return true;
}

bool ProfilerAudioProcessor::applyPreset(int presetIndex, juce::String* errorMessage) {
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Loading preset.");
    const auto* preset = _presetManager.getPreset(presetIndex);
    if (preset == nullptr) {
        _applicationLog.action(Log::Event::PresetMissing);
        if (errorMessage != nullptr) {
            *errorMessage = tr("Preset not found.");
        }
        return false;
    }

    const auto snapshot = *preset;
    juce::String profileError;
    const auto missing = missingCaptures(snapshot);
    applyPresetDocument(snapshot);
    _livePedal.store(-1, std::memory_order_relaxed);
    _liveAmp.store(-1, std::memory_order_relaxed);
    _liveEq.store(-1, std::memory_order_relaxed);
    _liveCab.store(-1, std::memory_order_relaxed);

    if (snapshot.blockPrograms.isNotEmpty()) {
        readBlockPrograms(snapshot.blockPrograms, &profileError);
    } else {
        if (snapshot.ampProfileId.isNotEmpty()) {
            if (!loadCatalogProfile(ProfileCatalog::Kind::Amp, snapshot.ampProfileId, &profileError)) {
                unloadAmpFile();
                _activeAmpProfileId = snapshot.ampProfileId;
            }
        } else {
            unloadAmpFile();
            _activeAmpProfileId.clear();
        }

        if (snapshot.irProfileId.isNotEmpty()) {
            juce::String irError;
            if (!loadCatalogProfile(ProfileCatalog::Kind::Ir, snapshot.irProfileId, &irError)) {
                unloadIRFile();
                _activeIrProfileId = snapshot.irProfileId;
                if (profileError.isEmpty()) {
                    profileError = irError;
                }
            }
        } else {
            unloadIRFile();
            _activeIrProfileId.clear();
        }

        if (snapshot.pedalProfileId.isNotEmpty()) {
            juce::String pedalError;
            if (!loadCatalogProfile(ProfileCatalog::Kind::Pedal, snapshot.pedalProfileId, &pedalError)) {
                unloadPedal();
                _activePedalProfileId = snapshot.pedalProfileId;
                if (profileError.isEmpty()) {
                    profileError = pedalError;
                }
            }
        } else {
            unloadPedal();
        }
    }
    _presetManager.setCurrentPresetId(snapshot.id);
    if (!missing.empty()) {
        juce::StringArray titles;
        for (const auto& capture : missing) {
            titles.add(capture.title.isNotEmpty() ? capture.title : tr("an unknown capture"));
        }
        const auto missingMessage = snapshot.readOnly
                                        ? tr("This factory preset needs {0}. It downloads with the factory content.",
                                             {titles.joinIntoString(", ")})
                                        : tr("This preset needs {0}. Get it on the marketplace.", {titles.joinIntoString(", ")});
        const auto downloadMessage = tr("Download this profile from your library.");
        profileError = profileError.isEmpty() || profileError == downloadMessage ? missingMessage
                                                                                 : missingMessage + " " + profileError;
    }
    if (errorMessage != nullptr) {
        *errorMessage = profileError;
    }
    _applicationLog.action(profileError.isEmpty() ? Log::Event::PresetLoaded : Log::Event::PresetPartial);
    return true;
}

bool ProfilerAudioProcessor::storeEncryptedProfile(ProfileCatalog::Kind kind,
                                                   const juce::String& id,
                                                   const juce::String& title,
                                                   const juce::MemoryBlock& cipher,
                                                   const juce::MemoryBlock& key,
                                                   int conditionProfile,
                                                   float conditionAmount,
                                                   bool local,
                                                   juce::String* errorMessage,
                                                   bool factory) {
    const auto* bytes = static_cast<const char*>(cipher.getData());
    const auto plainAudio = cipher.getSize() >= 4 &&
                            (std::memcmp(bytes, "RIFF", 4) == 0 || std::memcmp(bytes, "FORM", 4) == 0 ||
                             bytes[0] == '{' || bytes[0] == '[');
    if (plainAudio) {
        logAction(Log::LogLevel::Warning, Log::LogCategory::Io, "Profile import rejected: expected a protected profile.");
        if (errorMessage != nullptr) {
            *errorMessage = tr("Marketplace profiles must stay encrypted.");
        }
        return false;
    }

    if (!_profileCatalog.storeCipher(id, title, kind, cipher, conditionProfile, conditionAmount, local, errorMessage, factory)) {
        logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Profile storage failed.");
        return false;
    }
    if (SpectraEngine::isProfileKey(key.getSize())) {
        _profileCatalog.rememberKey(id, kind, key);
    }
    logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Profile stored in the Library.");
    return true;
}

bool ProfilerAudioProcessor::importEncryptedProfile(ProfileCatalog::Kind kind,
                                                    const juce::String& id,
                                                    const juce::String& title,
                                                    const juce::MemoryBlock& cipher,
                                                    const juce::MemoryBlock& key,
                                                    int conditionProfile,
                                                    float conditionAmount,
                                                    bool local,
                                                    juce::String* errorMessage) {
    return storeEncryptedProfile(kind, id, title, cipher, key, conditionProfile, conditionAmount, local, errorMessage) &&
           loadCatalogProfile(kind, id, errorMessage);
}

bool ProfilerAudioProcessor::loadCatalogProfile(ProfileCatalog::Kind kind,
                                                const juce::String& id,
                                                juce::String* errorMessage) {
    juce::MemoryBlock cipher;
    // Host restoration passes no warning sink. Keep that path on the atomic diagnostics.
    const auto report = [this, errorMessage](Log::Event event) {
        if (errorMessage != nullptr)
            _applicationLog.action(event);
        else
            _applicationLog.record(event);
    };
    report(Log::Event::ProfileLoading);
    if (!_profileCatalog.readCipher(id, kind, cipher)) {
        report(Log::Event::ProfileMissing);
        if (errorMessage != nullptr) {
            *errorMessage = tr("Download this profile from your library.");
        }
        return false;
    }

    if (!_spectra.isLoaded()) {
        report(Log::Event::EngineUnavailable);
        if (errorMessage != nullptr) {
            *errorMessage = tr("The Spectra engine is unavailable. Reinstall Spectra and restart it.");
        }
        return false;
    }

    // Après un redémarrage, la session enregistrée suffit à rouvrir le moteur, sans internet.
    Marketplace::Session session;
    if (Marketplace::loadSession(Marketplace::defaultSessionFile(), session)) {
        _spectra.unlock(session.accessToken);
    } else if (const auto* entry = _profileCatalog.find(id, kind); entry != nullptr && entry->factory) {
        // Le contenu d'usine s'ouvre sans compte : sa clé vient du serveur, emballée pour cet ordinateur.
        _spectra.unlock("factory");
    }

    juce::MemoryBlock key;
    const auto hasKey = _profileCatalog.copyKey(id, kind, key);
    juce::MemoryBlock plain;
    bool opened = false;
    const auto neural = kind == ProfileCatalog::Kind::Amp || kind == ProfileCatalog::Kind::Pedal;
    if (neural) {
        if (hasKey) {
            opened = _spectra.openModel(static_cast<const uint8_t*>(key.getData()),
                                        key.getSize(),
                                        cipher.getData(),
                                        cipher.getSize(),
                                        plain);
        }
        if (!opened) {
            opened = _spectra.decryptModel(cipher.getData(), cipher.getSize(), plain);
        }
    } else {
        if (hasKey) {
            opened = _spectra.openIr(static_cast<const uint8_t*>(key.getData()),
                                     key.getSize(),
                                     cipher.getData(),
                                     cipher.getSize(),
                                     plain);
        }
        if (!opened) {
            opened = _spectra.decryptIr(cipher.getData(), cipher.getSize(), plain);
        }
    }

    const auto loaded = opened && (kind == ProfileCatalog::Kind::Amp     ? loadAmpFromMemory(plain.getData(), plain.getSize())
                                   : kind == ProfileCatalog::Kind::Pedal ? loadPedalFromMemory(plain.getData(), plain.getSize())
                                                                         : loadIrFromMemory(plain.getData(), plain.getSize()));
    plain.fillWith(0);
    key.fillWith(0);
    cipher.fillWith(0);

    if (!loaded) {
        report(opened ? Log::Event::ProfileInvalid : Log::Event::ProfileOpenFailed);
        if (errorMessage != nullptr) {
            *errorMessage = opened ? tr("Invalid profile data. Download the profile again from your library.")
                                   : tr("Could not open this profile. Check your account and download it again.");
        }
        return false;
    }

    if (kind == ProfileCatalog::Kind::Amp) {
        const int slot = targetSlot(SignalChain::Stage::Amp);
        if (slot >= 0 && !claimsSharedEngine(SignalChain::Stage::Amp, slot)) {
            _slotMeta[static_cast<size_t>(slot)].ampId = id;
        } else {
            _activeAmpProfileId = id;
        }
        if (const auto* entry = _profileCatalog.find(id, kind)) {
            setAmpCondition(entry->conditionProfile, entry->conditionAmount);
        }
    } else if (kind == ProfileCatalog::Kind::Pedal) {
        const int slot = targetSlot(SignalChain::Stage::Pedal);
        if (slot >= 0 && !claimsSharedEngine(SignalChain::Stage::Pedal, slot)) {
            _slotMeta[static_cast<size_t>(slot)].pedalId = id;
        } else {
            _activePedalProfileId = id;
        }
        ensurePedalInChain();
    } else {
        const int slot = targetSlot(SignalChain::Stage::Cab);
        if (slot >= 0 && !claimsSharedEngine(SignalChain::Stage::Cab, slot)) {
            _slotMeta[static_cast<size_t>(slot)].irId = id;
        } else {
            _activeIrProfileId = id;
        }
    }
    report(Log::Event::ProfileLoaded);
    return true;
}

juce::String ProfilerAudioProcessor::getActiveAmpProfileId() const {
    const int live = _liveAmp.load(std::memory_order_relaxed);
    if (live >= 0 && live < kSlotPrograms && !claimsSharedEngine(SignalChain::Stage::Amp, live)) {
        return _slotMeta[static_cast<size_t>(live)].ampId;
    }
    return _activeAmpProfileId;
}

juce::String ProfilerAudioProcessor::getActiveIrProfileId() const {
    const int live = _liveCab.load(std::memory_order_relaxed);
    if (live >= 0 && live < kSlotPrograms && !claimsSharedEngine(SignalChain::Stage::Cab, live)) {
        return _slotMeta[static_cast<size_t>(live)].irId;
    }
    return _activeIrProfileId;
}

juce::String ProfilerAudioProcessor::getActivePedalProfileId() const {
    const int live = _livePedal.load(std::memory_order_relaxed);
    if (live >= 0 && live < kSlotPrograms && !claimsSharedEngine(SignalChain::Stage::Pedal, live)) {
        return _slotMeta[static_cast<size_t>(live)].pedalId;
    }
    return _activePedalProfileId;
}

void ProfilerAudioProcessor::clearActiveAmpProfile() {
    _activeAmpProfileId.clear();
}

void ProfilerAudioProcessor::clearActiveIrProfile() {
    _activeIrProfileId.clear();
}

void ProfilerAudioProcessor::clearActivePedalProfile() {
    _activePedalProfileId.clear();
}

ProfileManager& ProfilerAudioProcessor::getProfileManager() noexcept {
    return _profileManager;
}

const ProfileManager& ProfilerAudioProcessor::getProfileManager() const noexcept {
    return _profileManager;
}

PresetManager& ProfilerAudioProcessor::getPresetManager() noexcept {
    return _presetManager;
}

ProfileCatalog& ProfilerAudioProcessor::getProfileCatalog() noexcept {
    return _profileCatalog;
}
