#pragma once

#include <JuceHeader.h>

#include <vector>

#include "Components/CustomComboBox.h"
#include "Components/CustomTextButton.h"
#include "StageControl.h"

class ProfilerAudioProcessor;

// The live page: big scene pads, the setlist, the tap tempo and the foot
// controller map, with targets large enough to hit on a dark stage.
class StageView : public juce::Component,
                  private juce::Timer,
                  private juce::ChangeListener {
   public:
    explicit StageView(ProfilerAudioProcessor& processor);
    ~StageView() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;

    // A scene, the setlist or a program change loaded something: the studio must redraw.
    std::function<void()> onSoundChanged;

   private:
    struct Target {
        juce::String label;
        StageControl::Mapping mapping;
    };

    class ScenePad : public juce::Component {
       public:
        ScenePad(StageView& owner, int index);
        void paint(juce::Graphics& g) override;
        void mouseUp(const juce::MouseEvent& event) override;
        bool lit = false;
        bool stored = false;

       private:
        StageView& _owner;
        int _index;
    };

    class SetlistModel : public juce::ListBoxModel {
       public:
        explicit SetlistModel(StageView& owner)
            : _owner(owner) {}
        int getNumRows() override;
        void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override;
        void listBoxItemDoubleClicked(int row, const juce::MouseEvent& event) override;

       private:
        StageView& _owner;
    };

    class MappingModel : public juce::ListBoxModel {
       public:
        explicit MappingModel(StageView& owner)
            : _owner(owner) {}
        int getNumRows() override;
        void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override;

       private:
        StageView& _owner;
    };

    void timerCallback() override;
    void changeListenerCallback(juce::ChangeBroadcaster* source) override;
    void padPressed(int index);
    void refresh();
    void rebuildTargets();
    juce::String describe(const StageControl::Mapping& mapping) const;
    juce::StringArray setlistNames() const;
    void moveSetlistEntry(int delta);
    void soundChanged();

    ProfilerAudioProcessor& _processor;
    juce::Label _presetName;
    juce::Label _sceneName;
    juce::Label _scenesTitle;
    juce::Label _setlistTitle;
    juce::Label _midiTitle;
    juce::Label _midiActivity;
    juce::Label _routingLabel;
    std::vector<std::unique_ptr<ScenePad>> _pads;
    CustomTextButton _storeButton{"Store"};
    CustomTextButton _tapButton{"Tap"};
    CustomTextButton _previousButton{"Previous"};
    CustomTextButton _nextButton{"Next"};
    CustomTextButton _addButton{"Add current"};
    CustomTextButton _removeButton{"Remove"};
    CustomTextButton _upButton{"Up"};
    CustomTextButton _downButton{"Down"};
    CustomComboBox _routing;
    SetlistModel _setlistModel{*this};
    juce::ListBox _setlist;
    MappingModel _mappingModel{*this};
    juce::ListBox _mappings;
    CustomComboBox _targets;
    CustomTextButton _learnButton{"Learn"};
    CustomTextButton _calibrateButton{"Calibrate"};
    CustomTextButton _unmapButton{"Remove"};
    std::vector<Target> _targetList;
    int _shownScene = -2;
    int _shownMappings = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(StageView)
};
