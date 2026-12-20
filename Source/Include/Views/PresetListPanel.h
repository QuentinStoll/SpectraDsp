#pragma once

#include <JuceHeader.h>

#include <functional>
#include <memory>
#include <vector>

#include "Components/CustomTextEditor.h"
#include "MarketplaceClient.h"

class ProfilerAudioProcessor;

class PresetListPanel : public juce::Component,
                        private juce::ChangeListener {
   public:
    explicit PresetListPanel(ProfilerAudioProcessor& processor);
    ~PresetListPanel() override;

    std::function<void(const juce::String& warning)> onPresetLoaded;
    std::function<void(const juce::String& message, bool success)> onStatus;
    std::function<void()> onPresetsChanged;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;

   private:
    class Row;
    class SectionHeader;

    ProfilerAudioProcessor& _processor;
    juce::Label _title;
    juce::Label _countLabel;
    juce::Label _helpLabel;
    juce::Viewport _viewport;
    juce::Component _rowHost;
    std::vector<std::unique_ptr<Row>> _rows;
    std::vector<std::unique_ptr<SectionHeader>> _headers;
    std::unique_ptr<juce::FileChooser> _chooser;
    juce::ThreadPool _jobs{1};
    std::vector<Marketplace::SharedPreset> _shared;
    CustomTextEditor _renameEditor;
    juce::String _renamingId;
    juce::String _focusedId;
    bool _contextKeyDown = false;

    void rebuildRows();
    void layoutRows();
    Row* findRow(const juce::String& presetId) const;
    int focusedRowIndex() const;
    void setFocusedId(const juce::String& presetId);
    void moveFocus(int delta);

    void loadPreset(const juce::String& presetId);
    void showContextMenu(const juce::String& presetId, juce::Rectangle<int> screenTarget);
    void showEmptyAreaMenu(juce::Rectangle<int> screenTarget);
    void beginRename(const juce::String& presetId);
    void commitRename();
    void cancelRename(bool refocusList = true);
    void saveCurrentChainInto(const juce::String& presetId);
    void duplicatePreset(const juce::String& presetId);
    void resetPresetToEmpty(const juce::String& presetId);
    void saveCurrentChainAsNewPreset();
    void deletePreset(const juce::String& presetId);
    void exportPreset(const juce::String& presetId);
    void importPresetFile();
    void sharePreset(const juce::String& presetId);
    void browseSharedPresets();
    void showSharedPresets(juce::Rectangle<int> screenTarget);
    void takeSharedPreset(const Marketplace::SharedPreset& shared);
    void confirm(const juce::String& title,
                 const juce::String& message,
                 const juce::String& confirmLabel,
                 std::function<void()> onConfirmed);
    void report(const juce::String& message, bool success);
    void changeListenerCallback(juce::ChangeBroadcaster* source) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PresetListPanel)
};
