#pragma once

#include <JuceHeader.h>

#include <functional>

#include "Components/CustomComboBox.h"
#include "Components/CustomTextButton.h"
#include "Views/AmpCapturePanel.h"
#include "Views/IrCapturePanel.h"

class ProfilerAudioProcessor;

class SettingsView : public juce::Component {
   public:
    explicit SettingsView(ProfilerAudioProcessor& processor);

    static void applySavedBackgroundColour();

    std::function<void()> onCheckForUpdates;

    void paint(juce::Graphics& g) override;
    void resized() override;

   private:
    enum class Page {
        General,
        CloneIr,
        CloneAmp,
        ClonePedal
    };

    ProfilerAudioProcessor& _processor;
    juce::TextButton _generalTab{"General"};
    juce::TextButton _captureTab{"Clone IR"};
    juce::TextButton _ampTab{"Clone amp"};
    juce::TextButton _pedalTab{"Clone pedal"};
    Page _page = Page::General;
    IrCapturePanel _capturePanel;
    AmpCapturePanel _ampPanel;
    AmpCapturePanel _pedalPanel;

    juce::Label _titleLabel;
    juce::Label _backgroundLabel;
    CustomComboBox _backgroundMenu;
    juce::Label _troubleshootingLabel;
    CustomComboBox _troubleshootingMenu;
    juce::Label _hardwareInfoLabel;
    CustomComboBox _hardwareInfoMenu;
    juce::Label _neuralQualityLabel;
    CustomComboBox _neuralQualityMenu;
    juce::Label _versionLabel;
    juce::Label _asioTrademarkLabel;
    CustomTextButton _updateButton{"Check for updates"};

    void applyBackgroundColour();
    void refreshColours();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SettingsView)
};
