#include "Components/RouteMixPanel.h"

#include "Localisation.h"
#include "Stylesheet.h"

RouteMixPanel::RouteMixPanel(juce::AudioProcessorValueTreeState& state)
    : _state(state) {
    _title.setText(tr("Path mix"), juce::dontSendNotification);
    _bypassButton.setButtonText(tr("Bypass"));
    _clearBlockButton.setButtonText(tr("Clear block"));
    _clearAllButton.setButtonText(tr("Clear all"));
    _polarity.setButtonText(tr("Invert path B"));
    _title.setFont(juce::FontOptions(16.0f));
    _title.setColour(juce::Label::textColourId, ProfilerStyle::Colors::text);
    addAndMakeVisible(_title);

    _modeLabel.setText(tr("Split"), juce::dontSendNotification);
    _modeLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::textMuted);
    addAndMakeVisible(_modeLabel);
    _mode.addItemList({"Y", "A/B"}, 1);
    addAndMakeVisible(_mode);

    configureSlider(_route, tr("A/B route"));
    configureSlider(_aLevel, tr("A level"));
    configureSlider(_aPan, tr("A pan"));
    configureSlider(_bLevel, tr("B level"));
    configureSlider(_bPan, tr("B pan"));
    configureSlider(_merge, tr("Merge"));
    for (auto* slider : {&_route, &_aLevel, &_aPan, &_bLevel, &_bPan, &_merge}) {
        addAndMakeVisible(slider);
    }
    _polarity.setColour(juce::ToggleButton::textColourId, ProfilerStyle::Colors::text);
    _polarity.setColour(juce::ToggleButton::tickColourId, ProfilerStyle::Colors::accent);
    addAndMakeVisible(_polarity);

    for (auto* button : {&_bypassButton, &_clearBlockButton, &_clearAllButton}) {
        button->setColour(juce::TextButton::buttonColourId, juce::Colours::black);
        addAndMakeVisible(button);
    }
    _bypassButton.setClickingTogglesState(true);
    _bypassButton.onClick = [this]() {
        if (onBypassChanged) {
            onBypassChanged(_forkId, _bypassButton.getToggleState());
        }
    };
    _clearBlockButton.onClick = [this]() {
        if (onClearBlock) {
            onClearBlock(_forkId);
        }
    };
    _clearAllButton.onClick = [this]() {
        if (onClearAll) {
            onClearAll();
        }
    };

    _modeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(_state, "splitMode", _mode);
    _routeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(_state, "splitRoute", _route);
    _aLevelAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(_state, "routeALevel", _aLevel);
    _aPanAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(_state, "routeAPan", _aPan);
    _bLevelAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(_state, "routeBLevel", _bLevel);
    _bPanAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(_state, "routeBPan", _bPan);
    _polarityAttachment =
        std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(_state, "routeBPolarity", _polarity);
    _mergeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(_state, "routeLevel", _merge);
}

void RouteMixPanel::configureSlider(juce::Slider& slider, const juce::String& name) {
    slider.setSliderStyle(juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle(juce::Slider::TextBoxRight, false, 64, 18);
    slider.setColour(juce::Slider::textBoxTextColourId, ProfilerStyle::Colors::text);
    slider.setColour(juce::Slider::textBoxOutlineColourId, ProfilerStyle::Colors::border);
    slider.setColour(juce::Slider::thumbColourId, ProfilerStyle::Colors::accent);
    slider.setColour(juce::Slider::trackColourId, ProfilerStyle::Colors::border);
    slider.setTooltip(name);
    slider.setName(name);
}

void RouteMixPanel::setFork(int forkId, bool hasPathBBlocks, bool pathBBypassed) {
    _forkId = forkId;
    _bypassButton.setEnabled(hasPathBBlocks);
    _bypassButton.setToggleState(hasPathBBlocks && pathBBypassed, juce::dontSendNotification);
    _clearBlockButton.setEnabled(forkId >= 0);
}

void RouteMixPanel::paint(juce::Graphics& g) {
    g.fillAll(juce::Colours::black);
}

void RouteMixPanel::resized() {
    auto area = getLocalBounds().reduced(16, 12);
    auto header = area.removeFromTop(28);
    auto placeButton = [&header](juce::TextButton& button, int width) {
        button.setBounds(header.removeFromRight(width).withSizeKeepingCentre(width, 24));
        header.removeFromRight(8);
    };
    placeButton(_clearAllButton, 88);
    placeButton(_clearBlockButton, 104);
    placeButton(_bypassButton, 78);
    _title.setBounds(header.removeFromLeft(120));
    _modeLabel.setBounds(header.removeFromLeft(48));
    _mode.setBounds(header.removeFromLeft(90).reduced(0, 2));
    _polarity.setBounds(header.removeFromLeft(150));

    auto place = [&area](juce::Slider& slider) {
        slider.setBounds(area.removeFromTop(32).reduced(0, 3));
    };
    place(_route);
    place(_aLevel);
    place(_aPan);
    place(_bLevel);
    place(_bPan);
    place(_merge);
}
