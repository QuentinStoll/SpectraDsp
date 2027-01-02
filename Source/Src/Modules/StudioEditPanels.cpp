#include "Modules/StudioEditPanels.h"

#include <array>
#include <cmath>

#include "EqBandLayout.h"
#include "Localisation.h"
#include "PluginProcessor.h"
#include "Stylesheet.h"
#include "UiSettings.h"

namespace {
constexpr int kKnobWidth = 124;
constexpr int kKnobGap = 24;
constexpr int kKnobRowHeight = 112;
constexpr int kSideKnobWidth = 112;
constexpr const char* importWavId = "import-wav-ir";

void configurePanelTitle(juce::Label& label, const juce::String& text) {
    label.setText(upperText(text), juce::dontSendNotification);
    label.setFont(ProfilerStyle::Fonts::moduleTitle());
    label.setColour(juce::Label::textColourId, ProfilerStyle::Colors::text);
    label.setJustificationType(juce::Justification::centredLeft);
    label.setInterceptsMouseClicks(false, false);
}

void configureBypassLabel(juce::Label& label) {
    label.setText(upperText(label.getText()), juce::dontSendNotification);
    label.setFont(ProfilerStyle::Fonts::control());
    label.setColour(juce::Label::textColourId, juce::Colour(0xffffb020));
    label.setJustificationType(juce::Justification::centredRight);
    label.setInterceptsMouseClicks(false, false);
}

}  // namespace

