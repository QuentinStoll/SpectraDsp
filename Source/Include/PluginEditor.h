#pragma once

#include <JuceHeader.h>

#include <atomic>
#include <memory>

#include "AppUpdate.h"
#include "Components/BlockPickerPage.h"
#include "Components/CustomLookAndFeel.h"
#include "Components/NotificationBanner.h"
#include "Components/RouteMixPanel.h"
#include "Components/SignalChainStrip.h"
#include "Components/UpdateOfferDialog.h"
#include "Modules/ExportProfilModule.h"
#include "Modules/FxEditPanel.h"
#include "Modules/StudioEditPanels.h"
#include "Modules/StudioTopBar.h"
#include "PluginProcessor.h"
#include "Views/ProfilView.h"
#include "Views/SettingsView.h"
#include "Views/StageView.h"

class ProfilerAudioProcessorEditor : public juce::AudioProcessorEditor,
                                     private juce::ChangeListener,
                                     private juce::AudioProcessorValueTreeState::Listener,
                                     private juce::ValueTree::Listener,
                                     private juce::Timer {
   public:
    ProfilerAudioProcessorEditor(ProfilerAudioProcessor&);
    ~ProfilerAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;
    void parentHierarchyChanged() override;
    void visibilityChanged() override;
    void broughtToFront() override;
    void mouseDown(const juce::MouseEvent& event) override;
    bool keyPressed(const juce::KeyPress& key) override;

   private:
    enum class OverlayMode {
        None,
        Settings,
        Library,
        Export,
        Live
    };

    // Tout ce qui affiche du texte : reconstruit d'un bloc au changement de langue.
    // L'ordre des membres est celui de leur construction.
    struct Views {
        Views(ProfilerAudioProcessor& processor, bool restoreLastPreset);

        juce::Component content;

        StudioTopBar topBar;
        SignalChainStrip signalChain;
        juce::Component editHost;
        InputGatePanel inputGatePanel;
        AmpProfilerPanel ampPanel;
        CabinetIrPanel cabinetPanel;
        EqPostFxPanel eqPanel;
        PedalDrivePanel pedalPanel;
        MasterVolumePanel masterPanel;
        FxEditPanel fxPanel;
        RouteMixPanel routeMixPanel;
        BlockPickerPage blockPicker;

        SettingsView settingsView;
        StageView stageView;
        juce::TextButton closeOverlayButton;
        juce::Component settingsHost;

        ProfilView libraryView;
        juce::Viewport exportViewport;
        ExportProfilModule exportModule;
        NotificationBanner notificationBanner;
        UpdateOfferDialog updateOffer;
    };

    ProfilerAudioProcessor& _audioProcessor;
    CustomLookAndFeel _customLookAndFeel;
    std::unique_ptr<Views> _ui;
    juce::TooltipWindow _tooltipWindow{this, 700};
    OverlayMode _overlayMode = OverlayMode::None;
    int _hostChromePasses = 0;
    bool _standaloneFullscreenRequested = false;
    bool _windowIconApplied = false;
    bool _updateInProgress = false;
    std::shared_ptr<std::atomic<bool>> _updateAlive;

    void buildViews();
    void rebuildViews();
    void translateHostChrome();

    void applyStandaloneWindowChrome();
    void applyWindowIcon();
    void applyHostWindowChrome();
    void requestStandaloneFullscreen();
    void openStandaloneFullscreen();

    void showStudio();
    void showOverlay(OverlayMode mode);
    void showEditPanel(SignalChainStrip::BlockId blockId);
    void showRouteMix(int forkId);
    void refreshRouteMixPanel();
    void refreshChainView();
    void refreshAfterPresetApplied();
    void openBlockPicker(int slot);
    void closeBlockPicker();
    void placeChosenBlock(int slot, SignalChain::Stage stage);
    void updateChainStatus();
    void toggleBlockBypass(SignalChainStrip::BlockId blockId);
    void showStatus(const juce::String& message, bool success);
    void checkForAppUpdate(bool userRequested);
    void presentAppUpdate(const AppUpdate::Offer& offer, bool userRequested);
    void applyAppUpdate(const AppUpdate::Offer& offer);
    void exportProfil(const juce::NamedValueSet& values, const juce::File& destinationFile);
    void createProfil(const juce::NamedValueSet& values);
    juce::String getDefaultExportName() const;
    juce::File getDefaultExportFile(const juce::String& profileName) const;
    void changeListenerCallback(juce::ChangeBroadcaster* source) override;
    void parameterChanged(const juce::String& parameterID, float newValue) override;
    void timerCallback() override;
    void valueTreePropertyChanged(juce::ValueTree& treeWhosePropertyHasChanged,
                                  const juce::Identifier& property) override;
    void valueTreeRedirected(juce::ValueTree& treeWhichHasBeenChanged) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ProfilerAudioProcessorEditor)
};
