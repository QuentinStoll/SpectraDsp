#include "Views/SettingsView.h"

#include "AppUpdate.h"
#include "CrashReporter.h"
#include "Diagnostics.h"
#include "Localisation.h"
#include "PluginProcessor.h"
#include "Stylesheet.h"
#include "UiSettings.h"

SettingsView::SettingsView(ProfilerAudioProcessor& processor)
    : _processor(processor),
      _capturePanel(processor),
      _ampPanel(processor, AmpCapturePanel::Target::Amp),
      _pedalPanel(processor, AmpCapturePanel::Target::Pedal) {
    _generalTab.onClick = [this]() {
        _page = Page::General;
        resized();
    };
    _captureTab.onClick = [this]() {
        _page = Page::CloneIr;
        resized();
    };
    _ampTab.onClick = [this]() {
        _page = Page::CloneAmp;
        resized();
    };
    _pedalTab.onClick = [this]() {
        _page = Page::ClonePedal;
        resized();
    };
    addAndMakeVisible(_generalTab);
    addAndMakeVisible(_captureTab);
    addAndMakeVisible(_ampTab);
    addAndMakeVisible(_pedalTab);
    addChildComponent(_capturePanel);
    addChildComponent(_ampPanel);
    addChildComponent(_pedalPanel);

    _generalTab.setButtonText(tr("General"));
    _captureTab.setButtonText(tr("Clone IR"));
    _ampTab.setButtonText(tr("Clone amp"));
    _pedalTab.setButtonText(tr("Clone pedal"));
    _updateButton.setButtonText(tr("Check for updates"));

    _titleLabel.setText(tr("Settings"), juce::dontSendNotification);
    _titleLabel.setJustificationType(juce::Justification::centred);
    _titleLabel.setFont(ProfilerStyle::Fonts::bold(24.0f));
    _titleLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::text);

    addAndMakeVisible(_titleLabel);

    _troubleshootingLabel.setText(tr("Allow troubleshooting logs"), juce::dontSendNotification);
    _troubleshootingLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::text);
    addAndMakeVisible(_troubleshootingLabel);

    _troubleshootingMenu.addItem(tr("Don't allow"), 1);
    _troubleshootingMenu.addItem(tr("Allow"), 2);
    _troubleshootingMenu.onChange = [this]() {
        UiSettings::saveTroubleshootingSetting(_troubleshootingMenu.getSelectedId());
        Diagnostics::applySettings();
    };
    addAndMakeVisible(_troubleshootingMenu);

    _hardwareInfoLabel.setText(tr("Identifiable data in logs"), juce::dontSendNotification);
    _hardwareInfoLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::text);
    addAndMakeVisible(_hardwareInfoLabel);

    _hardwareInfoMenu.addItem(tr("Don't allow"), 1);
    _hardwareInfoMenu.addItem(tr("Allow"), 2);
    _hardwareInfoMenu.onChange = [this]() {
        UiSettings::saveHardwareInfoSetting(_hardwareInfoMenu.getSelectedId());
        Diagnostics::applySettings();
    };
    addAndMakeVisible(_hardwareInfoMenu);
    _hardwareInfoHint.setText(tr("Changing this option starts a new log file."), juce::dontSendNotification);
    _hardwareInfoHint.setColour(juce::Label::textColourId, ProfilerStyle::Colors::textMuted);
    _hardwareInfoHint.setFont(ProfilerStyle::Fonts::regular(12.0f));
    addAndMakeVisible(_hardwareInfoHint);
    refreshLoggingSettings();

    _logFilesLabel.setText(tr("Log files"), juce::dontSendNotification);
    _logFilesLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::text);
    addAndMakeVisible(_logFilesLabel);
    _openLogsButton.setButtonText(tr("Open log directory"));
    _openLogsButton.onClick = [] { Diagnostics::openLogDirectory(); };
    addAndMakeVisible(_openLogsButton);
