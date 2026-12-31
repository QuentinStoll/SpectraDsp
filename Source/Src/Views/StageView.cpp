#include "Views/StageView.h"

#include "Fx/FxCatalog.h"
#include "Localisation.h"
#include "PluginProcessor.h"
#include "StandaloneAudio.h"
#include "Stylesheet.h"

namespace {
using Action = StageControl::Action;

void styleTitle(juce::Label& label, const juce::String& text) {
    label.setText(upperText(text), juce::dontSendNotification);
    label.setFont(ProfilerStyle::Fonts::micro());
    label.setColour(juce::Label::textColourId, ProfilerStyle::Colors::textMuted);
}

void styleList(juce::ListBox& list) {
    list.setColour(juce::ListBox::backgroundColourId, juce::Colour(0xff08080A));
    list.setColour(juce::ListBox::outlineColourId, ProfilerStyle::Colors::border);
    list.setOutlineThickness(1);
    list.setRowHeight(30);
}

juce::String sceneLabel(int index) {
    return tr("Scene") + " " + juce::String(index + 1);
}
}  // namespace

//==============================================================================
StageView::ScenePad::ScenePad(StageView& owner, int index)
    : _owner(owner),
      _index(index) {
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

void StageView::ScenePad::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds().toFloat().reduced(2.0f);
    const auto colour = ProfilerStyle::Colors::rigLooper;
    if (lit) {
        g.setColour(colour.withAlpha(0.22f));
        g.fillRoundedRectangle(bounds, 8.0f);
    }
    g.setColour(lit ? colour : stored ? colour.withAlpha(0.55f)
                                      : ProfilerStyle::Colors::border);
    g.drawRoundedRectangle(bounds, 8.0f, lit ? 2.5f : 1.2f);
    g.setFont(ProfilerStyle::Fonts::bold(juce::jmin(34.0f, bounds.getHeight() * 0.42f)));
    g.setColour(lit ? ProfilerStyle::Colors::text : stored ? ProfilerStyle::Colors::text.withAlpha(0.85f)
                                                           : ProfilerStyle::Colors::textMuted);
    g.drawText(juce::String(_index + 1), bounds.withTrimmedBottom(bounds.getHeight() * 0.25f), juce::Justification::centred);
    g.setFont(ProfilerStyle::Fonts::micro());
    g.setColour(ProfilerStyle::Colors::textMuted);
    g.drawText(upperText(stored ? tr("Scene") : tr("Empty")), bounds.removeFromBottom(bounds.getHeight() * 0.32f), juce::Justification::centred);
}

void StageView::ScenePad::mouseUp(const juce::MouseEvent& event) {
    if (event.mouseWasClicked()) {
        _owner.padPressed(_index);
    }
}

//==============================================================================
int StageView::SetlistModel::getNumRows() {
    return _owner.setlistNames().size();
}

void StageView::SetlistModel::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) {
    const auto names = _owner.setlistNames();
    if (row < 0 || row >= names.size()) {
        return;
    }
    const auto ids = _owner._processor.getPresetManager().getSetlist();
    const bool current = row < ids.size() && ids[row] == _owner._processor.getPresetManager().getCurrentId();
    if (selected) {
        g.fillAll(ProfilerStyle::Colors::border);
    }
    g.setColour(current ? ProfilerStyle::Colors::rigLooper : ProfilerStyle::Colors::textMuted);
    g.setFont(ProfilerStyle::Fonts::control());
    g.drawText(juce::String(row + 1), juce::Rectangle<int>(0, 0, 34, height), juce::Justification::centred);
    g.setColour(current ? ProfilerStyle::Colors::text : ProfilerStyle::Colors::text.withAlpha(0.8f));
    g.drawText(names[row], juce::Rectangle<int>(38, 0, width - 42, height), juce::Justification::centredLeft, true);
}

void StageView::SetlistModel::listBoxItemDoubleClicked(int row, const juce::MouseEvent&) {
    const auto ids = _owner._processor.getPresetManager().getSetlist();
    if (row >= 0 && row < ids.size() && _owner._processor.loadProgram(row)) {
        _owner.soundChanged();
    }
}

int StageView::MappingModel::getNumRows() {
    return (int)_owner._processor.getMidiMap().mappings().size();
}