namespace {
constexpr double kEqDisplaySampleRate = 48000.0;
constexpr float kEqHandleRadius = 3.4f;
constexpr float kEqHitRadius = 12.0f;

float eqParamValue(juce::AudioProcessorValueTreeState& apvts, const char* parameterId, float fallback) {
    if (const auto* value = apvts.getRawParameterValue(parameterId)) {
        return value->load();
    }

    return fallback;
}

void addBandMagnitude(juce::dsp::IIR::Coefficients<float>::Ptr coefficients,
                      const double* frequencies,
                      double* magnitudes,
                      int numPoints) {
    if (coefficients == nullptr) {
        return;
    }

    std::array<double, 256> band{};
    band.fill(1.0);
    coefficients->getMagnitudeForFrequencyArray(frequencies, band.data(), static_cast<size_t>(numPoints), kEqDisplaySampleRate);
    for (int i = 0; i < numPoints; ++i) {
        magnitudes[i] *= band[static_cast<size_t>(i)];
    }
}

juce::String formatHz(float hz) {
    if (hz >= 1000.0f) {
        return juce::String(hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz";
    }

    return juce::String(juce::roundToInt(hz)) + " Hz";
}
}  // namespace

EqResponseDisplay::EqResponseDisplay(juce::AudioProcessorValueTreeState& apvts)
    : _apvts(apvts) {
    listenToEqParams(true);
    setMouseCursor(juce::MouseCursor::PointingHandCursor);
}

EqResponseDisplay::~EqResponseDisplay() {
    endBandGesture();
    listenToEqParams(false);
}

void EqResponseDisplay::listenToEqParams(bool shouldListen) {
    auto apply = [this, shouldListen](const char* parameterId) {
        if (shouldListen) {
            _apvts.addParameterListener(parameterId, this);
        } else {
            _apvts.removeParameterListener(parameterId, this);
        }
    };

    for (const auto& band : EqBands::specs) {
        apply(band.gainId);
        apply(band.freqId);
    }
    apply("isEqEnabled");
}

void EqResponseDisplay::setBypassed(bool shouldBeBypassed) {
    if (_bypassed == shouldBeBypassed) {
        return;
    }

    _bypassed = shouldBeBypassed;
    invalidateEqCurve();
    repaint();
}

void EqResponseDisplay::parameterChanged(const juce::String&, float) {
    invalidateEqCurve();
    requestRepaint();
}

void EqResponseDisplay::requestRepaint() {
    if (juce::MessageManager::existsAndIsCurrentThread()) {
        _repaintPosted.store(false, std::memory_order_relaxed);
        repaint();
        return;
    }

    bool expected = false;
    if (!_repaintPosted.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        return;
    }

    juce::MessageManager::callAsync([safeThis = juce::Component::SafePointer<EqResponseDisplay>(this)]() {
        if (safeThis == nullptr) {
            return;
        }

        safeThis->_repaintPosted.store(false, std::memory_order_relaxed);
        safeThis->repaint();
    });
}

void EqResponseDisplay::invalidateEqCurve() {
    _curveValid = false;
}

void EqResponseDisplay::ensureEqCurve() const {
    if (_curveValid) {
        return;
    }

    _curveMagnitudes.fill(1.0);
    if (!_bypassed) {
        std::array<double, kCurvePoints> frequencies{};
        const auto logMin = std::log10(static_cast<double>(EqBands::minHz));
        const auto logMax = std::log10(static_cast<double>(EqBands::maxHz));
        for (int i = 0; i < kCurvePoints; ++i) {
            const auto t = static_cast<double>(i) / static_cast<double>(kCurvePoints - 1);
            frequencies[static_cast<size_t>(i)] = std::pow(10.0, logMin + t * (logMax - logMin));
        }

        for (int band = 0; band < EqBands::count; ++band) {
            const auto& spec = EqBands::specs[band];
            const auto freq = juce::jlimit(EqBands::minHz, static_cast<float>(kEqDisplaySampleRate * 0.45), bandFreq(band));
            const auto gain = juce::Decibels::decibelsToGain(bandGain(band));
            juce::dsp::IIR::Coefficients<float>::Ptr coefficients;
            switch (spec.type) {
                case EqBands::Type::LowShelf:
                    coefficients = juce::dsp::IIR::Coefficients<float>::makeLowShelf(
                        kEqDisplaySampleRate, freq, EqBands::shelfQ, gain);
                    break;
                case EqBands::Type::HighShelf:
                    coefficients = juce::dsp::IIR::Coefficients<float>::makeHighShelf(
                        kEqDisplaySampleRate, freq, EqBands::shelfQ, gain);
                    break;
                case EqBands::Type::Peak:
                default:
                    coefficients = juce::dsp::IIR::Coefficients<float>::makePeakFilter(
                        kEqDisplaySampleRate, freq, EqBands::peakQ, gain);
                    break;
            }
            addBandMagnitude(coefficients, frequencies.data(), _curveMagnitudes.data(), kCurvePoints);
        }
    }

    _curveValid = true;
}

float EqResponseDisplay::curveDbAt(float hz) const {
    ensureEqCurve();
    const auto clamped = juce::jlimit(EqBands::minHz, EqBands::maxHz, hz);
    const auto t = std::log10(clamped / EqBands::minHz) / std::log10(EqBands::maxHz / EqBands::minHz);
    const auto position = t * static_cast<float>(kCurvePoints - 1);
    const auto index = juce::jlimit(0, kCurvePoints - 2, static_cast<int>(std::floor(position)));
    const auto frac = position - static_cast<float>(index);
    const auto mag0 = static_cast<float>(_curveMagnitudes[static_cast<size_t>(index)]);
    const auto mag1 = static_cast<float>(_curveMagnitudes[static_cast<size_t>(index + 1)]);
    return juce::Decibels::gainToDecibels(mag0 + (mag1 - mag0) * frac, -EqBands::maxDb);
}

juce::Rectangle<float> EqResponseDisplay::plotArea() const {
    auto bounds = getLocalBounds().toFloat();
    constexpr float leftGutter = 28.0f;
    constexpr float bottomGutter = 16.0f;
    constexpr float rightPad = 10.0f;
    constexpr float topPad = 8.0f;
    return {bounds.getX() + leftGutter,
            bounds.getY() + topPad,
            bounds.getWidth() - leftGutter - rightPad,
            bounds.getHeight() - topPad - bottomGutter};
}

float EqResponseDisplay::xForHz(float hz) const {
    const auto plot = plotArea();
    const auto clamped = juce::jlimit(EqBands::minHz, EqBands::maxHz, hz);
    const auto t = std::log10(clamped / EqBands::minHz) / std::log10(EqBands::maxHz / EqBands::minHz);
    return plot.getX() + t * plot.getWidth();
}

float EqResponseDisplay::yForDb(float db) const {
    const auto plot = plotArea();
    const auto normalised = juce::jmap(juce::jlimit(EqBands::minDb, EqBands::maxDb, db),
                                       EqBands::minDb, EqBands::maxDb, 1.0f, 0.0f);
    return plot.getY() + normalised * plot.getHeight();
}

float EqResponseDisplay::hzFromX(float x) const {
    const auto plot = plotArea();
    const auto t = juce::jlimit(0.0f, 1.0f, (x - plot.getX()) / juce::jmax(1.0f, plot.getWidth()));
    return EqBands::minHz * std::pow(EqBands::maxHz / EqBands::minHz, t);
}

float EqResponseDisplay::dbFromY(float y) const {
    const auto plot = plotArea();
    const auto t = juce::jlimit(0.0f, 1.0f, (y - plot.getY()) / juce::jmax(1.0f, plot.getHeight()));
    return juce::jmap(t, 0.0f, 1.0f, EqBands::maxDb, EqBands::minDb);
}

float EqResponseDisplay::bandGain(int band) const {
    return eqParamValue(_apvts, EqBands::specs[band].gainId, EqBands::specs[band].defaultDb);
}

float EqResponseDisplay::bandFreq(int band) const {
    return eqParamValue(_apvts, EqBands::specs[band].freqId, EqBands::specs[band].defaultHz);
}

juce::Point<float> EqResponseDisplay::bandPoint(int band) const {
    const auto hz = bandFreq(band);
    return {xForHz(hz), yForDb(curveDbAt(hz))};
}

int EqResponseDisplay::findBandAt(juce::Point<float> pos) const {
    int best = -1;
    auto bestDistance = kEqHitRadius;
    for (int band = 0; band < EqBands::count; ++band) {
        const auto distance = pos.getDistanceFrom(bandPoint(band));
        if (distance <= bestDistance) {
            bestDistance = distance;
            best = band;
        }
    }
    return best;
}

void EqResponseDisplay::setRangedParam(const char* parameterId, float value) {
    auto* parameter = _apvts.getParameter(parameterId);
    if (parameter == nullptr) {
        return;
    }

    parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
}

void EqResponseDisplay::setBandFromPosition(int band, juce::Point<float> pos) {
    setRangedParam(EqBands::specs[band].freqId, hzFromX(pos.x));
    setRangedParam(EqBands::specs[band].gainId, dbFromY(pos.y));
}

void EqResponseDisplay::beginBandGesture(int band) {
    if (_gestureActive) {
        return;
    }

    if (auto* gain = _apvts.getParameter(EqBands::specs[band].gainId)) {
        gain->beginChangeGesture();
    }
    if (auto* freq = _apvts.getParameter(EqBands::specs[band].freqId)) {
        freq->beginChangeGesture();
    }
    _gestureActive = true;
}

void EqResponseDisplay::endBandGesture() {
    if (!_gestureActive || _dragBand < 0) {
        _gestureActive = false;
        _dragBand = -1;
        return;
    }

    if (auto* gain = _apvts.getParameter(EqBands::specs[_dragBand].gainId)) {
        gain->endChangeGesture();
    }
    if (auto* freq = _apvts.getParameter(EqBands::specs[_dragBand].freqId)) {
        freq->endChangeGesture();
    }
    _gestureActive = false;
    _dragBand = -1;
}

void EqResponseDisplay::resetBand(int band) {
    const auto& spec = EqBands::specs[band];
    if (auto* gain = _apvts.getParameter(spec.gainId)) {
        gain->setValueNotifyingHost(gain->getDefaultValue());
    }
    if (auto* freq = _apvts.getParameter(spec.freqId)) {
        freq->setValueNotifyingHost(freq->getDefaultValue());
    }
}

void EqResponseDisplay::updateHover(juce::Point<float> pos) {
    const auto hovered = findBandAt(pos);
    if (_hoverBand != hovered) {
        _hoverBand = hovered;
        setMouseCursor(hovered >= 0 ? juce::MouseCursor::DraggingHandCursor
                                    : juce::MouseCursor::PointingHandCursor);
        repaint();
    }
}

void EqResponseDisplay::mouseDown(const juce::MouseEvent& event) {
    _dragBand = findBandAt(event.position);
    if (_dragBand < 0) {
        return;
    }

    beginBandGesture(_dragBand);
    _hoverBand = _dragBand;
    setMouseCursor(juce::MouseCursor::DraggingHandCursor);
    repaint();
}

void EqResponseDisplay::mouseDrag(const juce::MouseEvent& event) {
    if (_dragBand < 0) {
        return;
    }

    auto pos = event.position;
    if (event.mods.isShiftDown()) {
        const auto current = bandPoint(_dragBand);
        pos = current + (pos - current) * 0.18f;
    }
    setBandFromPosition(_dragBand, pos);
}

void EqResponseDisplay::mouseUp(const juce::MouseEvent& event) {
    endBandGesture();
    updateHover(event.position);
}

void EqResponseDisplay::mouseMove(const juce::MouseEvent& event) {
    updateHover(event.position);
}

void EqResponseDisplay::mouseExit(const juce::MouseEvent&) {
    if (_dragBand >= 0) {
        return;
    }

    if (_hoverBand != -1) {
        _hoverBand = -1;
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        repaint();
    }
}

void EqResponseDisplay::mouseDoubleClick(const juce::MouseEvent& event) {
    const auto band = findBandAt(event.position);
    if (band >= 0) {
        resetBand(band);
    }
}

void EqResponseDisplay::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff08080A));
    g.fillRoundedRectangle(bounds, 5.0f);
    g.setColour(juce::Colour(0xff2A2A32));
    g.drawRoundedRectangle(bounds.reduced(0.5f), 5.0f, 1.0f);

    const auto plot = plotArea();
    if (plot.getWidth() < 12.0f || plot.getHeight() < 12.0f) {
        return;
    }

    g.setColour(juce::Colour(0xff16161C));
    const float dbLines[] = {18.0f, 12.0f, 6.0f, -6.0f, -12.0f, -18.0f};
    for (const auto db : dbLines) {
        g.drawHorizontalLine(juce::roundToInt(yForDb(db)), plot.getX(), plot.getRight());
    }

    const float markerHz[] = {50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f};
    for (const auto hz : markerHz) {
        g.drawVerticalLine(juce::roundToInt(xForHz(hz)), plot.getY(), plot.getBottom());
    }

    g.setColour(juce::Colour(0xff3A3A46));
    g.drawHorizontalLine(juce::roundToInt(yForDb(0.0f)), plot.getX(), plot.getRight());

    ensureEqCurve();

    juce::Path curve;
    juce::Path fill;
    fill.startNewSubPath(plot.getX(), yForDb(0.0f));
    for (int i = 0; i < kCurvePoints; ++i) {
        const auto t = static_cast<float>(i) / static_cast<float>(kCurvePoints - 1);
        const auto x = plot.getX() + t * plot.getWidth();
        const auto db = juce::Decibels::gainToDecibels(static_cast<float>(_curveMagnitudes[static_cast<size_t>(i)]), -EqBands::maxDb);
        const auto y = yForDb(db);
        if (i == 0) {
            curve.startNewSubPath(x, y);
        } else {
            curve.lineTo(x, y);
        }
        fill.lineTo(x, y);
    }
    fill.lineTo(plot.getRight(), yForDb(0.0f));
    fill.closeSubPath();

    {
        juce::Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(plot.toNearestInt());
        auto gradient = juce::ColourGradient(ProfilerStyle::Colors::rigEq.withAlpha(_bypassed ? 0.04f : 0.20f),
                                             plot.getCentreX(), plot.getY(),
                                             ProfilerStyle::Colors::rigEq.withAlpha(0.0f),
                                             plot.getCentreX(), plot.getBottom(),
                                             false);
        g.setGradientFill(gradient);
        g.fillPath(fill);
        g.setColour(ProfilerStyle::Colors::rigEq.withAlpha(_bypassed ? 0.32f : 0.96f));
        g.strokePath(curve, juce::PathStrokeType(_bypassed ? 1.0f : 1.4f,
                                                 juce::PathStrokeType::mitered,
                                                 juce::PathStrokeType::rounded));
    }

    const auto activeBand = _dragBand >= 0 ? _dragBand : _hoverBand;
    if (activeBand >= 0) {
        const auto markerX = xForHz(bandFreq(activeBand));
        g.setColour(ProfilerStyle::Colors::rigEq.withAlpha(0.28f));
        g.drawVerticalLine(juce::roundToInt(markerX), plot.getY(), plot.getBottom());
    }

    for (int band = 0; band < EqBands::count; ++band) {
        const auto centre = bandPoint(band);
        const auto selected = band == _dragBand || band == _hoverBand;
        const auto radius = selected ? kEqHandleRadius + 0.7f : kEqHandleRadius;
        auto handle = juce::Rectangle<float>(radius * 2.0f, radius * 2.0f).withCentre(centre);
        g.setColour(ProfilerStyle::Colors::rigEq.withAlpha(_bypassed ? 0.35f : (selected ? 1.0f : 0.95f)));
        g.fillEllipse(handle);
        g.setColour(juce::Colour(0xff08080A).withAlpha(0.55f));
        g.drawEllipse(handle, 0.9f);
    }

    g.setFont(ProfilerStyle::Fonts::micro());
    g.setColour(ProfilerStyle::Colors::caption.withAlpha(0.55f));
    const float dbLabels[] = {12.0f, 0.0f, -12.0f};
    for (const auto db : dbLabels) {
        auto label = juce::Rectangle<float>(bounds.getX() + 2.0f, yForDb(db) - 6.0f, 24.0f, 12.0f);
        g.drawText(db == 0.0f ? "0" : juce::String(static_cast<int>(db)),
                   label, juce::Justification::centredRight, false);
    }

    const struct {
        float hz;
        const char* text;
    } freqLabels[] = {{100.0f, "100"}, {1000.0f, "1k"}, {10000.0f, "10k"}};
    for (const auto& freq : freqLabels) {
        g.drawText(freq.text,
                   juce::Rectangle<float>(xForHz(freq.hz) - 16.0f, plot.getBottom() + 1.0f, 32.0f, 14.0f),
                   juce::Justification::centred, false);
    }

    if (activeBand >= 0) {
        const auto hz = bandFreq(activeBand);
        const auto db = bandGain(activeBand);
        const auto readout = formatHz(hz) + "  " + juce::String(db, 1) + " dB";
        g.setColour(ProfilerStyle::Colors::text.withAlpha(0.82f));
        g.drawText(readout,
                   juce::Rectangle<float>(plot.getX(), plot.getY() + 2.0f, plot.getWidth() - 4.0f, 14.0f),
                   juce::Justification::centredRight, false);
    }
}

