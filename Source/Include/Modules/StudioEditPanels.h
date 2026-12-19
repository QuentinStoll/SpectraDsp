#pragma once

#include <JuceHeader.h>

#include <array>
#include <atomic>
#include <vector>

#include "Components/CustomComboBox.h"
#include "Components/CustomKnob.h"
#include "Components/CustomLevelMeter.h"
#include "Components/CustomToggleButton.h"
#include "Components/PedalResponseDisplay.h"
#include "Components/SoundPickerView.h"
#include "Localisation.h"
#include "Modules/BasicEqModule.h"
#include "Stylesheet.h"

class ProfilerAudioProcessor;

class EqResponseDisplay : public juce::Component,
                          private juce::AudioProcessorValueTreeState::Listener {
   public:
    explicit EqResponseDisplay(juce::AudioProcessorValueTreeState& apvts);
    ~EqResponseDisplay() override;

    void paint(juce::Graphics& g) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseMove(const juce::MouseEvent& event) override;
    void mouseExit(const juce::MouseEvent& event) override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;
    void setBypassed(bool shouldBeBypassed);

   private:
    static constexpr int kCurvePoints = 256;

    juce::AudioProcessorValueTreeState& _apvts;
    bool _bypassed = false;
    int _dragBand = -1;
    int _hoverBand = -1;
    bool _gestureActive = false;
    mutable bool _curveValid = false;
    mutable std::atomic<bool> _repaintPosted{false};
    mutable std::array<double, kCurvePoints> _curveMagnitudes{};

    void parameterChanged(const juce::String& parameterID, float newValue) override;
    void listenToEqParams(bool shouldListen);
    juce::Rectangle<float> plotArea() const;
    float xForHz(float hz) const;
    float yForDb(float db) const;
    float hzFromX(float x) const;
    float dbFromY(float y) const;
    juce::Point<float> bandPoint(int band) const;
    int findBandAt(juce::Point<float> pos) const;
    float bandGain(int band) const;
    float bandFreq(int band) const;
    float curveDbAt(float hz) const;
    void ensureEqCurve() const;
    void invalidateEqCurve();
    void requestRepaint();
    void setBandFromPosition(int band, juce::Point<float> pos);
    void beginBandGesture(int band);
    void endBandGesture();
    void resetBand(int band);
    void updateHover(juce::Point<float> pos);
    void setRangedParam(const char* parameterId, float value);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(EqResponseDisplay)
};

class InputGatePanel : public juce::Component {
   public:
    explicit InputGatePanel(juce::AudioProcessorValueTreeState& apvts);
    ~InputGatePanel() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void refreshBypassState();

   private:
    juce::AudioProcessorValueTreeState& _apvts;
    juce::Label _title{"", tr("Input / Gate")};
    juce::Label _summary{"", tr("Input trim and noise gate (threshold, decay, depth) before the amp model.")};
    juce::TextButton _bypass{tr("Bypass")};
    CustomKnob _inputTrimKnob{tr("Input Trim"), -12.0f, 12.0f, 0.0f, "dB"};
    CustomKnob _noiseGateKnob{tr("Threshold"), 0.0f, 60.0f, 10.0f, "dB"};
    CustomKnob _noiseDecayKnob{tr("Decay"), 20.0f, 500.0f, 250.0f, "ms", 1.0f};
    CustomKnob _noiseDepthKnob{tr("Depth"), 1.5f, 10.0f, 3.0f, ":1"};
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> _inputAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> _noiseAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> _decayAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> _depthAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(InputGatePanel)
};

class AmpProfilerPanel : public juce::Component,
                         private juce::ChangeListener {
   public:
    explicit AmpProfilerPanel(ProfilerAudioProcessor& processor);
    ~AmpProfilerPanel() override;

    void refreshAssets();

    std::function<void(const juce::String&, bool)> onStatusMessage;
    std::function<void()> onAssetsChanged;
    std::function<void(const juce::String& profileId)> onProfileUnavailable;
    std::function<void(std::vector<juce::String> ids, const juce::String& thenLoad)> onDownloadRequested;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void loadProfile(const juce::String& id);
    void setDownloading(bool downloading) { _library.setDownloading(downloading); }

   private:
    ProfilerAudioProcessor& _processor;
    juce::Label _title{"", tr("Amp")};
    juce::Label _bypassLabel{"", tr("No model loaded")};
    CustomToggleButton _ampEnabled{tr("Amp Enabled")};
    SoundPickerView _library{ProfilerStyle::Colors::rigAmp};

    void showProfiles();
    void refreshNetworkSize();
    void changeListenerCallback(juce::ChangeBroadcaster* source) override;
    CustomKnob _outputKnob{tr("Gain"), -12.0f, 12.0f, 0.0f, "dB"};
    juce::TextButton _levelMatch{tr("Level Match")};
    juce::TextButton _networkSize{tr("Auto")};
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> _levelMatchAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> _ampEnabledAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> _outputAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AmpProfilerPanel)
};