void StageView::MappingModel::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) {
    const auto& mappings = _owner._processor.getMidiMap().mappings();
    if (row < 0 || row >= (int)mappings.size()) {
        return;
    }
    const auto& mapping = mappings[(size_t)row];
    if (selected) {
        g.fillAll(ProfilerStyle::Colors::border);
    }
    g.setFont(ProfilerStyle::Fonts::control());
    g.setColour(ProfilerStyle::Colors::rigLooper);
    const auto source = "CC " + juce::String(mapping.controller) + (mapping.channel > 0 ? "  ch " + juce::String(mapping.channel) : juce::String());
    g.drawText(source, juce::Rectangle<int>(8, 0, 92, height), juce::Justification::centredLeft);
    g.setColour(ProfilerStyle::Colors::text);
    auto text = _owner.describe(mapping);
    if (_owner._processor.getMidiMap().calibratingIndex() == row) {
        text << "  -  " << tr("move the pedal heel to toe");
    } else if (mapping.action == Action::Parameter && (mapping.inLow > 0 || mapping.inHigh < 127)) {
        text << "  (" << mapping.inLow << "-" << mapping.inHigh << ")";
    }
    g.drawText(text, juce::Rectangle<int>(104, 0, width - 110, height), juce::Justification::centredLeft, true);
}

//==============================================================================
StageView::StageView(ProfilerAudioProcessor& processor)
    : _processor(processor) {
    _presetName.setFont(ProfilerStyle::Fonts::bold(30.0f));
    _presetName.setColour(juce::Label::textColourId, ProfilerStyle::Colors::text);
    _presetName.setMinimumHorizontalScale(0.6f);
    addAndMakeVisible(_presetName);
    _sceneName.setFont(ProfilerStyle::Fonts::medium(15.0f));
    _sceneName.setColour(juce::Label::textColourId, ProfilerStyle::Colors::rigLooper);
    addAndMakeVisible(_sceneName);

    styleTitle(_scenesTitle, tr("Scenes"));
    styleTitle(_setlistTitle, tr("Setlist"));
    styleTitle(_midiTitle, tr("Foot controller (MIDI)"));
    styleTitle(_routingLabel, tr("Outputs"));
    for (auto* label : {&_scenesTitle, &_setlistTitle, &_midiTitle, &_routingLabel}) {
        addAndMakeVisible(*label);
    }
    _midiActivity.setFont(ProfilerStyle::Fonts::micro());
    _midiActivity.setColour(juce::Label::textColourId, ProfilerStyle::Colors::textMuted);
    _midiActivity.setJustificationType(juce::Justification::centredRight);
    addAndMakeVisible(_midiActivity);

    for (int index = 0; index < ProfilerAudioProcessor::kSceneCount; ++index) {
        _pads.push_back(std::make_unique<ScenePad>(*this, index));
        addAndMakeVisible(*_pads.back());
    }
    _storeButton.setButtonText(tr("Store"));
    _storeButton.setTooltip(tr("Then press a scene to save the current sound in it"));
    _storeButton.setClickingTogglesState(true);
    addAndMakeVisible(_storeButton);

    _tapButton.onClick = [this] {
        _processor.tapTempo();
        refresh();
    };
    addAndMakeVisible(_tapButton);

    _routing.addItem(tr("Stereo"), 1);
    _routing.addItem(tr("Mono + DI (left: sound, right: dry guitar)"), 2);
    _routing.addItem(tr("FX loop: send on output 2, return on input 2 (sound in mono on output 1)"), 3);
    _routing.addItem(tr("FX loop: send on outputs 3-4, return on input 2"), 4);
    _routing.onChange = [this] {
        const int routing = _routing.getSelectedId() - 1;
        _processor.setOutputRouting(routing);
        StandaloneAudio::applyBuses(_processor, _processor.layoutForRouting(routing));
    };
    addAndMakeVisible(_routing);

    _previousButton.setButtonText(tr("Previous"));
    _previousButton.onClick = [this] {
        if (_processor.stepSetlist(-1)) {
            soundChanged();
        }
    };
    _nextButton.setButtonText(tr("Next"));
    _nextButton.onClick = [this] {
        if (_processor.stepSetlist(1)) {
            soundChanged();
        }
    };
    _addButton.setButtonText(tr("Add current"));
    _addButton.onClick = [this] {
        auto& presets = _processor.getPresetManager();
        const auto id = presets.getCurrentId();
        if (id.isNotEmpty()) {
            auto ids = presets.getSetlist();
            ids.add(id);
            presets.setSetlist(ids);
            _processor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Added current preset to the setlist.");
            _setlist.updateContent();
            _setlist.selectRow(ids.size() - 1);
        }
    };
    _removeButton.setButtonText(tr("Remove"));
    _removeButton.onClick = [this] {
        auto& presets = _processor.getPresetManager();
        auto ids = presets.getSetlist();
        const int row = _setlist.getSelectedRow();
        if (row >= 0 && row < ids.size()) {
            ids.remove(row);
            presets.setSetlist(ids);
            _processor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Removed a preset from the setlist.");
            _setlist.updateContent();
        }
    };
    _upButton.setButtonText(tr("Up"));
    _upButton.onClick = [this] { moveSetlistEntry(-1); };
    _downButton.setButtonText(tr("Down"));
    _downButton.onClick = [this] { moveSetlistEntry(1); };
    for (auto* button : {&_previousButton, &_nextButton, &_addButton, &_removeButton, &_upButton, &_downButton}) {
        addAndMakeVisible(*button);
    }

    styleList(_setlist);
    _setlist.setModel(&_setlistModel);
    addAndMakeVisible(_setlist);
    styleList(_mappings);
    _mappings.setModel(&_mappingModel);
    addAndMakeVisible(_mappings);

    _targets.setTextWhenNothingSelected(tr("Choose what to control"));
    addAndMakeVisible(_targets);
    _learnButton.setButtonText(tr("Learn"));
    _learnButton.setTooltip(tr("Then move a pedal or press a switch on the controller"));
    _learnButton.onClick = [this] {
        auto& map = _processor.getMidiMap();
        if (map.isLearning()) {
            map.cancelLearn();
            _processor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "MIDI learn cancelled.");
        } else {
            const int index = _targets.getSelectedId() - 1;
            if (index >= 0 && index < (int)_targetList.size()) {
                map.armLearn(_targetList[(size_t)index].mapping);
                _processor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "MIDI learn started.");
            }
        }
        refresh();
    };
    _calibrateButton.setButtonText(tr("Calibrate"));
    _calibrateButton.setTooltip(tr("Select an expression pedal, press, move it heel to toe, press again"));
    _calibrateButton.onClick = [this] {
        auto& map = _processor.getMidiMap();
        if (map.calibratingIndex() >= 0) {
            map.stopCalibration();
            _processor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "MIDI calibration finished.");
            _processor.saveMidiMap();
        } else {
            map.startCalibration(_mappings.getSelectedRow());
            if (map.calibratingIndex() >= 0)
                _processor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "MIDI calibration started.");
        }
        _mappings.repaint();
        refresh();
    };
    _unmapButton.setButtonText(tr("Remove"));
    _unmapButton.onClick = [this] {
        _processor.getMidiMap().remove(_mappings.getSelectedRow());
        _processor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "MIDI mapping removed.");
        _processor.saveMidiMap();
        _mappings.updateContent();
        _mappings.repaint();
    };
    for (auto* button : {&_learnButton, &_calibrateButton, &_unmapButton}) {
        addAndMakeVisible(*button);
    }

    _processor.getStageBroadcaster().addChangeListener(this);
    _processor.getPresetManager().addChangeListener(this);
    rebuildTargets();
    refresh();
}

