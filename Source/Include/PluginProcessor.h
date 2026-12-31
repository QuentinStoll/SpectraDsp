#pragma once

#include <JuceHeader.h>

#include <array>
#include <cstdint>
#include <vector>

#include "AmpCondition.h"
#include "Diagnostics.h"
#include "EqBandLayout.h"
#include "Fx/FxRack.h"
#include "Fx/PedalDrive.h"
#include "Logging.h"
#include "PresetManager.h"
#include "ProfileCatalog.h"
#include "ProfileManager.h"
#include "SignalChainLayout.h"
#include "SpectraAmp.h"
#include "SpectraEngine.h"
#include "StageControl.h"

struct BranchWorker;

namespace RTNeural {
template <typename T>
class Model;
}

//==============================================================================
/**
 */
class ProfilerAudioProcessor : public juce::AudioProcessor,
                               private StageControl::Listener,
                               private juce::Timer {
   public:
    //==============================================================================
    ProfilerAudioProcessor(juce::File profileDirectory = {},
                           juce::File playViewSettingsFile = {},
                           juce::File presetDirectory = {},
                           juce::File catalogDirectory = {});
    ~ProfilerAudioProcessor() override;

    //==============================================================================
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

#ifndef JucePlugin_PreferredChannelConfigurations
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
#endif

    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    //==============================================================================
    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    //==============================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    //==============================================================================
    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    //==============================================================================
    juce::AudioProcessorValueTreeState _apvts{*this, nullptr, "Parameters", createParameterLayout()};

    //===================================== Our func ===============================

    // Loading the Impulse responce file
    void loadIRFile();
    bool loadIRFile(const juce::File& file);
    void unloadIRFile();
    bool loadAmpFile(const juce::File& file);
    bool loadAmpFromMemory(const void* data, size_t size);
    bool loadPedalFromMemory(const void* data, size_t size);
    void unloadPedal();
    bool isPedalModelLoaded() const noexcept;
    void setNeuralQuality(SpectraAmp::Quality quality);
    SpectraAmp::Quality getNeuralQuality() const noexcept;
    void ensurePedalInChain();
    bool loadIrFromMemory(const void* data, size_t size);
    bool loadProtectedAmp(const void* data, size_t size);
    bool loadSpectraModel(const void* cipher, size_t cipherSize, const uint8_t* key, size_t keySize);
    void setAmpCondition(int profile, float amountPercent);
    bool loadProtectedIr(const void* data, size_t size);
    bool isSpectraLoaded() const noexcept;
    bool unlockSpectraSession(const juce::String& accessToken);
    juce::String spectraDeviceId() const;
    void lockSpectraSession();
    bool beginIrCapture(juce::String* errorMessage);
    bool irCaptureFinished() const noexcept;
    bool sealIrCapture(juce::MemoryBlock& sealed, std::array<std::uint8_t, 32>& key, juce::String* errorMessage);
    bool storeCapturedIr(const juce::String& title,
                         const std::array<std::uint8_t, 32>& key,
                         const juce::MemoryBlock& sealed,
                         juce::String* errorMessage);
    bool beginAmpCapture(std::vector<float> send, juce::String* errorMessage);
    bool isAmpCaptureRunning() const noexcept;
    float getAmpCaptureProgress() const noexcept;
    bool ampCaptureFinished() const noexcept;
    bool takeAmpCapture(std::vector<float>& sent, std::vector<float>& recorded);
    void stopAmpCapture();
    bool releaseStoppedAmpCapture();
    void unloadAmpFile();
    bool isIRLoaded() const noexcept;
    bool isAmpFileLoaded() const noexcept;
    bool isAmpModelLoaded() const noexcept;
    juce::String ampFidelityNote() const;
    juce::String pedalFidelityNote() const;
    juce::File getCurrentIRFile() const;
    juce::File getCurrentAmpFile() const;
    bool applyProfile(int profileIndex, juce::String* errorMessage = nullptr);
    void syncLoadedFilesWithCurrentProfile();
    juce::String getAppliedProfileId() const;
    void clearAppliedProfile();
    ProfileManager& getProfileManager() noexcept;
    const ProfileManager& getProfileManager() const noexcept;
    PresetManager& getPresetManager() noexcept;
    ProfileCatalog& getProfileCatalog() noexcept;
    bool saveCurrentPreset(const juce::String& name, juce::String* errorMessage = nullptr);
    bool overwritePresetWithCurrentChain(int presetIndex, juce::String* errorMessage = nullptr);
    bool resetPresetToEmpty(int presetIndex, juce::String* errorMessage = nullptr);
    bool presetMatchesCurrentChain(int presetIndex) const;
    bool applyPreset(int presetIndex, juce::String* errorMessage = nullptr);
    // The captures a preset plays through that are not on this computer.
    std::vector<PresetCapture> missingCaptures(const Preset& preset) const;
    // Fills the capture titles and block names a shared preset carries.
    Preset annotatePreset(Preset preset) const;
    // Range le profil chiffré sans le charger dans la chaîne.
    bool storeEncryptedProfile(ProfileCatalog::Kind kind,
                               const juce::String& id,
                               const juce::String& title,
                               const juce::MemoryBlock& cipher,
                               const juce::MemoryBlock& key,
                               int conditionProfile,
                               float conditionAmount,
                               bool local,
                               juce::String* errorMessage = nullptr,
                               bool factory = false);
    bool importEncryptedProfile(ProfileCatalog::Kind kind,
                                const juce::String& id,
                                const juce::String& title,
                                const juce::MemoryBlock& cipher,
                                const juce::MemoryBlock& key,
                                int conditionProfile,
                                float conditionAmount,
                                bool local,
                                juce::String* errorMessage = nullptr);
    bool loadCatalogProfile(ProfileCatalog::Kind kind,
                            const juce::String& id,
                            juce::String* errorMessage = nullptr);
    juce::String getActiveAmpProfileId() const;
    juce::String getActiveIrProfileId() const;
    juce::String getActivePedalProfileId() const;
    void clearActiveAmpProfile();
    void clearActiveIrProfile();
    void clearActivePedalProfile();
    float getRmsLevelInput() const noexcept;
    float getRmsLevelOutput() const noexcept;
    bool readTuner(Fx::TunerSnapshot& snapshot) const;
    bool readFxMeter(SignalChain::Stage stage, float& levelDb, float& reductionDb) const;
    // Tempo of the synced effects: tap it, set it, read the one in use (host or own).
    void tapTempo();
    void setTempo(double bpm);
    double currentTempo() const noexcept;
    void looperCommand(FxDsp::LooperCommand command);
    void readLooper(FxDsp::LooperSnapshot& snapshot) const noexcept;

    // Live: scenes of the current preset, the setlist, the MIDI map, output routing.
    static constexpr int kSceneCount = 8;
    void storeScene(int index);
    bool recallScene(int index);
    bool isSceneStored(int index) const;
    int currentScene() const noexcept { return _currentScene.load(); }
    bool stepSetlist(int delta);
    bool loadProgram(int program);
    StageControl::MidiMap& getMidiMap() noexcept { return _midiMap; }
    void saveMidiMap() const;
    void logAction(Log::LogLevel level, Log::LogCategory category, const juce::String& message) const;
    void logBlockMove(SignalChain::Stage stage, SignalChain::BlockRef from, SignalChain::BlockRef to, bool swapped);
    // 0: stereo; 1: processed mono on the left, the dry guitar (DI) on the right;
    // 2: mono on the left, the FX send on the right, the return on input 2;
    // 3: stereo, the FX send on outputs 3-4, the return on input 2.
    int getOutputRouting() const noexcept { return _outputRouting.load(); }
    void setOutputRouting(int routing);
    // The buses a routing needs (the standalone app applies it to the audio device).
    BusesLayout layoutForRouting(int routing) const;
    // Told when a scene, the setlist or a MIDI program change changed the sound.
    juce::ChangeBroadcaster& getStageBroadcaster() noexcept { return _stageBroadcaster; }
    // Message thread: acts on what the foot controller posted (the timer calls it).
    void handleStageEvents();
    SignalChain::Layout getChainLayout() const noexcept;
    void setChainLayout(const SignalChain::Layout& layout);
    void resetChainLayout();
    void placeChainStage(SignalChain::Stage stage, int slot);
    void clearChainSlot(int slot);
    void clearAllChainBlocks();
    void swapChainSlots(int fromSlot, int toSlot);
    // The open editor follows one chain slot. Each pedal, amp, cab and EQ keeps its own model and knobs.
    void setEditingChainSlot(int chainSlot);
    bool isAmpLoadedAt(int chainSlot) const noexcept;
    bool isPedalLoadedAt(int chainSlot) const noexcept;
    bool isIrLoadedAt(int chainSlot) const noexcept;
    bool isStageEnabledAt(int chainSlot, SignalChain::Stage stage) const noexcept;
    int blockOrdinal(SignalChain::Stage stage) const;
    bool isChainSlotBypassed(int chainSlot) const noexcept;
    void setChainSlotBypassed(int chainSlot, bool bypassed);
    void toggleChainSlotBypass(int chainSlot);
    SignalChain::ParallelRoute getParallelRoute() const noexcept;
    void setParallelRoute(const SignalChain::ParallelRoute& route);
    void clearParallelRoute();
    SignalChain::ForkGraph getForkGraph() const;
    void setForkGraph(const SignalChain::ForkGraph& graph);
    void replacePathBStage(int visualIndex, SignalChain::Stage stage);

   private:
    enum ChainPositions {
        Gain = 0,
        NoiseGate
    };

    enum EqPositions {
        LowShelf = 0,
        Peak1,
        Peak2,
        Peak3,
        Peak4,
        HighShelf
    };

    using Filter = juce::dsp::ProcessorDuplicator<
        juce::dsp::IIR::Filter<float>,
        juce::dsp::IIR::Coefficients<float>>;

    using Chain = juce::dsp::ProcessorChain<
        juce::dsp::Gain<float>,
        juce::dsp::NoiseGate<float>>;

    using EqChain = juce::dsp::ProcessorChain<
        Filter,
        Filter,
        Filter,
        Filter,
        Filter,
        Filter>;

    Chain _chain;
    static constexpr int kChainCopies = SignalChain::movableSlotCount;
    static constexpr int kSlotPrograms =
        SignalChain::ParallelRoute::pathBBase + SignalChain::ParallelRoute::pathBCount;

    std::array<EqChain, kSlotPrograms> _eqChains{};
    juce::dsp::Gain<float> _inputTrim;
    juce::dsp::Gain<float> _masterVolume;
    juce::dsp::Gain<float> _outputTrim;
    std::atomic<float> _rmsLevelInput{-60.0f};
    std::atomic<float> _rmsLevelOutput{-60.0f};

    static constexpr float SHELF_Q{EqBands::shelfQ};
    static constexpr float PEAK_Q{EqBands::peakQ};
    static constexpr double PARAMETER_RAMP_SECONDS{0.05};
    static constexpr double AMP_BYPASS_CROSSFADE_SECONDS{0.02};
    // The gate is a downward expander before the amp. Attack stays fast to keep the pick attack;
    // decay (release) and depth (ratio) are the "noiseDecay" and "noiseDepth" parameters.
    static constexpr float kGateAttackMs{1.0f};
    static constexpr float kGateDefaultDecayMs{250.0f};
    static constexpr float kGateDefaultDepth{3.0f};

    std::atomic<float>* _masterParam{nullptr};
    std::atomic<float>* _gainParam{nullptr};
    std::atomic<float>* _noiseParam{nullptr};
    std::atomic<float>* _noiseDecayParam{nullptr};
    std::atomic<float>* _noiseDepthParam{nullptr};
    std::atomic<float>* _inputParam{nullptr};
    std::atomic<float>* _outputParam{nullptr};

    std::array<std::atomic<float>*, EqBands::count> _eqGainParams{};
    std::array<std::atomic<float>*, EqBands::count> _eqFreqParams{};

    std::atomic<float>* _isMuteParam{nullptr};
    std::atomic<float>* _isEqEnabledParam{nullptr};
    std::atomic<float>* _isGateEnabledParam{nullptr};
    std::atomic<float>* _isAmpEnabledParam{nullptr};
    std::atomic<float>* _ampLevelMatchParam{nullptr};
    std::atomic<float>* _outputLimiterParam{nullptr};
    std::atomic<float>* _isCabEnabledParam{nullptr};
    std::atomic<float>* _cabLowCutParam{nullptr};
    std::atomic<float>* _isPedalEnabledParam{nullptr};
    std::atomic<float>* _pedalDriveParam{nullptr};
    std::atomic<float>* _pedalToneParam{nullptr};
    std::atomic<float>* _pedalLevelParam{nullptr};
    std::atomic<float>* _pedalModelParam{nullptr};
    std::atomic<float>* _conditionProfileParam{nullptr};
    std::atomic<float>* _conditionAmountParam{nullptr};
    std::atomic<float>* _splitModeParam{nullptr};
    std::atomic<float>* _splitRouteParam{nullptr};
    std::atomic<float>* _routeALevelParam{nullptr};
    std::atomic<float>* _routeAPanParam{nullptr};
    std::atomic<float>* _routeBLevelParam{nullptr};
    std::atomic<float>* _routeBPanParam{nullptr};
    std::atomic<float>* _routeBPolarityParam{nullptr};
    std::atomic<float>* _routeLevelParam{nullptr};
    std::atomic<float>* _tempoParam{nullptr};
    std::atomic<float>* _tempoHostParam{nullptr};
    std::vector<double> _tapTimes;

    StageControl::MidiMap _midiMap{_apvts};
    StageControl::TapTempo _midiTap;
    std::atomic<int> _currentScene{-1};
    std::atomic<int> _outputRouting{0};
    std::atomic<float> _pendingTempo{0.0f};
    juce::ChangeBroadcaster _stageBroadcaster;
    std::vector<float> _dryLeft;
    std::vector<float> _returnLeft;
    std::vector<float> _returnRight;
    std::vector<float> _sendLeft;
    std::vector<float> _sendRight;
    double _stageSampleRate = 48000.0;
    bool _captureRendering = false;
    Log::ApplicationLog _applicationLog{_apvts};
    void logSlotChange(int slot, SignalChain::Stage before, SignalChain::Stage after);
    void stageParameter(int index) noexcept override;
    void stageLooper(StageControl::Action action) override;
    void stageTap(double seconds) override;
    void timerCallback() override;
    void processMain(juce::AudioBuffer<float>& buffer);
    juce::ValueTree scenesTree();
    juce::File midiMapFile() const;

    std::array<juce::SmoothedValue<float>, EqBands::count> _eqGainSmoothed{};
    std::array<juce::SmoothedValue<float>, EqBands::count> _eqFreqSmoothed{};
    juce::SmoothedValue<float> _cabLowCutSmoothed;
    bool _eqCoeffsDirty{true};
    // The layout is two words (stages above 31 need a sixth bit); a sequence count
    // lets the audio thread read both from the same edit.
    std::atomic<std::uint64_t> _chainLayoutPacked{SignalChain::defaultPacked};
    std::atomic<std::uint16_t> _chainLayoutExtra{0};
    std::atomic<std::uint32_t> _chainLayoutSequence{0};
    void storeChainLayout(const SignalChain::Layout& layout);
    void updateLooperNeed(const SignalChain::Layout& layout);
    std::atomic<std::uint16_t> _slotBypassMask{0};
    std::atomic<std::uint32_t> _routeHeader{0};
    std::atomic<std::uint32_t> _routePathB{0};
    std::atomic<std::uint8_t> _routeBypass{0};
    juce::CriticalSection _forkLock;
    SignalChain::ForkGraph _forkGraph;
    std::unique_ptr<BranchWorker> _branchWorker;
    std::unique_ptr<Diagnostics::Session> _logSession;
    std::vector<float> _directInputLeft;
    std::vector<float> _directInputRight;
    Fx::FxRack _fx;
    int _reportedLatency = 0;

    std::array<Filter, kSlotPrograms> _cabLowCuts{};
    std::array<PedalDrive, kSlotPrograms> _pedalDrives{};
    std::array<AmpCondition, kChainCopies> _ampConditions{};
    std::array<std::vector<float>, kChainCopies> _ampInputScratch{};
    std::array<std::vector<float>, kChainCopies> _ampWetScratch{};
    std::array<std::vector<float>, kChainCopies> _pedalInputScratch{};
    std::array<std::vector<float>, kChainCopies> _pedalWetScratch{};

    enum class IrCaptureState {
        Idle = 0,
        Recording = 1,
        Complete = 2
    };

    struct IrCapture {
        std::atomic<int> state{static_cast<int>(IrCaptureState::Idle)};
        std::atomic<std::uint32_t> index{0};
        std::vector<float> sweep;
        std::vector<float> recorded;
        std::size_t sweepFrames = 0;
        double sampleRate = 0.0;
    };

    enum class AmpCaptureState {
        Idle = 0,
        Recording = 1,
        Complete = 2,
        Stopping = 3,
        Stopped = 4
    };

    struct AmpCaptureSession {
        std::atomic<int> state{static_cast<int>(AmpCaptureState::Idle)};
        std::atomic<std::uint32_t> index{0};
        std::vector<float> send;
        std::vector<float> recorded;
    };

    ProfileManager _profileManager;
    PresetManager _presetManager;
    ProfileCatalog _profileCatalog;
    juce::String _activeAmpProfileId;
    juce::String _activeIrProfileId;
    juce::String _activePedalProfileId;
    SpectraEngine _spectra;
    IrCapture _irCapture;
    AmpCaptureSession _ampCapture;

    bool renderIrCapture(juce::AudioBuffer<float>& buffer);
    bool renderAmpCapture(juce::AudioBuffer<float>& buffer);
    juce::String _appliedProfileId;

    void updateEqCoefficients();
    void updateCabLowCutCoefficients();
    void applyProfileFileValues(const juce::NamedValueSet& values, juce::String* warning = nullptr);
    Preset capturePreset(const juce::String& name) const;
    juce::StringArray describeChain(const Preset& preset) const;
    void applyPresetDocument(const Preset& preset);
    struct StageCursor {
        int amp = 0;
        int cab = 0;
        int eq = 0;
        int pedal = 0;
        std::array<int, 32> fx{};
    };

    struct BranchTask {
        ProfilerAudioProcessor* processor = nullptr;
        SignalChain::Layout layout{};
        SignalChain::ParallelRoute route{};
        float* left = nullptr;
        float* right = nullptr;
        int numSamples = 0;
        int begin = 0;
        int end = 0;
        bool pathB = false;
        int pathBypassOffset = 0;
        int lane = 0;
        bool sharedGain = true;
        float ampGain = 1.0f;
        StageCursor cursor{};
    };

    void processGateStage(juce::dsp::ProcessContextReplacing<float>& context);
    void processAmpStage(float* channel,
                         int numSamples,
                         int instance,
                         int slot,
                         bool slotEnabled,
                         bool sharedGain,
                         float ampGain);
    void processCabStage(float* channel, int numSamples, int instance, int slot, bool slotEnabled);
    void processEqStage(float* channel, int numSamples, int instance, int slot, bool slotEnabled);
    void processPedalStage(float* channel, int numSamples, int instance, int slot, bool slotEnabled);
    void processBranch(BranchTask& task);
    void processParallel(const SignalChain::Layout& layout,
                         const SignalChain::ParallelRoute& route,
                         float* left,
                         float* right,
                         int numSamples,
                         float ampGain);
    void processForkSequence(const SignalChain::Layout& layout,
                             const SignalChain::ForkGraph& graph,
                             float* left,
                             float* right,
                             int numSamples,
                             float ampGain);
    static void runBranchJob(void* raw);
    void advanceCursor(const SignalChain::Layout& layout, int begin, int end, StageCursor& cursor) const noexcept;
    void noteStage(SignalChain::Stage stage, StageCursor& cursor) const noexcept;
    int latencyFor(SignalChain::Stage stage, bool slotBypassed, bool includeCab, int slot) const;
    int latencyRange(const SignalChain::Layout& layout, int begin, int end, bool includeCab) const;
    int latencyPathB(const SignalChain::ParallelRoute& route, bool includeCab) const;
    bool rangeHas(const SignalChain::Layout& layout, int begin, int end, SignalChain::Stage stage) const noexcept;
    bool pathBHas(const SignalChain::ParallelRoute& route, SignalChain::Stage stage) const noexcept;
    bool rangeIsHeavy(const SignalChain::Layout& layout, int begin, int end) const;
    bool pathBIsHeavy(const SignalChain::ParallelRoute& route) const;
    bool isPathBBypassed(int index) const noexcept;
    void ensureAudioScratch(int numSamples);
    void applyAlign(int lane, float* left, float* right, int numSamples, int delaySamples);
    void startBranchWorker();
    void stopBranchWorker();
    void syncAmpCopies(bool force = false);
    void setEqBypassed(bool bypassed);
    static constexpr size_t kMaxIrBytes = 64u * 1024u * 1024u;
    void updateReportedLatency();
    struct AmpModelMetadata {
        int inputSkip = 0;
        float inputGain = 1.0f;
        float outputGain = 1.0f;
    };

    static float getParameterValue(const std::atomic<float>* parameter, float fallback) noexcept;
    static bool isCompatibleAmpModel(const RTNeural::Model<float>& model);
    static float getMasterGainLinear(float masterPercent) noexcept;
    std::unique_ptr<RTNeural::Model<float>> parseAmpModel(const void* data,
                                                          size_t size,
                                                          AmpModelMetadata* metadata) const;
    bool publishAmpModel(std::unique_ptr<RTNeural::Model<float>> model,
                         const juce::File& sourceFile,
                         const AmpModelMetadata& metadata);
    bool installAmpPayload(const void* data, size_t size, const juce::File& sourceFile);
    static juce::String fidelityNoteFromModel(const void* data, size_t size);
    bool installAmpAtSlot(int slot, const void* data, size_t size, const juce::File& sourceFile);
    bool loadIrAtSlot(int slot, const void* data, size_t size);

    int firstChainSlot(SignalChain::Stage stage) const;
    int countChainStage(SignalChain::Stage stage) const;
    SignalChain::Stage stageAtSlot(int slot) const;
    int liveSlot(SignalChain::Stage stage) const noexcept;
    void storeLiveSlot(SignalChain::Stage stage, int slot) noexcept;
    int implicitSlot(SignalChain::Stage stage) const;
    bool readsLiveSlot(SignalChain::Stage stage, int slot) const noexcept;
    bool claimsSharedEngine(SignalChain::Stage stage, int slot) const;
    int targetSlot(SignalChain::Stage stage) const;
    void noteSlotReplaced(int slot, SignalChain::Stage previous, SignalChain::Stage next);
    void diffChainSlots(const SignalChain::Layout& previous, const SignalChain::Layout& next);
    void diffPathBSlots(const SignalChain::ForkGraph& previous, const SignalChain::ForkGraph& next);
    void bindSharedOwners();
    void captureStage(SignalChain::Stage stage, int slot);
    void pushStage(SignalChain::Stage stage, int slot);
    void assignParameter(const char* parameterId, float value);
    void resetPedalKnobs(int slot);
    void resetAmpKnobs(int slot);
    void resetEqKnobs(int slot);
    void resetCabKnobs(int slot);
    void clearPedalSlot(int slot);
    void clearAmpSlot(int slot);
    void clearCabSlot(int slot);
    void swapSlotPrograms(int fromSlot, int toSlot);
    void prepareExtraEngine(SpectraAmp& engine, bool pedal);
    SpectraAmp* pedalEngineFor(int slot) noexcept;
    const SpectraAmp* pedalEngineFor(int slot) const noexcept;
    SpectraAmp* ampEngineFor(int slot) noexcept;
    const SpectraAmp* ampEngineFor(int slot) const noexcept;
    bool usesSharedAmp(int slot) const noexcept;
    bool usesSharedCab(int slot) const noexcept;
    float stageKnob(SignalChain::Stage stage, int slot, const std::atomic<float>* live, const std::atomic<float>& stored) const noexcept;
    void reloadSlotIrs();
    juce::String encodeBlockPrograms() const;
    void readBlockPrograms(const juce::String& encoded, juce::String* warning = nullptr);

    //==============================================================================
    juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ProfilerAudioProcessor)

    //================================= Ir load =====================================

    // Buffer that contain the ir
    juce::AudioBuffer<float> _irBuffer;
    juce::MemoryBlock _irBytes;

    // Is ir loaded bool
    bool _irLoaded = false;
    juce::File _currentIRFile;

    std::array<juce::dsp::Convolution, kSlotPrograms> _cabConvolvers{};

    //================================= Amp file load ====================================
    bool _ampFileLoaded = false;
    juce::File _currentAmpFile;

    //================================= RTNeural Load ====================================
    // Declaration of the model type (for example, a generic sequential model)
    // You can adjust the type according to your model architecture (LSTM, Dense, Conv, etc.)
    std::unique_ptr<RTNeural::Model<float>> _neuralAmp;
    std::vector<std::unique_ptr<RTNeural::Model<float>>> _ampCopies;
    SpectraAmp _spectraAmp;
    SpectraAmp _spectraPedal;
    juce::String _ampFidelity;
    juce::String _pedalFidelity;
    std::array<std::vector<float>, 2> _splitLeft{};
    std::array<std::vector<float>, 2> _splitRight{};
    std::array<std::vector<float>, 2> _alignLeft{};
    std::array<std::vector<float>, 2> _alignRight{};
    std::array<int, 2> _alignWrite{};

    juce::CriticalSection _ampModelLock;
    bool _ampLoaded = false;  // Initialized to false until the JSON is loaded
    int _ampInputSkip = 0;
    float _ampInputGain = 1.0f;
    float _ampOutputGain = 1.0f;
    std::array<juce::SmoothedValue<float>, kChainCopies> _ampWetMix{};

    // Keep the oversampler if needed, but be careful with the model's training sample rate!
    juce::dsp::Oversampling<float> oversampler{2, 2, juce::dsp::Oversampling<float>::filterHalfBandPolyphaseIIR, true};

    std::array<juce::dsp::ProcessorDuplicator<juce::dsp::IIR::Filter<float>, juce::dsp::IIR::Coefficients<float>>,
               kChainCopies>
        _dcBlockers{};

    // One program per chain slot. The shared engines stay the first block of that type so a
    // single pedal, amp or cab keeps the path the rest of the plugin already uses.
    struct SlotAudio {
        std::atomic<float> pedalDrive{4.0f};
        std::atomic<float> pedalTone{65.0f};
        std::atomic<float> pedalLevel{0.0f};
        std::atomic<float> pedalModel{0.0f};
        std::atomic<float> pedalOn{1.0f};
        std::atomic<float> ampOn{1.0f};
        std::atomic<float> ampGain{0.0f};
        std::atomic<float> ampMatch{1.0f};
        std::atomic<float> conditionProfile{0.0f};
        std::atomic<float> conditionAmount{0.0f};
        std::atomic<float> eqOn{1.0f};
        std::atomic<float> eqGain[EqBands::count];
        std::atomic<float> eqFreq[EqBands::count];
        std::atomic<float> cabOn{1.0f};
        std::atomic<float> cabLowCut{80.0f};
        std::atomic<bool> irLoaded{false};
        std::atomic<int> ampSkip{0};
        std::atomic<float> ampIn{1.0f};
        std::atomic<float> ampOut{1.0f};
        std::atomic<bool> ampNeural{false};

        SlotAudio() {
            for (int band = 0; band < EqBands::count; ++band) {
                eqGain[band].store(EqBands::specs[band].defaultDb, std::memory_order_relaxed);
                eqFreq[band].store(EqBands::specs[band].defaultHz, std::memory_order_relaxed);
            }
        }
    };

    struct SlotMeta {
        juce::String pedalId;
        juce::String pedalNote;
        juce::String ampId;
        juce::String ampNote;
        juce::String irId;
        juce::MemoryBlock irBytes;
    };

    std::array<SlotAudio, kSlotPrograms> _slotAudio{};
    std::array<SlotMeta, kSlotPrograms> _slotMeta{};
    std::array<std::unique_ptr<SpectraAmp>, kSlotPrograms> _slotPedal{};
    std::array<std::unique_ptr<SpectraAmp>, kSlotPrograms> _slotAmp{};
    std::array<std::unique_ptr<RTNeural::Model<float>>, kSlotPrograms> _slotNeural{};
    std::atomic<int> _livePedal{-1};
    std::atomic<int> _liveAmp{-1};
    std::atomic<int> _liveEq{-1};
    std::atomic<int> _liveCab{-1};
    std::atomic<int> _pedalOwner{-1};
    std::atomic<int> _ampOwner{-1};
    std::atomic<int> _cabOwner{-1};
};