InputGatePanel::InputGatePanel(juce::AudioProcessorValueTreeState& apvts)
    : _apvts(apvts) {
    configurePanelTitle(_title, tr("Input"));
    _summary.setFont(ProfilerStyle::Fonts::regular(12.0f));
    _summary.setColour(juce::Label::textColourId, ProfilerStyle::Colors::caption);
    _summary.setJustificationType(juce::Justification::centredLeft);
    _summary.setInterceptsMouseClicks(false, false);
    _bypass.setClickingTogglesState(true);
    _bypass.setColour(juce::TextButton::buttonColourId, juce::Colours::black);

    addAndMakeVisible(_title);
    addAndMakeVisible(_summary);
    addAndMakeVisible(_bypass);
    addAndMakeVisible(_inputTrimKnob);
    addAndMakeVisible(_noiseGateKnob);
    addAndMakeVisible(_noiseDecayKnob);
    addAndMakeVisible(_noiseDepthKnob);
    _inputAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(apvts, "input", _inputTrimKnob.getSlider());
    _noiseAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(apvts, "noise", _noiseGateKnob.getSlider());
    _decayAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(apvts, "noiseDecay", _noiseDecayKnob.getSlider());
    _depthAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(apvts, "noiseDepth", _noiseDepthKnob.getSlider());

    // The stored value is the distance above -60 dBFS; show the threshold itself, as a Helix does.
    auto& threshold = _noiseGateKnob.getSlider();
    threshold.textFromValueFunction = [](double value) {
        return value <= 0.0 ? tr("Off") : juce::String(value - 60.0, 1) + " dB";
    };
    threshold.valueFromTextFunction = [](const juce::String& text) {
        const auto parsed = text.getDoubleValue();
        return text.containsIgnoreCase("off") || text.containsIgnoreCase(tr("Off")) ? 0.0 : (parsed < 0.0 ? parsed + 60.0 : parsed);
    };
    _noiseDecayKnob.getSlider().setNumDecimalPlacesToDisplay(0);
    threshold.updateText();

    _bypass.onClick = [this]() {
        if (auto* parameter = _apvts.getParameter("isGateEnabled")) {
            parameter->beginChangeGesture();
            parameter->setValueNotifyingHost(_bypass.getToggleState() ? 0.0f : 1.0f);
            parameter->endChangeGesture();
        }
        refreshBypassState();
    };
    refreshBypassState();
}