StageView::~StageView() {
    _processor.getStageBroadcaster().removeChangeListener(this);
    _processor.getPresetManager().removeChangeListener(this);
    _processor.getMidiMap().cancelLearn();
}

void StageView::visibilityChanged() {
    if (isVisible()) {
        rebuildTargets();
        refresh();
        startTimerHz(15);
    } else {
        _processor.getMidiMap().cancelLearn();
        stopTimer();
    }
}

void StageView::paint(juce::Graphics& g) {
    g.fillAll(juce::Colours::black);
}

void StageView::resized() {
    auto area = getLocalBounds().reduced(20, 14);
    auto header = area.removeFromTop(48);
    _tapButton.setBounds(header.removeFromRight(170).reduced(0, 6));
    header.removeFromRight(16);
    auto routing = header.removeFromRight(juce::jmin(300, header.getWidth() / 3));
    _routingLabel.setBounds(routing.removeFromTop(16));
    _routing.setBounds(routing.reduced(0, 2));
    header.removeFromRight(16);
    _sceneName.setBounds(header.removeFromRight(140));
    _presetName.setBounds(header);
    area.removeFromTop(10);

    // Scenes across the top, two rows of four big pads.
    auto scenes = area.removeFromTop(juce::jmax(150, area.getHeight() * 2 / 5));
    auto scenesHeader = scenes.removeFromTop(26);
    _storeButton.setBounds(scenesHeader.removeFromRight(130));
    _scenesTitle.setBounds(scenesHeader);
    scenes.removeFromTop(6);
    const int columns = 4;
    const int padW = scenes.getWidth() / columns;
    const int padH = scenes.getHeight() / 2;
    for (int index = 0; index < (int)_pads.size(); ++index) {
        _pads[(size_t)index]->setBounds(scenes.getX() + (index % columns) * padW, scenes.getY() + (index / columns) * padH, padW, padH);
    }
    area.removeFromTop(14);

    auto setlist = area.removeFromLeft(area.getWidth() / 2 - 10);
    area.removeFromLeft(20);
    _setlistTitle.setBounds(setlist.removeFromTop(20));
    auto steps = setlist.removeFromBottom(46);
    _previousButton.setBounds(steps.removeFromLeft(steps.getWidth() / 2 - 4));
    steps.removeFromLeft(8);
    _nextButton.setBounds(steps);
    setlist.removeFromBottom(8);
    auto edit = setlist.removeFromBottom(30);
    const int editW = edit.getWidth() / 4;
    _addButton.setBounds(edit.removeFromLeft(editW).reduced(2, 0));
    _removeButton.setBounds(edit.removeFromLeft(editW).reduced(2, 0));
    _upButton.setBounds(edit.removeFromLeft(editW).reduced(2, 0));
    _downButton.setBounds(edit.reduced(2, 0));
    setlist.removeFromBottom(6);
    _setlist.setBounds(setlist);

    auto midiHeader = area.removeFromTop(20);
    _midiActivity.setBounds(midiHeader.removeFromRight(midiHeader.getWidth() / 2));
    _midiTitle.setBounds(midiHeader);
    auto learn = area.removeFromBottom(30);
    _unmapButton.setBounds(learn.removeFromRight(90));
    learn.removeFromRight(6);
    _calibrateButton.setBounds(learn.removeFromRight(110));
    learn.removeFromRight(6);
    _learnButton.setBounds(learn.removeFromRight(110));
    learn.removeFromRight(6);
    _targets.setBounds(learn);
    area.removeFromBottom(6);
    _mappings.setBounds(area);
}

