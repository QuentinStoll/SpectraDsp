#include "Modules/FxEditPanel.h"

#include "Localisation.h"
#include "PluginProcessor.h"
#include "Stylesheet.h"

namespace {
// The tuner filling the whole window, for tuning on stage from a distance.
// Escape, a click or the close button returns to the studio.
class TunerStageView : public juce::Component {
   public:
    explicit TunerStageView(std::function<void()> close)
        : _close(std::move(close)) {
        addAndMakeVisible(display);
        _closeButton.setButtonText(tr("Close"));
        _closeButton.onClick = [this] {
            if (_close) {
                _close();
            }
        };
        addAndMakeVisible(_closeButton);
        setWantsKeyboardFocus(true);
    }

    void resized() override {
        auto area = getLocalBounds();
        display.setBounds(area.reduced(24));
        _closeButton.setBounds(area.removeFromTop(48).removeFromRight(120).reduced(12, 10));
    }

    void paint(juce::Graphics& g) override { g.fillAll(juce::Colours::black); }

    bool keyPressed(const juce::KeyPress& key) override {
        if (key == juce::KeyPress::escapeKey && _close) {
            _close();
            return true;
        }
        return false;
    }

    void mouseUp(const juce::MouseEvent&) override {
        if (_close) {
            _close();
        }
    }

    TunerDisplay display;

   private:
    std::function<void()> _close;
    juce::TextButton _closeButton;
};
}  // namespace

FxEditPanel::FxEditPanel(ProfilerAudioProcessor& processor)
    : _processor(processor) {
    _title.setFont(ProfilerStyle::Fonts::moduleTitle());
    _title.setColour(juce::Label::textColourId, ProfilerStyle::Colors::text);
    _title.setJustificationType(juce::Justification::centredLeft);
    _algorithm.setFont(ProfilerStyle::Fonts::regular(11.0f));
    _algorithm.setColour(juce::Label::textColourId, ProfilerStyle::Colors::caption);
    _algorithm.setJustificationType(juce::Justification::centredLeft);
    addAndMakeVisible(_title);
    addAndMakeVisible(_algorithm);
    _bypass.setButtonText(tr("Bypass"));
    _bypass.setClickingTogglesState(true);
    _bypass.setColour(juce::TextButton::buttonColourId, juce::Colours::black);
    _bypass.onClick = [this]() {
        if (!SignalChain::isMovableSlot(_chainSlot) && !SignalChain::isPathBSlot(_chainSlot)) {
            return;
        }
        _processor.setChainSlotBypassed(_chainSlot, _bypass.getToggleState());
    };
    addChildComponent(_bypass);
    addChildComponent(_tunerDisplay);
    addChildComponent(_visual);
    _fullScreen.setButtonText(tr("Full screen"));
    _fullScreen.setColour(juce::TextButton::buttonColourId, juce::Colours::black);
    _fullScreen.onClick = [this] { openStageView(); };
    addChildComponent(_fullScreen);

    _actions[0] = &_tap;
    _actions[1] = &_loopMain;
    _actions[2] = &_loopStop;
    _actions[3] = &_loopUndo;
    _actions[4] = &_loopClear;
    for (auto* button : _actions) {
        button->setColour(juce::TextButton::buttonColourId, juce::Colours::black);
        addChildComponent(*button);
    }
    _tap.onClick = [this] {
        _processor.tapTempo();
        refreshActions();
    };
    _loopMain.onClick = [this] { _processor.looperCommand(FxDsp::LooperCommand::RecordPlayDub); };
    _loopStop.setButtonText(tr("Stop"));
    _loopStop.onClick = [this] { _processor.looperCommand(FxDsp::LooperCommand::Stop); };
    _loopUndo.setButtonText(tr("Undo"));
    _loopUndo.onClick = [this] { _processor.looperCommand(FxDsp::LooperCommand::Undo); };
    _loopClear.setButtonText(tr("Clear"));
    _loopClear.onClick = [this] { _processor.looperCommand(FxDsp::LooperCommand::Clear); };
}

bool FxEditPanel::usesTempo(SignalChain::Stage stage) noexcept {
    return stage == SignalChain::Stage::DelayPingPong || stage == SignalChain::Stage::Tremolo || stage == SignalChain::Stage::Vibe ||
           stage == SignalChain::Stage::DelayAnalog || stage == SignalChain::Stage::Metronome;
}