void InputGatePanel::refreshBypassState() {
    const auto* enabledValue = _apvts.getRawParameterValue("isGateEnabled");
    const auto enabled = enabledValue == nullptr || enabledValue->load() > 0.5f;
    _bypass.setToggleState(!enabled, juce::dontSendNotification);
    _inputTrimKnob.setEnabled(true);
    _noiseGateKnob.setEnabled(enabled);
    _noiseDecayKnob.setEnabled(enabled);
    _noiseDepthKnob.setEnabled(enabled);
}

void InputGatePanel::paint(juce::Graphics&) {}

void InputGatePanel::resized() {
    auto area = getLocalBounds().reduced(10, 6);
    auto header = area.removeFromTop(22);
    _bypass.setBounds(header.removeFromRight(78).withSizeKeepingCentre(78, 22));
    header.removeFromRight(8);
    _title.setBounds(header.removeFromLeft(140));
    _summary.setBounds(header);

    constexpr int knobWidth = kKnobWidth;
    constexpr int gap = kKnobGap;
    auto row = juce::Rectangle<int>(knobWidth * 4 + gap * 3, juce::jmin(kKnobRowHeight, area.getHeight())).withCentre(area.getCentre());
    _inputTrimKnob.setBounds(row.removeFromLeft(knobWidth));
    row.removeFromLeft(gap);
    _noiseGateKnob.setBounds(row.removeFromLeft(knobWidth));
    row.removeFromLeft(gap);
    _noiseDecayKnob.setBounds(row.removeFromLeft(knobWidth));
    row.removeFromLeft(gap);
    _noiseDepthKnob.setBounds(row);
}

AmpProfilerPanel::AmpProfilerPanel(ProfilerAudioProcessor& processor)
    : _processor(processor) {
    configurePanelTitle(_title, tr("Amp"));
    configureBypassLabel(_bypassLabel);
    _ampEnabled.setLabelVisible(false);
    addAndMakeVisible(_title);
    addAndMakeVisible(_bypassLabel);
    addAndMakeVisible(_ampEnabled);
    addAndMakeVisible(_library);
    addAndMakeVisible(_outputKnob);
    addAndMakeVisible(_levelMatch);
    addAndMakeVisible(_networkSize);
    _networkSize.setTooltip(tr("Heavy plays the 8-channel network. Light plays the smaller one."));
    _networkSize.onClick = [this]() {
        const auto next = _processor.getNeuralQuality() == SpectraAmp::Quality::Full ? SpectraAmp::Quality::Light
                                                                                     : SpectraAmp::Quality::Full;
        UiSettings::saveNeuralQualitySetting(static_cast<int>(next));
        _processor.setNeuralQuality(next);
        refreshNetworkSize();
    };
    _levelMatch.setClickingTogglesState(true);
    _levelMatch.setTooltip(tr("Plays every amp at the same level (NAM's -18 dB normalization). Off keeps the raw model level."));
    _levelMatchAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor._apvts, "ampLevelMatch", _levelMatch);
    _processor.getProfileCatalog().addChangeListener(this);
    _library.onSoundChosen = [this](const juce::String& id) { loadProfile(id); };
    _library.onExtraChosen = [this](const juce::String& id) { loadProfile(id); };
    _library.onDownloadRequested = [this](std::vector<juce::String> ids, const juce::String& thenLoad) {
        if (onDownloadRequested) {
            onDownloadRequested(std::move(ids), thenLoad);
        }
    };

    _ampEnabledAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor._apvts, "isAmpEnabled", _ampEnabled);
    _outputAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor._apvts, "gain", _outputKnob.getSlider());

    _ampEnabled.onClick = [this]() {
        refreshAssets();
        if (onAssetsChanged) {
            onAssetsChanged();
        }
    };

    showProfiles();
    refreshAssets();
}