void StageView::padPressed(int index) {
    if (_storeButton.getToggleState()) {
        _processor.storeScene(index);
        _storeButton.setToggleState(false, juce::dontSendNotification);
    } else if (_processor.recallScene(index)) {
        soundChanged();
    } else {
        // An empty scene starts from the current sound.
        _processor.storeScene(index);
    }
    refresh();
}

void StageView::soundChanged() {
    refresh();
    if (onSoundChanged) {
        onSoundChanged();
    }
}

void StageView::changeListenerCallback(juce::ChangeBroadcaster*) {
    _setlist.updateContent();
    _setlist.repaint();
    rebuildTargets();
    refresh();
    if (onSoundChanged) {
        onSoundChanged();
    }
}

juce::StringArray StageView::setlistNames() const {
    juce::StringArray names;
    auto& presets = _processor.getPresetManager();
    for (const auto& id : presets.getSetlist()) {
        if (const auto* preset = presets.getPreset(presets.indexOfId(id))) {
            names.add(preset->name);
        }
    }
    return names;
}

void StageView::moveSetlistEntry(int delta) {
    auto& presets = _processor.getPresetManager();
    auto ids = presets.getSetlist();
    const int row = _setlist.getSelectedRow();
    const int to = row + delta;
    if (row < 0 || row >= ids.size() || to < 0 || to >= ids.size()) {
        return;
    }
    ids.move(row, to);
    presets.setSetlist(ids);
    _processor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Setlist entry moved.");
    _setlist.updateContent();
    _setlist.selectRow(to);
}