void FxEditPanel::refreshActions() {
    _tap.setButtonText(tr("Tap") + "  " + juce::String(juce::roundToInt(_processor.currentTempo())) + " " + tr("BPM"));
    if (_stage != SignalChain::Stage::Looper) {
        return;
    }
    FxDsp::LooperSnapshot snapshot;
    _processor.readLooper(snapshot);
    using State = FxDsp::LooperState;
    const char* next = snapshot.state == State::Empty     ? "Record"
                       : snapshot.state == State::Playing ? "Overdub"
                                                          : "Play";
    _loopMain.setButtonText(tr(next));
    const bool recording = snapshot.state == State::Recording || snapshot.state == State::Overdubbing;
    _loopMain.setColour(juce::TextButton::buttonColourId, recording ? juce::Colour(0xff7F1D1D) : juce::Colours::black);
    _loopUndo.setEnabled(snapshot.canUndo);
    _loopStop.setEnabled(snapshot.state != State::Empty && snapshot.state != State::Stopped);
    _loopClear.setEnabled(snapshot.state != State::Empty);
    _visual.setLooper(snapshot);
}

FxEditPanel::~FxEditPanel() {
    closeStageView();
}

void FxEditPanel::openStageView() {
    auto* top = getTopLevelComponent();
    if (top == nullptr || _stageView != nullptr) {
        return;
    }
    auto view = std::make_unique<TunerStageView>([this] { closeStageView(); });
    view->setBounds(top->getLocalBounds());
    top->addAndMakeVisible(*view);
    view->toFront(true);
    view->grabKeyboardFocus();
    _stageView = std::move(view);
}

void FxEditPanel::closeStageView() {
    if (_stageView == nullptr) {
        return;
    }
    // Deferred: the view may be closing from inside its own click handler.
    auto* view = _stageView.release();
    juce::MessageManager::callAsync([view] { delete view; });
    if (view->getParentComponent() != nullptr) {
        view->getParentComponent()->removeChildComponent(view);
    }
}

void FxEditPanel::visibilityChanged() {
    if (isVisible() && (_stage == SignalChain::Stage::Tuner || FxVisualDisplay::hasVisual(_stage))) {
        startTimerHz(30);
    } else if (!isVisible()) {
        stopTimer();
    }
}

void FxEditPanel::refreshBypass() {
    if (!isVisible() || Fx::moduleFor(_stage) == nullptr) {
        return;
    }
    const bool bypassed = SignalChain::isMovableSlot(_chainSlot) || SignalChain::isPathBSlot(_chainSlot)
                              ? _processor.isChainSlotBypassed(_chainSlot)
                              : false;
    _bypass.setToggleState(bypassed, juce::dontSendNotification);
}

void FxEditPanel::setStage(SignalChain::Stage stage, int chainSlot) {
    _chainSlot = chainSlot;
    if (stage == _stage && _bypass.isVisible() && Fx::moduleFor(stage) != nullptr) {
        refreshBypass();
        return;
    }
    _stage = stage;
    rebuild();
    if ((stage == SignalChain::Stage::Tuner || FxVisualDisplay::hasVisual(stage)) && isVisible()) {
        startTimerHz(30);
    } else {
        stopTimer();
    }
}

