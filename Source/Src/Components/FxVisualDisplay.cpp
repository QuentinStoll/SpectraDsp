#include "Components/FxVisualDisplay.h"

#include <cmath>
#include <vector>

#include "Fx/FxDsp.h"
#include "Localisation.h"
#include "Stylesheet.h"

namespace {
using Stage = SignalChain::Stage;

const juce::Colour kGrid = juce::Colour(0xff16161C);
const juce::Colour kAxis = juce::Colour(0xff3A3A46);

float dbToGain(float db) {
    return std::pow(10.0f, db / 20.0f);
}

float gainToDb(float gain) {
    return 20.0f * std::log10(juce::jmax(1.0e-6f, gain));
}

void caption(juce::Graphics& g, juce::Rectangle<float> area, const juce::String& left, const juce::String& right = {}) {
    g.setFont(ProfilerStyle::Fonts::micro());
    g.setColour(ProfilerStyle::Colors::textMuted);
    g.drawText(upperText(left), area, juce::Justification::centredLeft);
    if (right.isNotEmpty()) {
        g.drawText(right, area, juce::Justification::centredRight);
    }
}

void strokeGlow(juce::Graphics& g, const juce::Path& path, juce::Colour colour, float width, bool dim) {
    g.setColour(colour.withAlpha(dim ? 0.12f : 0.22f));
    g.strokePath(path, juce::PathStrokeType(width * 3.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(colour.withAlpha(dim ? 0.35f : 0.96f));
    g.strokePath(path, juce::PathStrokeType(width, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void fillUnder(juce::Graphics& g, const juce::Path& curve, juce::Rectangle<float> area, juce::Colour colour, bool dim) {
    juce::Path fill(curve);
    fill.lineTo(curve.getCurrentPosition().x, area.getBottom());
    fill.lineTo(area.getX(), area.getBottom());
    fill.closeSubPath();
    g.setGradientFill(juce::ColourGradient(colour.withAlpha(dim ? 0.05f : 0.24f), area.getCentreX(), area.getY(), colour.withAlpha(0.0f),
                                           area.getCentreX(), area.getBottom(), false));
    g.fillPath(fill);
}

juce::String milliseconds(float ms) {
    return ms >= 1000.0f ? juce::String(ms / 1000.0f, 2) + " s" : juce::String(juce::roundToInt(ms)) + " ms";
}

bool isDelay(Stage stage) {
    return stage == Stage::DelayTape || stage == Stage::DelayPingPong || stage == Stage::DelayDark || stage == Stage::DelayReverse;
}
bool isReverb(Stage stage) {
    return stage == Stage::ReverbPlate || stage == Stage::ReverbHall || stage == Stage::ReverbShimmer || stage == Stage::ReverbSpring || stage == Stage::ReverbGranular;
}
bool isModulation(Stage stage) {
    return stage == Stage::ChorusEnsemble || stage == Stage::ChorusLead || stage == Stage::Phaser4 || stage == Stage::Phaser8 || stage == Stage::FlangerSubtle || stage == Stage::FlangerHard;
}
bool isDynamics(Stage stage) {
    return stage == Stage::CompBlack || stage == Stage::CompBrutal || stage == Stage::CompClear || stage == Stage::NoiseGate;
}
bool isEq(Stage stage) {
    return stage == Stage::EqParametric || stage == Stage::EqTone || stage == Stage::EqDynamic;
}
bool isPitch(Stage stage) {
    return stage == Stage::PitchHarmonizer || stage == Stage::PitchDrop || stage == Stage::PitchOctaver;
}

// pedalMix, as the effects use it: how loud the wet signal is for a mix setting.
float wetFor(float mixPercent) {
    float dry = 1.0f;
    float wet = 0.0f;
    FxDsp::pedalMix(mixPercent, dry, wet);
    return wet;
}

float reductionDb(float levelDb, float thresholdDb, float ratio, float kneeDb) {
    const float over = levelDb - thresholdDb;
    const float slope = 1.0f - 1.0f / juce::jmax(1.0f, ratio);
    if (kneeDb <= 0.05f) {
        return over > 0.0f ? over * slope : 0.0f;
    }
    const float half = kneeDb * 0.5f;
    if (over <= -half) {
        return 0.0f;
    }
    if (over >= half) {
        return over * slope;
    }
    const float x = over + half;
    return (x * x) / (2.0f * kneeDb) * slope;
}
}  // namespace

FxVisualDisplay::FxVisualDisplay() {
    setInterceptsMouseClicks(false, false);
}

bool FxVisualDisplay::hasVisual(SignalChain::Stage stage) noexcept {
    return isDelay(stage) || isReverb(stage) || isModulation(stage) || isDynamics(stage) || isEq(stage) || isPitch(stage);
}

void FxVisualDisplay::setStage(SignalChain::Stage stage, Reader reader) {
    _stage = stage;
    _reader = std::move(reader);
    _eqKey.fill(-1.0e9f);
    repaint();
}

void FxVisualDisplay::setMeter(float levelDb, float reductionDb) {
    _levelDb = levelDb;
    _reductionDb = reductionDb;
}

void FxVisualDisplay::setClock(double seconds) {
    _clock = seconds;
}

void FxVisualDisplay::setBypassed(bool bypassed) {
    _bypassed = bypassed;
}

float FxVisualDisplay::get(const char* id, float fallback) const {
    return _reader ? _reader(id, fallback) : fallback;
}

juce::Colour FxVisualDisplay::colour() const {
    if (isDelay(_stage)) {
        return ProfilerStyle::Colors::rigDelay;
    }
    if (isReverb(_stage)) {
        return ProfilerStyle::Colors::rigReverb;
    }
    if (_stage == Stage::Phaser4 || _stage == Stage::Phaser8) {
        return ProfilerStyle::Colors::rigPhaser;
    }
    if (_stage == Stage::FlangerSubtle || _stage == Stage::FlangerHard) {
        return ProfilerStyle::Colors::rigFlanger;
    }
    if (isModulation(_stage)) {
        return ProfilerStyle::Colors::rigChorus;
    }
    if (isDynamics(_stage)) {
        return ProfilerStyle::Colors::rigDynamics;
    }
    if (isEq(_stage)) {
        return ProfilerStyle::Colors::rigEq;
    }
    return ProfilerStyle::Colors::rigPitch;
}

void FxVisualDisplay::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff08080A));
    g.fillRoundedRectangle(bounds, 5.0f);
    g.setColour(juce::Colour(0xff2A2A32));
    g.drawRoundedRectangle(bounds.reduced(0.5f), 5.0f, 1.0f);
    auto area = bounds.reduced(10.0f, 8.0f);
    if (area.getWidth() < 40.0f || area.getHeight() < 30.0f) {
        return;
    }
    if (isDelay(_stage)) {
        paintDelay(g, area);
    } else if (isReverb(_stage)) {
        paintReverb(g, area);
    } else if (isModulation(_stage)) {
        paintModulation(g, area);
    } else if (isDynamics(_stage)) {
        paintDynamics(g, area);
    } else if (isEq(_stage)) {
        paintEq(g, area);
    } else if (isPitch(_stage)) {
        paintPitch(g, area);
    }
}

// Echoes in time: the dry note at zero, then each repeat at its delay and level.
void FxVisualDisplay::paintDelay(juce::Graphics& g, juce::Rectangle<float> area) const {
    float timeMs = 375.0f;
    float feedback = 0.35f;
    float mix = 28.0f;
    bool pingPong = false;
    bool reverse = false;
    bool freeze = false;
    float darkness = 0.0f;
    float wobble = 0.0f;
    juce::String timeText;
    switch (_stage) {
        case Stage::DelayTape:
            timeMs = juce::jlimit(50.0f, 300.0f, get("tapeTime", 120.0f));
            feedback = juce::jlimit(0.0f, 0.85f, get("tapeFb", 35.0f) * 0.01f);
            mix = get("tapeMix", 28.0f);
            wobble = get("tapeWow", 30.0f) * 0.01f;
            darkness = 0.35f;
            break;
        case Stage::DelayPingPong: {
            timeMs = juce::jlimit(50.0f, 2000.0f, get("pingTime", 375.0f));
            if (get("pingSync", 0.0f) > 0.5f) {
                const float beats[] = {0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f};
                const char* names[] = {"1/16", "1/8", "1/8.", "1/4", "1/4.", "1/2", "1/2.", "1"};
                const int division = juce::jlimit(0, 7, (int)get("pingDiv", 3.0f));
                timeMs = 60000.0f * beats[division] / 120.0f;
                timeText = juce::String(names[division]) + " @ 120 BPM";
            }
            feedback = juce::jlimit(0.0f, 0.9f, get("pingFb", 35.0f) * 0.01f);
            mix = get("pingMix", 28.0f);
            pingPong = get("pingDepth", 100.0f) > 20.0f;
            break;
        }
        case Stage::DelayDark:
            timeMs = juce::jlimit(300.0f, 1200.0f, get("darkTime", 480.0f));
            feedback = juce::jlimit(0.3f, 0.95f, get("darkFb", 72.0f) * 0.01f);
            mix = get("darkMix", 30.0f);
            darkness = get("darkAmount", 65.0f) * 0.01f;
            break;
        case Stage::DelayReverse: {
            timeMs = juce::jlimit(100.0f, 2000.0f, get("revdTime", 600.0f));
            feedback = juce::jlimit(0.0f, 1.0f, get("revdFb", 45.0f) * 0.01f) * 0.95f;
            mix = get("revdMix", 40.0f);
            const int mode = (int)get("revdMode", 1.0f);
            reverse = mode == 1;
            freeze = mode == 2;
            break;
        }
        default:
            break;
    }
    if (timeText.isEmpty()) {
        timeText = milliseconds(timeMs);
    }
    caption(g, area.removeFromTop(12.0f), tr("Echoes"), timeText);
    area.removeFromTop(4.0f);
    auto axis = area.removeFromBottom(12.0f);
    const float spanMs = juce::jlimit(1000.0f, 6000.0f, timeMs * 8.5f);
    auto xFor = [&](float ms) { return area.getX() + area.getWidth() * ms / spanMs; };
    constexpr float floorDb = -48.0f;
    const float baseline = pingPong ? area.getCentreY() : area.getBottom();
    const float reach = pingPong ? area.getHeight() * 0.5f : area.getHeight();
    auto heightFor = [&](float db) { return reach * juce::jlimit(0.0f, 1.0f, (db - floorDb) / -floorDb); };

    g.setColour(kGrid);
    for (float db : {-12.0f, -24.0f, -36.0f}) {
        g.drawHorizontalLine(juce::roundToInt(baseline - heightFor(db)), area.getX(), area.getRight());
        if (pingPong) {
            g.drawHorizontalLine(juce::roundToInt(baseline + heightFor(db)), area.getX(), area.getRight());
        }
    }
    g.setColour(kAxis);
    g.drawHorizontalLine(juce::roundToInt(baseline), area.getX(), area.getRight());
    g.setFont(ProfilerStyle::Fonts::micro());
    for (float second = 1.0f; second * 1000.0f < spanMs; second += 1.0f) {
        g.setColour(kGrid);
        g.drawVerticalLine(juce::roundToInt(xFor(second * 1000.0f)), area.getY(), area.getBottom());
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText(juce::String((int)second) + " s", juce::Rectangle<float>(40.0f, axis.getHeight()).withCentre({xFor(second * 1000.0f), axis.getCentreY()}),
                   juce::Justification::centred);
    }
    if (pingPong) {
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText("L", area.withWidth(14.0f).withHeight(14.0f), juce::Justification::centred);
        g.drawText("R", area.withWidth(14.0f).withHeight(14.0f).withBottomY(area.getBottom()), juce::Justification::centred);
    }

    const auto base = colour();
    const float barWidth = juce::jmax(3.0f, area.getWidth() * 0.006f) * (1.0f + wobble * 1.5f);
    // The dry note.
    g.setColour(ProfilerStyle::Colors::lightestGrey);
    g.fillRoundedRectangle(juce::Rectangle<float>(barWidth, heightFor(0.0f)).withX(xFor(0.0f)).withBottomY(baseline), 1.5f);

    const float wetDb = gainToDb(juce::jmax(1.0e-4f, wetFor(mix)));
    if (freeze) {
        // The loop repeats forever: a level line from the first pass on.
        auto bar = juce::Rectangle<float>(xFor(timeMs), baseline - heightFor(wetDb), area.getRight() - xFor(timeMs), heightFor(wetDb));
        g.setColour(base.withAlpha(_bypassed ? 0.1f : 0.25f));
        g.fillRect(bar);
        g.setColour(base.withAlpha(_bypassed ? 0.35f : 0.9f));
        g.drawHorizontalLine(juce::roundToInt(bar.getY()), bar.getX(), bar.getRight());
        return;
    }
    int audible = 0;
    for (int repeat = 1; repeat < 64; ++repeat) {
        const float ms = timeMs * (float)repeat;
        if (ms > spanMs) {
            break;
        }
        const float db = wetDb + (repeat > 1 ? gainToDb(juce::jmax(1.0e-5f, std::pow(feedback, (float)(repeat - 1)))) : 0.0f);
        if (db < floorDb) {
            break;
        }
        ++audible;
        const float shade = juce::jlimit(0.0f, 0.8f, darkness * (float)(repeat - 1) * 0.18f);
        const auto tone = base.interpolatedWith(juce::Colour(0xff3A2A10), shade).withAlpha(_bypassed ? 0.35f : 1.0f);
        const bool down = pingPong && repeat % 2 == 0;
        const float h = heightFor(db);
        if (reverse) {
            // A reverse repeat swells up to its end, then stops.
            juce::Path swell;
            const float from = xFor(ms - timeMs * 0.9f);
            const float to = xFor(ms);
            swell.startNewSubPath(from, baseline);
            swell.quadraticTo((from + to) * 0.5f, baseline - h * 0.15f, to, baseline - h);
            swell.lineTo(to, baseline);
            swell.closeSubPath();
            g.setColour(tone.withAlpha(_bypassed ? 0.12f : 0.35f));
            g.fillPath(swell);
            g.setColour(tone);
            g.drawVerticalLine(juce::roundToInt(to), baseline - h, baseline);
            continue;
        }
        auto bar = juce::Rectangle<float>(barWidth, h).withCentre({xFor(ms), 0.0f}).withY(down ? baseline : baseline - h);
        g.setColour(tone.withAlpha(_bypassed ? 0.08f : 0.25f));
        g.fillRoundedRectangle(bar.expanded(2.5f, 0.0f), 2.0f);
        g.setColour(tone);
        g.fillRoundedRectangle(bar, 1.5f);
    }
    g.setFont(ProfilerStyle::Fonts::micro());
    g.setColour(ProfilerStyle::Colors::textMuted);
    g.drawText(tr("{0} repeats", {juce::String(audible)}), area.removeFromTop(12.0f), juce::Justification::centredRight);
}

// Level of the tail in time: pre-delay, early reflections, then the decay to -60 dB.
void FxVisualDisplay::paintReverb(juce::Graphics& g, juce::Rectangle<float> area) const {
    float decay = 2.0f;
    float preMs = 0.0f;
    float mix = 25.0f;
    switch (_stage) {
        case Stage::ReverbPlate:
            decay = get("plateDecay", 1.4f);
            preMs = get("platePre", 8.0f);
            mix = get("plateMix", 22.0f);
            break;
        case Stage::ReverbHall:
            decay = get("hallDecay", 3.6f);
            preMs = get("hallPre", 18.0f);
            mix = get("hallMix", 24.0f);
            break;
        case Stage::ReverbShimmer:
            decay = get("shimDecay", 4.5f);
            mix = get("shimMix", 28.0f);
            break;
        case Stage::ReverbSpring:
            decay = get("springDecay", 1.1f);
            mix = get("springMix", 28.0f);
            preMs = 19.0f;
            break;
        case Stage::ReverbGranular:
            decay = 0.2f + get("grainFeedback", 62.0f) * 0.06f;
            mix = get("grainMix", 30.0f);
            break;
        default:
            break;
    }
    caption(g, area.removeFromTop(12.0f), tr("Decay"), juce::String(decay, 1) + " s" + (preMs > 0.5f ? "  /  " + milliseconds(preMs) : juce::String()));
    area.removeFromTop(4.0f);
    auto axis = area.removeFromBottom(12.0f);
    const float span = juce::jmax(0.6f, preMs * 0.001f + decay * 1.15f);
    constexpr float floorDb = -60.0f;
    auto xFor = [&](float seconds) { return area.getX() + area.getWidth() * seconds / span; };
    auto yFor = [&](float db) { return area.getY() + area.getHeight() * juce::jlimit(0.0f, 1.0f, db / floorDb); };

    g.setColour(kGrid);
    for (float db : {-20.0f, -40.0f}) {
        g.drawHorizontalLine(juce::roundToInt(yFor(db)), area.getX(), area.getRight());
    }
    const float step = span > 6.0f ? 2.0f : (span > 2.5f ? 1.0f : 0.5f);
    g.setFont(ProfilerStyle::Fonts::micro());
    for (float t = step; t < span; t += step) {
        g.setColour(kGrid);
        g.drawVerticalLine(juce::roundToInt(xFor(t)), area.getY(), area.getBottom());
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText(juce::String(t, step < 1.0f ? 1 : 0) + " s", juce::Rectangle<float>(40.0f, axis.getHeight()).withCentre({xFor(t), axis.getCentreY()}),
                   juce::Justification::centred);
    }

    const auto base = colour();
    const float start = preMs * 0.001f;
    const float peakDb = gainToDb(juce::jmax(1.0e-4f, wetFor(mix))) * 0.5f;
    if (_stage == Stage::ReverbGranular) {
        // A cloud: grains scattered in time, fading with the feedback.
        juce::Random random(7);
        const float density = get("grainDensity", 12.0f);
        const float size = get("grainSize", 140.0f) * 0.001f;
        const int count = juce::jlimit(6, 160, (int)(density * span * 2.0f));
        for (int grain = 0; grain < count; ++grain) {
            const float t = random.nextFloat() * span;
            const float db = peakDb + floorDb * (t / juce::jmax(0.1f, decay)) * 0.8f + (random.nextFloat() - 0.5f) * 10.0f;
            if (db < floorDb) {
                continue;
            }
            const float w = juce::jmax(4.0f, area.getWidth() * size / span);
            g.setColour(base.withAlpha((_bypassed ? 0.15f : 0.55f) * (1.0f - t / (span * 1.1f))));
            g.fillEllipse(juce::Rectangle<float>(w, juce::jmax(3.0f, w * 0.35f)).withCentre({xFor(t), yFor(db)}));
        }
        return;
    }
    juce::Path curve;
    curve.startNewSubPath(area.getX(), area.getBottom());
    curve.lineTo(xFor(start), area.getBottom());
    for (int point = 0; point <= kCurvePoints; ++point) {
        const float t = start + (span - start) * (float)point / (float)kCurvePoints;
        float db = peakDb + floorDb * (t - start) / juce::jmax(0.05f, decay);
        if (_stage == Stage::ReverbSpring) {
            // The spring's boing: a wobble that settles.
            db += 4.0f * std::sin((t - start) * 38.0f) * std::exp(-(t - start) * 4.0f);
        }
        curve.lineTo(xFor(t), yFor(db));
    }
    fillUnder(g, curve, area, base, _bypassed);
    strokeGlow(g, curve, base, 1.4f, _bypassed);

    // Early reflections: dense for a plate, spread for a hall.
    if (_stage == Stage::ReverbPlate || _stage == Stage::ReverbHall) {
        const float spread = _stage == Stage::ReverbPlate ? 0.004f : 0.011f;
        g.setColour(base.withAlpha(_bypassed ? 0.2f : 0.6f));
        for (int tap = 1; tap <= 10; ++tap) {
            const float t = start + spread * (float)tap * (1.0f + 0.3f * std::sin((float)tap * 2.1f));
            const float db = peakDb - 2.0f * (float)tap;
            g.drawVerticalLine(juce::roundToInt(xFor(t)), yFor(db), area.getBottom());
        }
    }
    if (_stage == Stage::ReverbShimmer) {
        // The shimmer builds an octave above, then fades more slowly.
        const float amount = get("shimAmount", 45.0f) * 0.01f;
        juce::Path octave;
        for (int point = 0; point <= kCurvePoints; ++point) {
            const float t = span * (float)point / (float)kCurvePoints;
            const float build = 1.0f - std::exp(-t * 3.0f);
            const float db = peakDb + gainToDb(juce::jmax(1.0e-4f, amount * build)) + floorDb * t / (decay * 1.3f);
            if (point == 0) {
                octave.startNewSubPath(xFor(t), yFor(db));
            } else {
                octave.lineTo(xFor(t), yFor(db));
            }
        }
        g.setColour(ProfilerStyle::Colors::accentCyan.withAlpha(_bypassed ? 0.3f : 0.8f));
        const float dashes[] = {4.0f, 3.0f};
        juce::Path dashed;
        juce::PathStrokeType(1.2f).createDashedStroke(dashed, octave, dashes, 2);
        g.fillPath(dashed);
    }
}

// The modulation's sweep over two seconds, with a dot where it is now.
void FxVisualDisplay::paintModulation(juce::Graphics& g, juce::Rectangle<float> area) const {
    float rate = 1.0f;
    float depth = 0.5f;
    int shape = 0;  // 0 sine, 1 triangle, 2 hard triangle
    int voices = 1;
    juce::String name;
    switch (_stage) {
        case Stage::ChorusEnsemble:
            rate = get("ensRate", 0.6f);
            depth = get("ensDepth", 35.0f) * 0.01f;
            voices = 3;
            break;
        case Stage::ChorusLead:
            rate = get("cmodRate", 2.4f);
            depth = get("cmodDepth", 55.0f) * 0.01f;
            shape = 1;
            voices = 2;
            break;
        case Stage::Phaser4:
            rate = get("ph4Rate", 0.4f);
            depth = get("ph4Depth", 60.0f) * 0.01f;
            break;
        case Stage::Phaser8:
            rate = get("ph8Rate", 1.2f);
            depth = get("ph8Depth", 70.0f) * 0.01f * (0.4f + get("ph8Sweep", 65.0f) * 0.006f);
            voices = 2;
            break;
        case Stage::FlangerSubtle:
            rate = get("flsRate", 0.35f);
            depth = get("flsDepth", 45.0f) * 0.01f;
            break;
        case Stage::FlangerHard:
            rate = get("flhRate", 2.8f);
            depth = get("flhDepth", 70.0f) * 0.01f;
            shape = 2;
            voices = 2;
            break;
        default:
            break;
    }
    caption(g, area.removeFromTop(12.0f), tr("Sweep"), juce::String(rate, rate < 1.0f ? 2 : 1) + " Hz");
    area.removeFromTop(4.0f);
    constexpr float window = 2.0f;
    auto lfo = [shape](float phase) {
        const float x = phase - std::floor(phase);
        const float tri = x < 0.5f ? (4.0f * x - 1.0f) : (3.0f - 4.0f * x);
        if (shape == 1) {
            return tri;
        }
        if (shape == 2) {
            return std::tanh(tri * 5.0f) / std::tanh(5.0f);
        }
        return std::sin(juce::MathConstants<float>::twoPi * x);
    };
    g.setColour(kGrid);
    g.drawHorizontalLine(juce::roundToInt(area.getCentreY()), area.getX(), area.getRight());
    for (float second = 0.5f; second < window; second += 0.5f) {
        g.drawVerticalLine(juce::roundToInt(area.getX() + area.getWidth() * second / window), area.getY(), area.getBottom());
    }
    const auto base = colour();
    const float amplitude = area.getHeight() * 0.45f * juce::jlimit(0.05f, 1.0f, depth);
    const float now = (float)std::fmod(_clock * rate, 1.0);
    for (int voice = voices - 1; voice >= 0; --voice) {
        const float offset = (float)voice / (float)juce::jmax(1, voices) * (voices == 2 ? 0.5f : 1.0f);
        juce::Path path;
        for (int point = 0; point <= kCurvePoints; ++point) {
            const float t = window * (float)point / (float)kCurvePoints;
            const float y = area.getCentreY() - lfo(now + offset + t * rate) * amplitude;
            const float x = area.getX() + area.getWidth() * (float)point / (float)kCurvePoints;
            if (point == 0) {
                path.startNewSubPath(x, y);
            } else {
                path.lineTo(x, y);
            }
        }
        strokeGlow(g, path, voice == 0 ? base : base.withAlpha(0.45f), voice == 0 ? 1.5f : 1.0f, _bypassed);
    }
    // Now is the left edge; the curve shows the next two seconds.
    const float y = area.getCentreY() - lfo(now) * amplitude;
    g.setColour(base.withAlpha(_bypassed ? 0.4f : 1.0f));
    g.fillEllipse(juce::Rectangle<float>(9.0f, 9.0f).withCentre({area.getX() + 4.5f, y}));
}

// Transfer curve: input level across, output level up. The dot is the signal now.
void FxVisualDisplay::paintDynamics(juce::Graphics& g, juce::Rectangle<float> area) const {
    const bool gate = _stage == Stage::NoiseGate;
    float threshold = -18.0f;
    float ratio = 4.0f;
    float knee = 0.0f;
    float makeup = 0.0f;
    float range = -60.0f;
    switch (_stage) {
        case Stage::CompBlack:
            threshold = get("cbmThr", -18.0f);
            ratio = get("cbmRatio", 6.0f);
            knee = get("cbmKnee", 1.0f);
            makeup = get("cbmMake", 0.0f);
            break;
        case Stage::CompBrutal:
            threshold = get("cbrThr", -16.0f);
            ratio = get("cbrRatio", 12.0f);
            makeup = get("cbrMake", 0.0f);
            break;
        case Stage::CompClear:
            threshold = get("cgnThr", -20.0f);
            ratio = get("cgnRatio", 2.5f);
            knee = get("cgnKnee", 10.0f);
            makeup = get("cgnMake", 0.0f);
            break;
        case Stage::NoiseGate:
            threshold = get("ngtThr", -45.0f);
            range = get("ngtRange", -60.0f);
            break;
        default:
            break;
    }
    const juce::String right = gate ? (_reductionDb < 1.0f && _levelDb > threshold - 6.0f ? tr("Open") : tr("Closed"))
                                    : "-" + juce::String(juce::jmax(0.0f, _reductionDb), 1) + " dB";
    caption(g, area.removeFromTop(12.0f), gate ? tr("Gate") : tr("Compression"), right);
    area.removeFromTop(4.0f);
    // Gain-reduction bar on the right.
    auto bar = area.removeFromRight(10.0f);
    area.removeFromRight(8.0f);
    const float side = juce::jmin(area.getWidth(), area.getHeight());
    area = area.withSizeKeepingCentre(side * 1.25f > area.getWidth() ? area.getWidth() : side * 1.25f, area.getHeight());
    constexpr float low = -60.0f;
    constexpr float high = 6.0f;
    auto xFor = [&](float db) { return area.getX() + area.getWidth() * (db - low) / (high - low); };
    auto yFor = [&](float db) { return area.getBottom() - area.getHeight() * juce::jlimit(0.0f, 1.0f, (db - low) / (high - low)); };
    auto outFor = [&](float in) {
        if (gate) {
            return in > threshold ? in : in + range;
        }
        return in - reductionDb(in, threshold, ratio, knee) + makeup;
    };

    g.setColour(kGrid);
    for (float db : {-48.0f, -36.0f, -24.0f, -12.0f, 0.0f}) {
        g.drawVerticalLine(juce::roundToInt(xFor(db)), area.getY(), area.getBottom());
        g.drawHorizontalLine(juce::roundToInt(yFor(db)), area.getX(), area.getRight());
    }
    // Unity line: below it the signal is turned down.
    g.setColour(kAxis);
    g.drawLine(xFor(low), yFor(low), xFor(high), yFor(high), 1.0f);
    const auto base = colour();
    g.setColour(base.withAlpha(0.35f));
    g.drawVerticalLine(juce::roundToInt(xFor(threshold)), area.getY(), area.getBottom());

    juce::Path curve;
    for (int point = 0; point <= kCurvePoints; ++point) {
        const float in = low + (high - low) * (float)point / (float)kCurvePoints;
        const float y = yFor(outFor(in));
        if (point == 0) {
            curve.startNewSubPath(xFor(in), y);
        } else {
            curve.lineTo(xFor(in), y);
        }
    }
    strokeGlow(g, curve, base, 1.6f, _bypassed);
    if (!_bypassed && _levelDb > low) {
        const float in = juce::jlimit(low, high, _levelDb);
        const float out = in - (gate ? 0.0f : 0.0f) - _reductionDb + (gate ? 0.0f : makeup);
        g.setColour(juce::Colours::white);
        g.fillEllipse(juce::Rectangle<float>(9.0f, 9.0f).withCentre({xFor(in), yFor(out)}));
    }
    g.setColour(juce::Colour(0xff101014));
    g.fillRoundedRectangle(bar, 3.0f);
    const float reduction = juce::jlimit(0.0f, 24.0f, _bypassed ? 0.0f : _reductionDb);
    g.setColour(base);
    g.fillRoundedRectangle(bar.withHeight(bar.getHeight() * reduction / 24.0f), 3.0f);
}

void FxVisualDisplay::computeEqCurve() const {
    std::array<float, 16> key{};
    key[0] = (float)_stage;
    const char* ids[] = {"eqp1F", "eqp1G", "eqp1Q", "eqp2F", "eqp2G", "eqp2Q", "eqp3F", "eqp3G", "eqp3Q", "eqp4F", "eqp4G", "eqp4Q", "eqtLow", "eqtMid", "eqtHigh"};
    for (int index = 0; index < 15; ++index) {
        key[(size_t)index + 1] = get(ids[index], 0.0f);
    }
    if (key == _eqKey) {
        return;
    }
    _eqKey = key;
    // Run an impulse through the same filters the effect uses.
    constexpr double rate = 48000.0;
    constexpr int size = 8192;
    std::vector<float> impulse((size_t)size * 2, 0.0f);
    impulse[0] = 1.0f;
    std::vector<FxDsp::Biquad> chain;
    if (_stage == Stage::EqParametric) {
        chain.resize(4);
        chain[0].setLowShelf(rate, get("eqp1F", 120.0f), get("eqp1Q", 0.7f), get("eqp1G", 0.0f));
        chain[1].setPeak(rate, get("eqp2F", 400.0f), get("eqp2Q", 1.0f), get("eqp2G", 0.0f));
        chain[2].setPeak(rate, get("eqp3F", 1800.0f), get("eqp3Q", 1.0f), get("eqp3G", 0.0f));
        chain[3].setHighShelf(rate, get("eqp4F", 6500.0f), get("eqp4Q", 0.7f), get("eqp4G", 0.0f));
    } else if (_stage == Stage::EqTone) {
        chain.resize(3);
        chain[0].setLowShelf(rate, 100.0f, 0.707f, get("eqtLow", 0.0f));
        chain[1].setPeak(rate, 800.0f, 0.7f, get("eqtMid", 0.0f));
        chain[2].setHighShelf(rate, 3000.0f, 0.707f, get("eqtHigh", 0.0f));
    }
    for (int index = 0; index < size; ++index) {
        float value = impulse[(size_t)index];
        for (auto& filter : chain) {
            value = filter.process(value);
        }
        impulse[(size_t)index] = value;
    }
    juce::dsp::FFT fft(13);
    fft.performFrequencyOnlyForwardTransform(impulse.data());
    for (int point = 0; point < kCurvePoints; ++point) {
        const float hz = 20.0f * std::pow(1000.0f, (float)point / (float)(kCurvePoints - 1));
        const float bin = hz * (float)size / (float)rate;
        const int k = juce::jlimit(0, size / 2 - 2, (int)bin);
        const float t = bin - (float)k;
        _eqDb[(size_t)point] = gainToDb(impulse[(size_t)k] * (1.0f - t) + impulse[(size_t)k + 1] * t);
    }
}

// Response curve from 20 Hz to 20 kHz; the dynamic EQ shows its four bands instead.
void FxVisualDisplay::paintEq(juce::Graphics& g, juce::Rectangle<float> area) const {
    caption(g, area.removeFromTop(12.0f), _stage == Stage::EqDynamic ? tr("Bands") : tr("Response"));
    area.removeFromTop(4.0f);
    auto axis = area.removeFromBottom(12.0f);
    constexpr float range = 18.0f;
    auto xFor = [&](float hz) { return area.getX() + area.getWidth() * std::log(hz / 20.0f) / std::log(1000.0f); };
    auto yFor = [&](float db) { return area.getCentreY() - area.getHeight() * 0.5f * juce::jlimit(-1.0f, 1.0f, db / range); };
    g.setColour(kGrid);
    for (float db : {-12.0f, -6.0f, 6.0f, 12.0f}) {
        g.drawHorizontalLine(juce::roundToInt(yFor(db)), area.getX(), area.getRight());
    }
    g.setFont(ProfilerStyle::Fonts::micro());
    const float markers[] = {100.0f, 1000.0f, 10000.0f};
    const char* names[] = {"100", "1k", "10k"};
    for (int index = 0; index < 3; ++index) {
        g.setColour(kGrid);
        g.drawVerticalLine(juce::roundToInt(xFor(markers[index])), area.getY(), area.getBottom());
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText(names[index], juce::Rectangle<float>(30.0f, axis.getHeight()).withCentre({xFor(markers[index]), axis.getCentreY()}),
                   juce::Justification::centred);
    }
    g.setColour(kAxis);
    g.drawHorizontalLine(juce::roundToInt(yFor(0.0f)), area.getX(), area.getRight());
    const auto base = colour();
    if (_stage == Stage::EqDynamic) {
        const char* freq[] = {"dyn1F", "dyn2F", "dyn3F", "dyn4F"};
        const char* thr[] = {"dyn1Thr", "dyn2Thr", "dyn3Thr", "dyn4Thr"};
        const char* ratio[] = {"dyn1Ratio", "dyn2Ratio", "dyn3Ratio", "dyn4Ratio"};
        const float defaults[] = {120.0f, 400.0f, 2000.0f, 6000.0f};
        for (int band = 0; band < 4; ++band) {
            const float hz = get(freq[band], defaults[band]);
            const float r = get(ratio[band], 2.0f);
            // How far each band can be pulled down at full level: the dip it will make.
            const float depth = -juce::jmin(range, (0.0f - get(thr[band], -18.0f)) * (1.0f - 1.0f / juce::jmax(1.0f, r)));
            juce::Path dip;
            for (int point = 0; point <= 60; ++point) {
                const float octave = -1.5f + 3.0f * (float)point / 60.0f;
                const float f = hz * std::pow(2.0f, octave);
                const float shape = band == 0   ? (octave < 0.0f ? 1.0f : std::exp(-octave * octave * 2.0f))
                                    : band == 3 ? (octave > 0.0f ? 1.0f : std::exp(-octave * octave * 2.0f))
                                                : std::exp(-octave * octave * 2.0f);
                const float x = xFor(juce::jlimit(20.0f, 20000.0f, f));
                const float y = yFor(depth * shape);
                if (point == 0) {
                    dip.startNewSubPath(x, y);
                } else {
                    dip.lineTo(x, y);
                }
            }
            strokeGlow(g, dip, base.withRotatedHue(0.06f * (float)band), 1.2f, _bypassed);
            g.setColour(ProfilerStyle::Colors::textMuted);
            g.drawText(juce::String(juce::roundToInt(get(thr[band], -18.0f))) + " / " + juce::String(r, 1) + ":1",
                       juce::Rectangle<float>(70.0f, 12.0f).withCentre({xFor(hz), area.getY() + 8.0f + 12.0f * (float)(band % 2)}),
                       juce::Justification::centred);
        }
        return;
    }
    computeEqCurve();
    juce::Path curve;
    for (int point = 0; point < kCurvePoints; ++point) {
        const float x = area.getX() + area.getWidth() * (float)point / (float)(kCurvePoints - 1);
        const float y = yFor(_eqDb[(size_t)point]);
        if (point == 0) {
            curve.startNewSubPath(x, y);
        } else {
            curve.lineTo(x, y);
        }
    }
    juce::Path fill(curve);
    fill.lineTo(area.getRight(), yFor(0.0f));
    fill.lineTo(area.getX(), yFor(0.0f));
    fill.closeSubPath();
    g.setColour(base.withAlpha(_bypassed ? 0.05f : 0.18f));
    g.fillPath(fill);
    strokeGlow(g, curve, base, 1.5f, _bypassed);
}

// Where the added voice sits against the note played, on two octaves either way.
void FxVisualDisplay::paintPitch(juce::Graphics& g, juce::Rectangle<float> area) const {
    std::vector<std::pair<float, float>> voices;  // semitones, level 0..1
    if (_stage == Stage::PitchHarmonizer) {
        const float bases[] = {-12.0f, 12.0f, 7.0f, 4.0f, 0.0f};
        const float semis = juce::jlimit(-24.0f, 24.0f, bases[juce::jlimit(0, 4, (int)get("harmMode", 1.0f))] + get("harmInterval", 0.0f));
        voices.push_back({semis, juce::jlimit(0.05f, 1.0f, get("harmMix", 50.0f) * 0.02f)});
    } else if (_stage == Stage::PitchDrop) {
        voices.push_back({juce::jlimit(-12.0f, 0.0f, get("dropSemi", -2.0f)), juce::jlimit(0.05f, 1.0f, get("dropMix", 100.0f) * 0.01f)});
    } else {
        const int mode = (int)get("octMode", 2.0f);
        if (mode != 1) {
            voices.push_back({-12.0f, juce::jlimit(0.05f, 1.0f, get("octMix1", 55.0f) * 0.01f)});
        }
        if (mode != 0) {
            voices.push_back({-24.0f, juce::jlimit(0.05f, 1.0f, get("octMix2", 30.0f) * 0.01f)});
        }
    }
    auto describe = [](float semis) {
        const int whole = juce::roundToInt(semis);
        const bool exact = std::abs(semis - (float)whole) < 0.05f;
        juce::String text = (semis > 0.0f ? "+" : "") + (exact ? juce::String(whole) : juce::String(semis, 1)) + " st";
        if (exact && (whole == 12 || whole == -12)) {
            text << "  (" << tr("octave") << ")";
        } else if (exact && (whole == 24 || whole == -24)) {
            text << "  (" << tr("2 octaves") << ")";
        } else if (exact && (whole == 7 || whole == -5)) {
            text << "  (" << tr("fifth") << ")";
        }
        return text;
    };
    caption(g, area.removeFromTop(12.0f), tr("Interval"), voices.empty() ? juce::String() : describe(voices.front().first));
    area.removeFromTop(4.0f);
    auto axis = area.removeFromBottom(12.0f);
    auto xFor = [&](float semis) { return area.getX() + area.getWidth() * (semis + 24.0f) / 48.0f; };
    // A keyboard strip: black keys darker, octaves marked.
    for (int semi = -24; semi < 24; ++semi) {
        const int note = ((semi % 12) + 12) % 12;
        const bool black = note == 1 || note == 3 || note == 6 || note == 8 || note == 10;
        auto key = juce::Rectangle<float>(xFor((float)semi), area.getBottom() - area.getHeight() * 0.22f, area.getWidth() / 48.0f - 1.0f,
                                          area.getHeight() * 0.22f);
        g.setColour(black ? juce::Colour(0xff121216) : juce::Colour(0xff22232A));
        g.fillRect(key);
    }
    g.setFont(ProfilerStyle::Fonts::micro());
    for (int octave = -2; octave <= 2; ++octave) {
        const float x = xFor((float)octave * 12.0f);
        g.setColour(octave == 0 ? kAxis : kGrid);
        g.drawVerticalLine(juce::roundToInt(x), area.getY(), area.getBottom());
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText(octave == 0 ? juce::String("0") : (octave > 0 ? "+" : "") + juce::String(octave * 12),
                   juce::Rectangle<float>(30.0f, axis.getHeight()).withCentre({x, axis.getCentreY()}), juce::Justification::centred);
    }
    const auto base = colour();
    const float top = area.getY() + 4.0f;
    const float floor = area.getBottom() - area.getHeight() * 0.24f;
    // The note played, then each added voice as a bar as tall as its level.
    g.setColour(ProfilerStyle::Colors::lightestGrey);
    g.fillRoundedRectangle(juce::Rectangle<float>(6.0f, floor - top).withCentre({xFor(0.0f), (top + floor) * 0.5f}), 2.0f);
    for (const auto& [semis, level] : voices) {
        const float h = (floor - top) * level;
        auto bar = juce::Rectangle<float>(8.0f, h).withCentre({xFor(semis), 0.0f}).withBottomY(floor);
        g.setColour(base.withAlpha(_bypassed ? 0.1f : 0.25f));
        g.fillRoundedRectangle(bar.expanded(4.0f, 0.0f), 3.0f);
        g.setColour(base.withAlpha(_bypassed ? 0.35f : 1.0f));
        g.fillRoundedRectangle(bar, 2.0f);
        juce::Path arrow;
        const float y = top + 10.0f;
        arrow.startNewSubPath(xFor(0.0f), y);
        arrow.lineTo(xFor(semis), y);
        g.setColour(base.withAlpha(_bypassed ? 0.25f : 0.7f));
        g.strokePath(arrow, juce::PathStrokeType(1.2f));
        const float dir = semis >= 0.0f ? -1.0f : 1.0f;
        juce::Path head;
        head.addTriangle(xFor(semis), y, xFor(semis) + dir * 7.0f, y - 4.0f, xFor(semis) + dir * 7.0f, y + 4.0f);
        g.fillPath(head);
    }
}