class CabinetIrPanel : public juce::Component,
                       private juce::ChangeListener {
   public:
    explicit CabinetIrPanel(ProfilerAudioProcessor& processor);
    ~CabinetIrPanel() override;

    void refreshAssets();

    std::function<void(const juce::String&, bool)> onStatusMessage;
    std::function<void()> onAssetsChanged;
    std::function<void(const juce::String& profileId)> onProfileUnavailable;
    std::function<void(std::vector<juce::String> ids, const juce::String& thenLoad)> onDownloadRequested;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void loadProfile(const juce::String& id);
    void setDownloading(bool downloading) { _library.setDownloading(downloading); }

   private:
    ProfilerAudioProcessor& _processor;
    juce::Label _title{"", tr("Cabinet / IR")};
    juce::Label _bypassLabel{"", tr("No IR loaded")};
    CustomToggleButton _cabEnabled{tr("Cab Enabled")};
    SoundPickerView _library{ProfilerStyle::Colors::rigCab};
    std::unique_ptr<juce::FileChooser> _irChooser;

    void showProfiles();
    void importWavIr();
    void changeListenerCallback(juce::ChangeBroadcaster* source) override;
    CustomKnob _lowCutKnob{tr("Low Cut"), 20.0f, 250.0f, 80.0f, "Hz", 1.0f};
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> _cabEnabledAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> _lowCutAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(CabinetIrPanel)
};

class EqPostFxPanel : public juce::Component {
   public:
    explicit EqPostFxPanel(juce::AudioProcessorValueTreeState& apvts);
    ~EqPostFxPanel() override = default;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void refreshBypassState();

   private:
    juce::Label _title{"", tr("EQ / Post-FX")};
    juce::Label _bypassLabel{"", tr("Bypassed")};
    CustomToggleButton _eqEnabled{tr("EQ Enabled")};
    EqResponseDisplay _eqDisplay;
    BasicEqModule _eqModule;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> _eqAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(EqPostFxPanel)
};

class PedalDrivePanel : public juce::Component,
                        private juce::ChangeListener,
                        private juce::Timer {
   public:
    explicit PedalDrivePanel(ProfilerAudioProcessor& processor);
    ~PedalDrivePanel() override;

    std::function<void(const juce::String&, bool)> onStatusMessage;
    std::function<void()> onAssetsChanged;
    std::function<void(const juce::String& profileId)> onProfileUnavailable;
    std::function<void(std::vector<juce::String> ids, const juce::String& thenLoad)> onDownloadRequested;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void refreshBypassState();
    void loadProfile(const juce::String& id);
    void setDownloading(bool downloading) { _library.setDownloading(downloading); }

   private:
    static constexpr const char* circuitId = "pedal-circuit";

    ProfilerAudioProcessor& _processor;
    juce::Label _title{"", tr("Overdrive")};
    juce::Label _bypassLabel{"", tr("Bypassed")};
    SoundPickerView _library{ProfilerStyle::Colors::rigPedal};
    CustomComboBox _model;
    CustomToggleButton _enabled{tr("Pedal Enabled")};
    CustomKnob _driveKnob{tr("Drive"), 0.0f, 10.0f, 4.0f, ""};
    CustomKnob _toneKnob{tr("Tone"), 0.0f, 100.0f, 65.0f, "%", 1.0f};
    CustomKnob _levelKnob{tr("Level"), -24.0f, 24.0f, 0.0f, "dB"};
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> _enabledAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> _modelAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> _driveAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> _toneAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> _levelAttachment;

    void showProfiles();
    void refreshNetworkSize();
    void refreshCircuit();
    void changeListenerCallback(juce::ChangeBroadcaster* source) override;
    void timerCallback() override;
    juce::TextButton _networkSize{tr("Auto")};
    juce::Label _character;
    PedalResponseDisplay _response;
    int _shownModel = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PedalDrivePanel)
};

class MasterVolumePanel : public juce::Component,
                          private juce::Timer {
   public:
    explicit MasterVolumePanel(ProfilerAudioProcessor& processor);
    ~MasterVolumePanel() override;

    void paint(juce::Graphics& g) override;
    void resized() override;

   private:
    ProfilerAudioProcessor& _processor;
    juce::Label _title{"", tr("Master Volume")};
    juce::Label _summary{"", tr("Output level after the signal chain.")};
    CustomKnob _masterKnob{tr("Master"), 0.0f, 100.0f, 50.0f, "%", 1.0f};
    CustomKnob _outputTrimKnob{tr("Output Trim"), -12.0f, 12.0f, 0.0f, "dB"};
    juce::TextButton _outputLimiter{tr("Limiter")};
    Gui::VerticalLevelMeter _outputMeter;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> _masterAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> _outputAttachment;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> _limiterAttachment;

    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MasterVolumePanel)
};