AmpProfilerPanel::~AmpProfilerPanel() {
    _processor.getProfileCatalog().removeChangeListener(this);
}

void AmpProfilerPanel::showProfiles() {
    _library.setContent(_processor.getProfileCatalog().entries(ProfileCatalog::Kind::Amp),
                        _processor.getActiveAmpProfileId(), {});
}

void AmpProfilerPanel::loadProfile(const juce::String& id) {
    juce::String error;
    if (_processor.loadCatalogProfile(ProfileCatalog::Kind::Amp, id, &error)) {
        if (onStatusMessage) {
            onStatusMessage(tr("Amp profile loaded"), true);
        }
    } else if (onProfileUnavailable) {
        onProfileUnavailable(id);
    } else if (onStatusMessage) {
        onStatusMessage(error, false);
    }
    refreshAssets();
    if (onAssetsChanged) {
        onAssetsChanged();
    }
}

void AmpProfilerPanel::changeListenerCallback(juce::ChangeBroadcaster* source) {
    if (source == &_processor.getProfileCatalog()) {
        refreshAssets();
    }
}

void AmpProfilerPanel::refreshAssets() {
    const int ordinal = _processor.blockOrdinal(SignalChain::Stage::Amp);
    _title.setText(ordinal > 0 ? tr("Amp") + " " + juce::String(ordinal) : tr("Amp"), juce::dontSendNotification);
    showProfiles();
    const auto loaded = _processor.isAmpModelLoaded();
    const auto enabled = _ampEnabled.getToggleState();
    _ampEnabled.setVisible(loaded);
    _outputKnob.setEnabled(loaded && enabled);
    _levelMatch.setEnabled(loaded && enabled);
    refreshNetworkSize();
    const auto* entry = _processor.getProfileCatalog().find(_processor.getActiveAmpProfileId(), ProfileCatalog::Kind::Amp);
    if (loaded && entry != nullptr) {
        _bypassLabel.setText(enabled ? entry->title : tr("BYPASSED"), juce::dontSendNotification);
    } else {
        _bypassLabel.setText(loaded ? tr("BYPASSED") : tr("NO MODEL LOADED"), juce::dontSendNotification);
    }
    _bypassLabel.setVisible(!loaded || !enabled || entry != nullptr);
    const auto note = _processor.ampFidelityNote();
    _bypassLabel.setTooltip(note);
    _title.setTooltip(note);
    resized();
}

void AmpProfilerPanel::paint(juce::Graphics&) {}

void AmpProfilerPanel::resized() {
    auto area = getLocalBounds().reduced(10, 6);
    auto header = area.removeFromTop(22);
    _ampEnabled.setBounds(header.removeFromRight(48).withSizeKeepingCentre(48, 20));
    header.removeFromRight(8);
    _bypassLabel.setBounds(header.removeFromRight(160));
    header.removeFromRight(8);
    _title.setBounds(header);
    area.removeFromTop(6);

    auto side = area.removeFromRight(kSideKnobWidth);
    area.removeFromRight(8);
    _library.setBounds(area);
    auto matchArea = side.removeFromBottom(juce::jmin(24, side.getHeight() / 5));
    _levelMatch.setBounds(matchArea.withSizeKeepingCentre(juce::jmin(side.getWidth(), 100), matchArea.getHeight()));
    side.removeFromBottom(4);
    auto netArea = side.removeFromBottom(juce::jmin(24, side.getHeight() / 4));
    _networkSize.setBounds(netArea.withSizeKeepingCentre(juce::jmin(side.getWidth(), 100), netArea.getHeight()));
    _outputKnob.setBounds(side.withSizeKeepingCentre(side.getWidth(), juce::jmin(kKnobRowHeight, side.getHeight())));
}

void AmpProfilerPanel::refreshNetworkSize() {
    const auto quality = _processor.getNeuralQuality();
    const auto heavy = quality == SpectraAmp::Quality::Full;
    _networkSize.setToggleState(heavy, juce::dontSendNotification);
    _networkSize.setButtonText(quality == SpectraAmp::Quality::Light ? tr("Light")
                               : heavy                               ? tr("Heavy")
                                                                     : tr("Auto"));
}

CabinetIrPanel::CabinetIrPanel(ProfilerAudioProcessor& processor)
    : _processor(processor) {
    configurePanelTitle(_title, tr("Cab"));
    configureBypassLabel(_bypassLabel);
    _cabEnabled.setLabelVisible(false);
    addAndMakeVisible(_title);
    addAndMakeVisible(_bypassLabel);
    addAndMakeVisible(_cabEnabled);
    addAndMakeVisible(_library);
    addAndMakeVisible(_lowCutKnob);
    _processor.getProfileCatalog().addChangeListener(this);
    _library.onSoundChosen = [this](const juce::String& id) { loadProfile(id); };
    _library.onExtraChosen = [this](const juce::String& id) { loadProfile(id); };
    _library.onDownloadRequested = [this](std::vector<juce::String> ids, const juce::String& thenLoad) {
        if (onDownloadRequested) {
            onDownloadRequested(std::move(ids), thenLoad);
        }
    };

    _cabEnabledAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor._apvts, "isCabEnabled", _cabEnabled);
    _lowCutAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor._apvts, "cabLowCut", _lowCutKnob.getSlider());

    _cabEnabled.onClick = [this]() {
        refreshAssets();
        if (onAssetsChanged) {
            onAssetsChanged();
        }
    };

    showProfiles();
    refreshAssets();
}

CabinetIrPanel::~CabinetIrPanel() {
    _processor.getProfileCatalog().removeChangeListener(this);
}