#if JUCE_DEBUG
    // Developer builds only, and never in a host: it would take the user's session down.
    _crashButton.onClick = [] { CrashReporter::crashNow(); };
    addChildComponent(_crashButton);
#endif

    _neuralQualityLabel.setText(tr("Network"), juce::dontSendNotification);
    _neuralQualityLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::text);
    addAndMakeVisible(_neuralQualityLabel);

    _neuralQualityMenu.addItem(tr("Auto"), static_cast<int>(SpectraAmp::Quality::Auto));
    _neuralQualityMenu.addItem(tr("Heavy"), static_cast<int>(SpectraAmp::Quality::Full));
    _neuralQualityMenu.addItem(tr("Light"), static_cast<int>(SpectraAmp::Quality::Light));
    _neuralQualityMenu.setSelectedId(UiSettings::loadNeuralQualitySetting(),
                                     juce::dontSendNotification);
    _neuralQualityMenu.onChange = [this]() {
        const auto selected = _neuralQualityMenu.getSelectedId();
        UiSettings::saveNeuralQualitySetting(selected);
        _processor.setNeuralQuality(static_cast<SpectraAmp::Quality>(selected));
        _processor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Neural quality: " + _neuralQualityMenu.getText());
    };
    addAndMakeVisible(_neuralQualityMenu);

    // Chaque langue se nomme elle-même : on la reconnaît même dans la mauvaise.
    _languageLabel.setText(tr("Language"), juce::dontSendNotification);
    _languageLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::text);
    addAndMakeVisible(_languageLabel);

    _languageMenu.addItem("English", static_cast<int>(Localisation::Language::English));
    _languageMenu.addItem(juce::String::fromUTF8("Fran\xc3\xa7"
                                                 "ais"),
                          static_cast<int>(Localisation::Language::French));
    _languageMenu.setSelectedId(static_cast<int>(Localisation::current()), juce::dontSendNotification);
    _languageMenu.onChange = [this]() {
        const auto selected = static_cast<Localisation::Language>(_languageMenu.getSelectedId());
        UiSettings::saveLanguageSetting(static_cast<int>(selected));
        if (selected != Localisation::current()) {
            Localisation::apply(selected);
            _processor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Interface language changed.");
            if (onLanguageChanged) {
                onLanguageChanged();
            }
        }
    };
    addAndMakeVisible(_languageMenu);

    _versionLabel.setText("Version " + AppUpdate::currentTag(), juce::dontSendNotification);
    _versionLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::textMuted);
    addAndMakeVisible(_versionLabel);

    // Steinberg asks ASIO-compatible apps to credit the trademark. Shown on
    // Windows builds that compile with JUCE_ASIO (standalone device picker).
#if JUCE_WINDOWS && JUCE_ASIO
    _asioTrademarkLabel.setText("ASIO is a trademark of Steinberg Media Technologies GmbH",
                                juce::dontSendNotification);
    _asioTrademarkLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::textMuted);
    _asioTrademarkLabel.setFont(ProfilerStyle::Fonts::regular(12.0f));
    addAndMakeVisible(_asioTrademarkLabel);
#else
    _asioTrademarkLabel.setVisible(false);
#endif

    _updateButton.onClick = [this]() {
        if (onCheckForUpdates) {
            onCheckForUpdates();
        }
    };
    addAndMakeVisible(_updateButton);
}

void SettingsView::refreshLoggingSettings() {
    const auto revision = UiSettings::loggingRevision();
    if (_loggingRevision == revision)
        return;
    _loggingRevision = revision;
    _troubleshootingMenu.setSelectedId(UiSettings::loadTroubleshootingSetting(), juce::dontSendNotification);
    _hardwareInfoMenu.setSelectedId(UiSettings::loadHardwareInfoSetting(), juce::dontSendNotification);
    const bool enabled = _troubleshootingMenu.getSelectedId() == 2;
    _hardwareInfoLabel.setEnabled(enabled);
    _hardwareInfoMenu.setEnabled(enabled);
    _hardwareInfoHint.setVisible(enabled && _page == Page::General);
}

