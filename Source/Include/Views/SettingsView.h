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

    std::function<void()> onCheckForUpdates;
    // La langue est déjà appliquée : il reste à reconstruire les écrans.
    std::function<void()> onLanguageChanged;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void refreshLoggingSettings();
    bool isBusy() const noexcept { return _capturePanel.isBusy() || _ampPanel.isBusy() || _pedalPanel.isBusy(); }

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
    unsigned _loggingRevision = 0;
    IrCapturePanel _capturePanel;
    AmpCapturePanel _ampPanel;
    AmpCapturePanel _pedalPanel;

    juce::Label _titleLabel;
    juce::Label _troubleshootingLabel;
    CustomComboBox _troubleshootingMenu;
    juce::Label _hardwareInfoLabel;
    CustomComboBox _hardwareInfoMenu;
    juce::Label _hardwareInfoHint;
    juce::Label _logFilesLabel;
    CustomTextButton _openLogsButton{"Open log directory"};
#if JUCE_DEBUG
    CustomTextButton _crashButton{"! Crash app !"};
#endif
    juce::Label _neuralQualityLabel;
    CustomComboBox _neuralQualityMenu;
    juce::Label _languageLabel;
    CustomComboBox _languageMenu;
    juce::Label _versionLabel;
    juce::Label _asioTrademarkLabel;
    CustomTextButton _updateButton{"Check for updates"};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SettingsView)
};