void CabinetIrPanel::showProfiles() {
    const auto activeId = _processor.getActiveIrProfileId();
    _library.setContent(_processor.getProfileCatalog().entries(ProfileCatalog::Kind::Ir), activeId,
                        {{importWavId, tr("Import WAV IR"), "wav, aiff, flac", _processor.isIRLoaded() && activeId.isEmpty()}});
}

void CabinetIrPanel::loadProfile(const juce::String& id) {
    if (id == importWavId) {
        importWavIr();
        return;
    }

    juce::String error;
    if (_processor.loadCatalogProfile(ProfileCatalog::Kind::Ir, id, &error)) {
        if (onStatusMessage) {
            onStatusMessage(tr("IR profile loaded"), true);
        }
    } else if (onProfileUnavailable) {
        onProfileUnavailable(id);
    } else if (onStatusMessage) {
        onStatusMessage(error, false);
    }
    refreshAssets();
    if (onAssetsChanged) {
        onAssetsChanged();
    }
}

void CabinetIrPanel::importWavIr() {
    _irChooser = std::make_unique<juce::FileChooser>(tr("Select an IR file"), juce::File{}, "*.wav;*.aiff;*.aif;*.flac");
    const juce::Component::SafePointer<CabinetIrPanel> safeThis(this);
    _irChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                            [safeThis](const juce::FileChooser& chooser) {
                                if (safeThis == nullptr) {
                                    return;
                                }
                                const auto file = chooser.getResult();
                                if (file != juce::File{}) {
                                    const auto loaded = safeThis->_processor.loadIRFile(file);
                                    if (safeThis->onStatusMessage) {
                                        const auto message = loaded                 ? tr("IR loaded")
                                                             : !file.existsAsFile() ? tr("File missing: {0}. Select it again.", {file.getFileName()})
                                                                                    : tr("Could not load the IR. Choose a valid WAV, AIFF or FLAC file.");
                                        safeThis->onStatusMessage(message, loaded);
                                    }
                                    if (loaded) {
                                        safeThis->refreshAssets();
                                        if (safeThis->onAssetsChanged) {
                                            safeThis->onAssetsChanged();
                                        }
                                    }
                                }
                                safeThis->_irChooser.reset();
                            });
}

void CabinetIrPanel::changeListenerCallback(juce::ChangeBroadcaster* source) {
    if (source == &_processor.getProfileCatalog()) {
        refreshAssets();
    }
}

void CabinetIrPanel::refreshAssets() {
    const int ordinal = _processor.blockOrdinal(SignalChain::Stage::Cab);
    _title.setText(ordinal > 0 ? tr("Cabinet") + " " + juce::String(ordinal) : tr("Cabinet / IR"), juce::dontSendNotification);
    showProfiles();
    const auto loaded = _processor.isIRLoaded();
    const auto enabled = _cabEnabled.getToggleState();
    _cabEnabled.setVisible(loaded);
    _lowCutKnob.setEnabled(loaded && enabled);
    const auto* entry = _processor.getProfileCatalog().find(_processor.getActiveIrProfileId(), ProfileCatalog::Kind::Ir);
    if (loaded && entry != nullptr) {
        _bypassLabel.setText(enabled ? entry->title : tr("BYPASSED"), juce::dontSendNotification);
    } else if (loaded && _processor.getActiveIrProfileId().isEmpty()) {
        _bypassLabel.setText(enabled ? tr("IMPORT WAV IR") : tr("BYPASSED"), juce::dontSendNotification);
    } else {
        _bypassLabel.setText(loaded ? tr("BYPASSED") : tr("NO IR LOADED"), juce::dontSendNotification);
    }
    _bypassLabel.setVisible(!loaded || !enabled || entry != nullptr || _processor.getActiveIrProfileId().isEmpty());
    resized();
}

void CabinetIrPanel::paint(juce::Graphics&) {}

void CabinetIrPanel::resized() {
    auto area = getLocalBounds().reduced(10, 6);
    auto header = area.removeFromTop(22);
    _cabEnabled.setBounds(header.removeFromRight(48).withSizeKeepingCentre(48, 20));
    header.removeFromRight(8);
    _bypassLabel.setBounds(header.removeFromRight(160));
    header.removeFromRight(8);
    _title.setBounds(header);
    area.removeFromTop(6);

    auto side = area.removeFromRight(kSideKnobWidth);
    area.removeFromRight(8);
    _library.setBounds(area);
    _lowCutKnob.setBounds(side.withSizeKeepingCentre(side.getWidth(), juce::jmin(kKnobRowHeight, side.getHeight())));
}

EqPostFxPanel::EqPostFxPanel(juce::AudioProcessorValueTreeState& apvts)
    : _eqDisplay(apvts),
      _eqModule(apvts) {
    configurePanelTitle(_title, tr("Eq"));
    configureBypassLabel(_bypassLabel);
    _eqEnabled.setLabelVisible(false);
    addAndMakeVisible(_title);
    addAndMakeVisible(_bypassLabel);
    addAndMakeVisible(_eqEnabled);
    addAndMakeVisible(_eqDisplay);
    addAndMakeVisible(_eqModule);
    _eqAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(apvts, "isEqEnabled", _eqEnabled);

    _eqEnabled.onClick = [this]() {
        refreshBypassState();
    };
    refreshBypassState();
}

void EqPostFxPanel::refreshBypassState() {
    const auto enabled = _eqEnabled.getToggleState();
    _eqModule.setEnabled(enabled);
    _eqDisplay.setBypassed(!enabled);
    _bypassLabel.setVisible(!enabled);
    resized();
    repaint();
}

void EqPostFxPanel::paint(juce::Graphics&) {}

void EqPostFxPanel::resized() {
    auto area = getLocalBounds().reduced(10, 6);
    auto header = area.removeFromTop(22);
    _eqEnabled.setBounds(header.removeFromRight(48).withSizeKeepingCentre(48, 20));
    header.removeFromRight(8);
    _bypassLabel.setBounds(header.removeFromRight(80));
    header.removeFromRight(8);
    _title.setBounds(header);
    area.removeFromTop(6);

    const auto graphHeight = juce::jlimit(72, 108, area.getHeight() - 72);
    _eqDisplay.setBounds(area.removeFromTop(graphHeight));
    area.removeFromTop(8);
    _eqModule.setBounds(area);
}