void FxEditPanel::rebuild() {
    _knobs.clear();
    _choices.clear();
    _flags.clear();
    _order.clear();

    const auto* module = Fx::moduleFor(_stage);
    if (module == nullptr) {
        _title.setText({}, juce::dontSendNotification);
        _algorithm.setText({}, juce::dontSendNotification);
        _bypass.setVisible(false);
        _tunerDisplay.setVisible(false);
        _visual.setVisible(false);
        _fullScreen.setVisible(false);
        closeStageView();
        return;
    }

    _title.setText(upperText(trText(module->name)), juce::dontSendNotification);
    _algorithm.setText(trText(module->algorithm), juce::dontSendNotification);
    _bypass.setVisible(true);
    refreshBypass();
    const bool tuner = _stage == SignalChain::Stage::Tuner;
    _tunerDisplay.setVisible(tuner);
    const bool visual = FxVisualDisplay::hasVisual(_stage);
    _visual.setVisible(visual);
    if (visual) {
        auto& apvts = _processor._apvts;
        _visual.setStage(_stage, [&apvts](const char* id, float fallback) {
            auto* value = apvts.getRawParameterValue(id);
            return value != nullptr ? value->load(std::memory_order_relaxed) : fallback;
        });
    }
    _fullScreen.setVisible(tuner);
    if (!tuner) {
        closeStageView();
    }
    const bool looper = _stage == SignalChain::Stage::Looper;
    _tap.setVisible(usesTempo(_stage));
    for (int index = 1; index < 5; ++index) {
        _actions[index]->setVisible(looper);
    }
    refreshActions();

    for (int index = 1; index < module->paramCount; ++index) {
        const auto& spec = module->params[index];
        if (spec.type == Fx::ParamType::Float) {
            auto knob = std::make_unique<CustomKnob>(trText(spec.label), spec.minimum, spec.maximum, spec.defaultValue,
                                                     spec.suffix != nullptr ? spec.suffix : "", spec.step);
            auto attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
                _processor._apvts, spec.id, knob->getSlider());
            addAndMakeVisible(*knob);
            _order.push_back(knob.get());
            _knobs.push_back({std::move(knob), std::move(attachment)});
        } else if (spec.type == Fx::ParamType::Choice) {
            auto label = std::make_unique<juce::Label>();
            label->setText(upperText(trText(spec.label)), juce::dontSendNotification);
            label->setFont(ProfilerStyle::Fonts::micro());
            label->setColour(juce::Label::textColourId, ProfilerStyle::Colors::textMuted);
            label->setJustificationType(juce::Justification::centred);
            auto combo = std::make_unique<CustomComboBox>();
            juce::StringArray choices;
            choices.addTokens(spec.choices != nullptr ? spec.choices : "", "|", "");
            for (auto& choice : choices) {
                choice = trText(choice);
            }
            combo->addItemList(choices, 1);
            auto attachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
                _processor._apvts, spec.id, *combo);
            addAndMakeVisible(*label);
            addAndMakeVisible(*combo);
            _order.push_back(combo.get());
            _choices.push_back({std::move(label), std::move(combo), std::move(attachment)});
        } else {
            auto toggle = std::make_unique<CustomToggleButton>(trText(spec.label));
            auto attachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
                _processor._apvts, spec.id, *toggle);
            addAndMakeVisible(*toggle);
            _order.push_back(toggle.get());
            _flags.push_back({std::move(toggle), std::move(attachment)});
        }
    }
    if (usesTempo(_stage)) {
        // The shared tempo, next to the effect's own settings.
        auto knob = std::make_unique<CustomKnob>(trText("Tempo"), 40.0f, 300.0f, 120.0f, "BPM", 0.1f);
        auto attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(_processor._apvts, "tempo", knob->getSlider());
        addAndMakeVisible(*knob);
        _order.push_back(knob.get());
        _knobs.push_back({std::move(knob), std::move(attachment)});
    }
    resized();
}

void FxEditPanel::paint(juce::Graphics& g) {
    g.fillAll(juce::Colours::black);
}