void StageView::rebuildTargets() {
    _targetList.clear();
    auto action = [this](const juce::String& label, Action kind, int scene = 0) {
        StageControl::Mapping mapping;
        mapping.action = kind;
        mapping.scene = scene;
        _targetList.push_back({label, mapping});
    };
    auto parameter = [this](const juce::String& label, const juce::String& id) {
        StageControl::Mapping mapping;
        mapping.parameterId = id;
        _targetList.push_back({label, mapping});
    };
    action(tr("Looper: record / play / overdub"), Action::LooperMain);
    action(tr("Looper: stop"), Action::LooperStop);
    action(tr("Looper: undo"), Action::LooperUndo);
    action(tr("Looper: clear"), Action::LooperClear);
    action(tr("Tap tempo"), Action::TapTempo);
    action(tr("Next preset"), Action::PresetNext);
    action(tr("Previous preset"), Action::PresetPrevious);
    for (int scene = 0; scene < ProfilerAudioProcessor::kSceneCount; ++scene) {
        action(sceneLabel(scene), Action::Scene, scene);
    }
    parameter(tr("Amp") + " · " + tr("Gain"), "gain");
    parameter(tr("Master volume"), "master");
    // The blocks of this preset, on/off and every knob.
    std::vector<SignalChain::Stage> stages;
    const auto layout = _processor.getChainLayout();
    for (int movable = 0; movable < SignalChain::movableSlotCount; ++movable) {
        stages.push_back(layout.atSlot(SignalChain::chainSlotForMovableIndex(movable)));
    }
    for (const auto& fork : _processor.getForkGraph().forks) {
        for (const auto stage : fork.laneB) {
            stages.push_back(stage);
        }
    }
    std::vector<SignalChain::Stage> seen;
    for (const auto stage : stages) {
        const auto* module = Fx::moduleFor(stage);
        if (module == nullptr || std::find(seen.begin(), seen.end(), stage) != seen.end()) {
            continue;
        }
        seen.push_back(stage);
        const auto name = trText(module->name);
        parameter(name + " · " + tr("On / off"), module->bypassId());
        for (int index = 1; index < module->paramCount; ++index) {
            const auto& spec = module->params[index];
            if (spec.type == Fx::ParamType::Float) {
                parameter(name + " · " + trText(spec.label), spec.id);
            }
        }
    }
    const int selected = _targets.getSelectedId();
    _targets.clear(juce::dontSendNotification);
    for (int index = 0; index < (int)_targetList.size(); ++index) {
        _targets.addItem(_targetList[(size_t)index].label, index + 1);
    }
    if (selected > 0 && selected <= (int)_targetList.size()) {
        _targets.setSelectedId(selected, juce::dontSendNotification);
    }
}

juce::String StageView::describe(const StageControl::Mapping& mapping) const {
    if (mapping.action == Action::Parameter) {
        for (const auto& target : _targetList) {
            if (target.mapping.action == Action::Parameter && target.mapping.parameterId == mapping.parameterId) {
                return target.label;
            }
        }
        if (auto* parameter = _processor._apvts.getParameter(mapping.parameterId)) {
            return parameter->getName(60);
        }
        return mapping.parameterId;
    }
    for (const auto& target : _targetList) {
        if (target.mapping.action == mapping.action && (mapping.action != Action::Scene || target.mapping.scene == mapping.scene)) {
            return target.label;
        }
    }
    return {};
}

void StageView::refresh() {
    auto& presets = _processor.getPresetManager();
    const auto* preset = presets.getPreset(presets.getCurrentIndex());
    _presetName.setText(preset != nullptr ? preset->name : tr("No preset"), juce::dontSendNotification);
    const int scene = _processor.currentScene();
    _sceneName.setText(scene >= 0 ? sceneLabel(scene) : juce::String(), juce::dontSendNotification);
    for (int index = 0; index < (int)_pads.size(); ++index) {
        auto& pad = *_pads[(size_t)index];
        const bool stored = _processor.isSceneStored(index);
        if (pad.lit != (index == scene) || pad.stored != stored) {
            pad.lit = index == scene;
            pad.stored = stored;
            pad.repaint();
        }
    }
    _tapButton.setButtonText(tr("Tap") + "  " + juce::String(juce::roundToInt(_processor.currentTempo())) + " " + tr("BPM"));
    _routing.setSelectedId(_processor.getOutputRouting() + 1, juce::dontSendNotification);
    auto& map = _processor.getMidiMap();
    _learnButton.setButtonText(map.isLearning() ? tr("Cancel") : tr("Learn"));
    _learnButton.setColour(juce::TextButton::buttonColourId, map.isLearning() ? juce::Colour(0xff7F1D1D) : juce::Colours::black);
    _calibrateButton.setButtonText(map.calibratingIndex() >= 0 ? tr("Done") : tr("Calibrate"));
    const int count = (int)map.mappings().size();
    if (count != _shownMappings) {
        _shownMappings = count;
        _mappings.updateContent();
        _mappings.repaint();
    }
}

void StageView::timerCallback() {
    auto& map = _processor.getMidiMap();
    if (map.finishLearn()) {
        _processor.saveMidiMap();
        _mappings.updateContent();
        _mappings.selectRow((int)map.mappings().size() - 1);
    }
    const int last = map.lastController();
    if (last >= 0) {
        _midiActivity.setText(tr("Last MIDI") + ":  CC " + juce::String((last >> 8) & 0xFF) + " = " + juce::String(last & 0xFF) + "  ch " +
                                  juce::String((last >> 16) & 0xFF),
                              juce::dontSendNotification);
    } else {
        _midiActivity.setText(tr("No MIDI received yet"), juce::dontSendNotification);
    }
    if (_shownScene != _processor.currentScene()) {
        _shownScene = _processor.currentScene();
    }
    refresh();
}