PedalDrivePanel::PedalDrivePanel(ProfilerAudioProcessor& processor)
    : _processor(processor) {
    configurePanelTitle(_title, tr("Pedal"));
    configureBypassLabel(_bypassLabel);
    _enabled.setLabelVisible(false);

    for (int model = 0; model < PedalDrive::kModelCount; ++model) {
        _model.addItem(trText(PedalDrive::info(model).name), model + 1);
    }
    _character.setFont(ProfilerStyle::Fonts::regular(11.0f));
    _character.setColour(juce::Label::textColourId, ProfilerStyle::Colors::caption);
    _character.setJustificationType(juce::Justification::centredLeft);
    _character.setMinimumHorizontalScale(0.8f);
    addAndMakeVisible(_character);
    addAndMakeVisible(_response);
    addAndMakeVisible(_title);
    addAndMakeVisible(_bypassLabel);
    addAndMakeVisible(_library);
    addAndMakeVisible(_networkSize);
    _networkSize.setTooltip(tr("Heavy plays the 8-channel network. Light plays the smaller one."));
    _networkSize.onClick = [this]() {
        const auto next = _processor.getNeuralQuality() == SpectraAmp::Quality::Full ? SpectraAmp::Quality::Light
                                                                                     : SpectraAmp::Quality::Full;
        UiSettings::saveNeuralQualitySetting(static_cast<int>(next));
        _processor.setNeuralQuality(next);
        refreshNetworkSize();
    };
    addAndMakeVisible(_model);
    addAndMakeVisible(_enabled);
    addAndMakeVisible(_driveKnob);
    addAndMakeVisible(_toneKnob);
    addAndMakeVisible(_levelKnob);

    _processor.getProfileCatalog().addChangeListener(this);
    _library.onSoundChosen = [this](const juce::String& id) { loadProfile(id); };
    _library.onExtraChosen = [this](const juce::String& id) { loadProfile(id); };
    _library.onDownloadRequested = [this](std::vector<juce::String> ids, const juce::String& thenLoad) {
        if (onDownloadRequested) {
            onDownloadRequested(std::move(ids), thenLoad);
        }
    };

    _enabledAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor._apvts, "isPedalEnabled", _enabled);
    _modelAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment>(
        processor._apvts, "pedalModel", _model);
    _driveAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor._apvts, "pedalDrive", _driveKnob.getSlider());
    _toneAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor._apvts, "pedalTone", _toneKnob.getSlider());
    _levelAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor._apvts, "pedalLevel", _levelKnob.getSlider());

    _enabled.onClick = [this]() {
        refreshBypassState();
        if (onAssetsChanged) {
            onAssetsChanged();
        }
    };
    showProfiles();
    refreshBypassState();
    refreshCircuit();
    startTimerHz(15);
}

// The circuit's name, what its second knob does, and its curves follow the model.
void PedalDrivePanel::refreshCircuit() {
    auto* modelParam = _processor._apvts.getRawParameterValue("pedalModel");
    auto* driveParam = _processor._apvts.getRawParameterValue("pedalDrive");
    auto* toneParam = _processor._apvts.getRawParameterValue("pedalTone");
    if (modelParam == nullptr || driveParam == nullptr || toneParam == nullptr) {
        return;
    }
    const int model = juce::jlimit(0, PedalDrive::kModelCount - 1, (int)std::lround(modelParam->load()));
    if (model != _shownModel) {
        _shownModel = model;
        const auto& info = PedalDrive::info(model);
        _toneKnob.setLabelText(trText(info.toneLabel));
        _character.setText(trText(info.character), juce::dontSendNotification);
        _toneKnob.repaint();
    }
    const bool bypassed = !_enabled.getToggleState();
    _response.setSettings(model, driveParam->load(), toneParam->load(), bypassed);
}

void PedalDrivePanel::timerCallback() {
    if (isShowing()) {
        refreshCircuit();
    }
}

PedalDrivePanel::~PedalDrivePanel() {
    stopTimer();
    _processor.getProfileCatalog().removeChangeListener(this);
}

void PedalDrivePanel::showProfiles() {
    const auto cloneLoaded = _processor.isPedalModelLoaded();
    _library.setContent(_processor.getProfileCatalog().entries(ProfileCatalog::Kind::Pedal),
                        cloneLoaded ? _processor.getActivePedalProfileId() : juce::String{},
                        {{circuitId, tr("Circuit"), tr("Ten circuit pedals, from boost to fuzz"), !cloneLoaded}});
}

void PedalDrivePanel::loadProfile(const juce::String& id) {
    if (id == circuitId) {
        _processor.unloadPedal();
        if (onStatusMessage) {
            onStatusMessage(tr("Pedal circuit"), true);
        }
    } else {
        juce::String error;
        if (_processor.loadCatalogProfile(ProfileCatalog::Kind::Pedal, id, &error)) {
            _processor.ensurePedalInChain();
            if (onStatusMessage) {
                onStatusMessage(tr("Pedal profile loaded"), true);
            }
        } else if (onProfileUnavailable) {
            onProfileUnavailable(id);
        } else if (onStatusMessage) {
            onStatusMessage(error, false);
        }
    }
    refreshBypassState();
    if (onAssetsChanged) {
        onAssetsChanged();
    }
}

void PedalDrivePanel::changeListenerCallback(juce::ChangeBroadcaster* source) {
    if (source == &_processor.getProfileCatalog()) {
        refreshBypassState();
    }
}