void FxEditPanel::resized() {
    auto area = getLocalBounds().reduced(10, 6);
    auto header = area.removeFromTop(22);
    if (_bypass.isVisible()) {
        _bypass.setBounds(header.removeFromRight(78).withSizeKeepingCentre(78, 22));
        header.removeFromRight(8);
    }
    _title.setBounds(header);
    _algorithm.setBounds(area.removeFromTop(16));
    area.removeFromTop(4);

    if (_stage == SignalChain::Stage::Tuner) {
        // The readout takes the space; settings sit in a narrow column on the right.
        auto controls = area.removeFromRight(juce::jmin(220, area.getWidth() / 3));
        area.removeFromRight(8);
        _tunerDisplay.setBounds(area);
        _fullScreen.setBounds(controls.removeFromBottom(26));
        controls.removeFromBottom(6);
        // A knob needs two rows of a menu's height.
        auto isKnob = [this](juce::Component* control) {
            for (auto& knob : _knobs) {
                if (knob.knob.get() == control) {
                    return true;
                }
            }
            return false;
        };
        int units = 0;
        for (auto* control : _order) {
            units += isKnob(control) ? 2 : 1;
        }
        const int unitH = juce::jmax(24, controls.getHeight() / juce::jmax(1, units));
        for (auto* control : _order) {
            auto row = controls.removeFromTop(unitH * (isKnob(control) ? 2 : 1));
            control->setBounds(row);
            for (auto& choice : _choices) {
                if (choice.combo.get() == control) {
                    choice.label->setBounds(row.removeFromLeft(row.getWidth() / 2));
                    choice.combo->setBounds(row.withSizeKeepingCentre(row.getWidth(), juce::jmin(22, row.getHeight())));
                }
            }
        }
        return;
    }

    if (_loopMain.isVisible()) {
        // Footswitch-sized transport along the whole width, easy to hit on stage.
        auto strip = area.removeFromBottom(36);
        area.removeFromBottom(8);
        const int width = strip.getWidth() / 4;
        _loopMain.setBounds(strip.removeFromLeft(width).reduced(3, 0));
        _loopStop.setBounds(strip.removeFromLeft(width).reduced(3, 0));
        _loopUndo.setBounds(strip.removeFromLeft(width).reduced(3, 0));
        _loopClear.setBounds(strip.reduced(3, 0));
    }
    if (_visual.isVisible()) {
        // The effect's picture on the left, its controls on the right.
        _visual.setBounds(area.removeFromLeft(juce::jlimit(220, 520, area.getWidth() * 2 / 5)));
        area.removeFromLeft(10);
    }
    if (_tap.isVisible()) {
        _tap.setBounds(area.removeFromBottom(32).removeFromRight(juce::jmin(220, area.getWidth())));
        area.removeFromBottom(6);
    }
    if (_order.empty() || area.isEmpty()) {
        return;
    }
    const int columns = juce::jmin((int)_order.size(), area.getWidth() > 760 ? 8 : 6);
    const int rows = ((int)_order.size() + columns - 1) / columns;
    const int gap = 8;
    const int cellW = juce::jmax(48, (area.getWidth() - gap * (columns - 1)) / columns);
    const int cellH = juce::jmax(36, (area.getHeight() - gap * (rows - 1)) / rows);
    for (int index = 0; index < (int)_order.size(); ++index) {
        const int column = index % columns;
        const int row = index / columns;
        auto bounds = juce::Rectangle<int>(area.getX() + column * (cellW + gap),
                                           area.getY() + row * (cellH + gap),
                                           cellW,
                                           cellH);
        _order[(size_t)index]->setBounds(bounds);
        for (auto& choice : _choices) {
            if (choice.combo.get() == _order[(size_t)index]) {
                choice.label->setBounds(bounds.removeFromTop(14));
                bounds.removeFromTop(2);
                choice.combo->setBounds(bounds.withSizeKeepingCentre(juce::jmin(bounds.getWidth(), 120), 22));
            }
        }
    }
}

void FxEditPanel::timerCallback() {
    if (_stage != SignalChain::Stage::Tuner) {
        const auto* module = Fx::moduleFor(_stage);
        if (module == nullptr || !FxVisualDisplay::hasVisual(_stage)) {
            stopTimer();
            return;
        }
        float level = -80.0f;
        float reduction = 0.0f;
        _processor.readFxMeter(_stage, level, reduction);
        _visual.setMeter(level, reduction);
        _visual.setClock(juce::Time::getMillisecondCounterHiRes() * 0.001);
        if (_stage == SignalChain::Stage::Looper || (usesTempo(_stage) && ++_actionTick % 6 == 0)) {
            refreshActions();
        }
        const auto* enabled = _processor._apvts.getRawParameterValue(module->bypassId());
        const bool bypassed = _bypass.getToggleState() || enabled == nullptr || enabled->load() <= 0.5f;
        _visual.setBypassed(bypassed);
        _visual.repaint();
        return;
    }
    Fx::TunerSnapshot snapshot;
    if (_processor.readTuner(snapshot)) {
        _tuner = snapshot;
    }
    _tunerDisplay.setSnapshot(_tuner);
    if (auto* view = dynamic_cast<TunerStageView*>(_stageView.get())) {
        view->display.setSnapshot(_tuner);
    }
}