void SettingsView::paint(juce::Graphics& g) {
    ProfilerStyle::Surfaces::fillPanel(g, getLocalBounds().toFloat());
}

void SettingsView::resized() {
    auto area = getLocalBounds().reduced(24, 16);
    auto tabs = area.removeFromTop(32);
    _generalTab.setBounds(tabs.removeFromLeft(120));
    tabs.removeFromLeft(8);
    _captureTab.setBounds(tabs.removeFromLeft(120));
    tabs.removeFromLeft(8);
    _ampTab.setBounds(tabs.removeFromLeft(120));
    tabs.removeFromLeft(8);
    _pedalTab.setBounds(tabs.removeFromLeft(130));
    area.removeFromTop(12);

    const auto showGeneral = _page == Page::General;
    _titleLabel.setVisible(showGeneral);
    _troubleshootingLabel.setVisible(showGeneral);
    _troubleshootingMenu.setVisible(showGeneral);
    _hardwareInfoLabel.setVisible(showGeneral);
    _hardwareInfoMenu.setVisible(showGeneral);
    _hardwareInfoHint.setVisible(showGeneral && _hardwareInfoMenu.isEnabled());
    _logFilesLabel.setVisible(showGeneral);
    _openLogsButton.setVisible(showGeneral);
#if JUCE_DEBUG
    _crashButton.setVisible(showGeneral && _processor.wrapperType == juce::AudioProcessor::wrapperType_Standalone);
#endif
    _neuralQualityLabel.setVisible(showGeneral);
    _neuralQualityMenu.setVisible(showGeneral);
    _languageLabel.setVisible(showGeneral);
    _languageMenu.setVisible(showGeneral);
    _versionLabel.setVisible(showGeneral);
#if JUCE_WINDOWS && JUCE_ASIO
    _asioTrademarkLabel.setVisible(showGeneral);
#else
    _asioTrademarkLabel.setVisible(false);
#endif
    _updateButton.setVisible(showGeneral);
    for (auto [panel, page] : {std::pair<juce::Component*, Page>{&_capturePanel, Page::CloneIr},
                               std::pair<juce::Component*, Page>{&_ampPanel, Page::CloneAmp},
                               std::pair<juce::Component*, Page>{&_pedalPanel, Page::ClonePedal}}) {
        panel->setVisible(_page == page);
        panel->setBounds(area);
        if (_page == page) {
            panel->toFront(false);
        }
    }

    _titleLabel.setBounds(area.removeFromTop(juce::jmin(40, area.getHeight() / 8)));

    const auto rowHeight = juce::jlimit(24, 40, (area.getHeight() - 22) / 9);
    const auto rowGap = juce::jlimit(6, 14, area.getHeight() / 30);
    area.removeFromTop(rowGap);
    const auto row = [&area, rowHeight, rowGap](juce::Component& label, juce::Component& control) {
        auto line = area.removeFromTop(rowHeight);
        label.setBounds(line.removeFromLeft(270));
        line.removeFromLeft(20);
        control.setBounds(line.removeFromLeft(220));
        area.removeFromTop(rowGap);
    };
    row(_languageLabel, _languageMenu);
    row(_troubleshootingLabel, _troubleshootingMenu);
    row(_hardwareInfoLabel, _hardwareInfoMenu);
    _hardwareInfoHint.setBounds(area.removeFromTop(22));
    row(_logFilesLabel, _openLogsButton);
#if JUCE_DEBUG
    _crashButton.setBounds(_openLogsButton.getBounds().translated(_openLogsButton.getWidth() + 20, 0));
#endif
    row(_neuralQualityLabel, _neuralQualityMenu);
    row(_versionLabel, _updateButton);

#if JUCE_WINDOWS && JUCE_ASIO
    area.removeFromTop(12);
    _asioTrademarkLabel.setBounds(area.removeFromTop(24));
#endif
}