void PedalDrivePanel::refreshBypassState() {
    const int ordinal = _processor.blockOrdinal(SignalChain::Stage::Pedal);
    _title.setText(ordinal > 0 ? tr("Pedal") + " " + juce::String(ordinal) : tr("Pedal"), juce::dontSendNotification);
    showProfiles();
    const auto cloneLoaded = _processor.isPedalModelLoaded();
    const auto enabled = _enabled.getToggleState();
    _model.setVisible(!cloneLoaded);
    _driveKnob.setVisible(!cloneLoaded);
    _toneKnob.setVisible(!cloneLoaded);
    _levelKnob.setVisible(true);
    _model.setEnabled(enabled);
    _driveKnob.setEnabled(enabled);
    _toneKnob.setEnabled(enabled);
    _levelKnob.setEnabled(enabled);
    const auto* entry = _processor.getProfileCatalog().find(_processor.getActivePedalProfileId(), ProfileCatalog::Kind::Pedal);
    if (!enabled) {
        _bypassLabel.setText(tr("BYPASSED"), juce::dontSendNotification);
    } else if (cloneLoaded && entry != nullptr) {
        _bypassLabel.setText(entry->title, juce::dontSendNotification);
    } else if (cloneLoaded) {
        _bypassLabel.setText(tr("PEDAL CLONE"), juce::dontSendNotification);
    } else {
        _bypassLabel.setText(tr("CIRCUIT"), juce::dontSendNotification);
    }
    _bypassLabel.setVisible(true);
    const auto note = _processor.pedalFidelityNote();
    _bypassLabel.setTooltip(note);
    _title.setTooltip(note);
    refreshNetworkSize();
    resized();
}

void PedalDrivePanel::refreshNetworkSize() {
    const auto quality = _processor.getNeuralQuality();
    const auto heavy = quality == SpectraAmp::Quality::Full;
    _networkSize.setToggleState(heavy, juce::dontSendNotification);
    _networkSize.setButtonText(quality == SpectraAmp::Quality::Light ? tr("Light")
                               : heavy                               ? tr("Heavy")
                                                                     : tr("Auto"));
}

void PedalDrivePanel::paint(juce::Graphics&) {}

void PedalDrivePanel::resized() {
    auto area = getLocalBounds().reduced(10, 6);
    auto header = area.removeFromTop(22);
    _enabled.setBounds(header.removeFromRight(48).withSizeKeepingCentre(48, 20));
    header.removeFromRight(8);
    _bypassLabel.setBounds(header.removeFromRight(160));
    header.removeFromRight(8);
    _title.setBounds(header);
    area.removeFromTop(6);

    const auto cloneLoaded = _processor.isPedalModelLoaded();
    auto netArea = area.removeFromBottom(24);
    _networkSize.setBounds(netArea.removeFromRight(100));
    area.removeFromBottom(6);
    if (cloneLoaded) {
        auto side = area.removeFromRight(kKnobWidth);
        area.removeFromRight(8);
        _library.setBounds(area);
        _response.setVisible(false);
        _character.setVisible(false);
        _levelKnob.setBounds(side.removeFromTop(juce::jmin(kKnobRowHeight, side.getHeight())));
        return;
    }

    auto controls = area.removeFromRight(juce::jmin(area.getWidth() / 2, kKnobWidth * 3 + kKnobGap * 2));
    area.removeFromRight(8);
    // Library on the left, the circuit's curves between it and the knobs.
    _library.setBounds(area.removeFromLeft(juce::jmax(200, area.getWidth() / 2)));
    area.removeFromLeft(8);
    _response.setBounds(area);
    _response.setVisible(area.getWidth() > 120);
    _character.setVisible(true);
    auto modelRow = controls.removeFromTop(24);
    _model.setBounds(modelRow.removeFromLeft(180));
    modelRow.removeFromLeft(8);
    _character.setBounds(modelRow);
    controls.removeFromTop(6);
    constexpr int knobWidth = kKnobWidth;
    constexpr int gap = kKnobGap;
    auto row = controls.removeFromTop(juce::jmin(kKnobRowHeight, controls.getHeight()));
    _driveKnob.setBounds(row.removeFromLeft(knobWidth));
    row.removeFromLeft(gap);
    _toneKnob.setBounds(row.removeFromLeft(knobWidth));
    row.removeFromLeft(gap);
    _levelKnob.setBounds(row);
}

MasterVolumePanel::MasterVolumePanel(ProfilerAudioProcessor& processor)
    : _processor(processor) {
    configurePanelTitle(_title, tr("Master"));
    _summary.setFont(ProfilerStyle::Fonts::regular(12.0f));
    _summary.setColour(juce::Label::textColourId, ProfilerStyle::Colors::caption);
    _summary.setJustificationType(juce::Justification::centredLeft);
    _summary.setInterceptsMouseClicks(false, false);

    addAndMakeVisible(_title);
    addAndMakeVisible(_summary);
    addAndMakeVisible(_masterKnob);
    addAndMakeVisible(_outputTrimKnob);
    addAndMakeVisible(_outputLimiter);
    addAndMakeVisible(_outputMeter);
    _outputLimiter.setClickingTogglesState(true);
    _outputLimiter.setTooltip(tr("Soft-limits peaks above -1 dBFS so high-gain tones do not hard-clip the output."));

    _masterAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor._apvts, "master", _masterKnob.getSlider());
    _outputAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(
        processor._apvts, "output", _outputTrimKnob.getSlider());
    _limiterAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        processor._apvts, "outputLimiter", _outputLimiter);
    startTimerHz(30);
}

MasterVolumePanel::~MasterVolumePanel() {
    stopTimer();
}

void MasterVolumePanel::paint(juce::Graphics&) {}

void MasterVolumePanel::resized() {
    auto area = getLocalBounds().reduced(10, 6);
    auto header = area.removeFromTop(22);
    _title.setBounds(header.removeFromLeft(150));
    _summary.setBounds(header);

    auto meter = area.removeFromRight(14).reduced(4, 8);
    area.removeFromRight(16);
    _outputMeter.setBounds(meter);

    constexpr int knobWidth = kKnobWidth;
    constexpr int gap = kKnobGap;
    auto content = juce::Rectangle<int>(knobWidth * 2 + gap, juce::jmin(kKnobRowHeight + 30, area.getHeight())).withCentre(area.getCentre());
    auto row = content.removeFromTop(juce::jmin(kKnobRowHeight, content.getHeight() - 28));
    _masterKnob.setBounds(row.removeFromLeft(knobWidth));
    row.removeFromLeft(gap);
    _outputTrimKnob.setBounds(row);
    content.removeFromTop(6);
    _outputLimiter.setBounds(content.withSizeKeepingCentre(juce::jmin(content.getWidth(), 100), juce::jmin(22, content.getHeight())));
}

void MasterVolumePanel::timerCallback() {
    _outputMeter.setLevel(_processor.getRmsLevelOutput());
}
