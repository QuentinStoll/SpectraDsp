#include "Components/FxVisualDisplay.h"

#include <cmath>
#include <complex>
#include <functional>
#include <vector>

#include "Fx/FxDsp.h"
#include "Fx/FxExtra.h"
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
    return stage == Stage::DelayTape || stage == Stage::DelayPingPong || stage == Stage::DelayDark || stage == Stage::DelayReverse ||
           stage == Stage::DelayAnalog;
}
bool isReverb(Stage stage) {
    return stage == Stage::ReverbPlate || stage == Stage::ReverbHall || stage == Stage::ReverbShimmer || stage == Stage::ReverbSpring || stage == Stage::ReverbGranular;
}
bool isModulation(Stage stage) {
    return stage == Stage::ChorusEnsemble || stage == Stage::ChorusLead || stage == Stage::Phaser4 || stage == Stage::Phaser8 ||
           stage == Stage::FlangerSubtle || stage == Stage::FlangerHard || stage == Stage::Vibe;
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

bool isOwnPicture(Stage stage) {
    return stage == Stage::Tremolo || stage == Stage::Wah || stage == Stage::Volume || stage == Stage::Utility ||
           stage == Stage::Metronome || stage == Stage::Looper || stage == Stage::FxLoop;
}

bool FxVisualDisplay::hasVisual(SignalChain::Stage stage) noexcept {
    return isDelay(stage) || isReverb(stage) || isModulation(stage) || isDynamics(stage) || isEq(stage) || isPitch(stage) ||
           isOwnPicture(stage);
}

void FxVisualDisplay::setLooper(const FxDsp::LooperSnapshot& snapshot) {
    _looper = snapshot;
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
    if (_stage == Stage::Phaser4 || _stage == Stage::Phaser8 || _stage == Stage::Vibe) {
        return ProfilerStyle::Colors::rigPhaser;
    }
    if (_stage == Stage::Tremolo) {
        return ProfilerStyle::Colors::rigChorus;
    }
    if (_stage == Stage::Wah) {
        return ProfilerStyle::Colors::rigWah;
    }
    if (_stage == Stage::Looper) {
        return ProfilerStyle::Colors::rigLooper;
    }
    if (_stage == Stage::Volume || _stage == Stage::Utility || _stage == Stage::Metronome || _stage == Stage::FxLoop) {
        return ProfilerStyle::Colors::rigUtility;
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
    } else if (_stage == Stage::Tremolo) {
        paintTremolo(g, area);
    } else if (_stage == Stage::Wah) {
        paintWah(g, area);
    } else if (_stage == Stage::Volume) {
        paintVolume(g, area);
    } else if (_stage == Stage::Utility) {
        paintUtility(g, area);
    } else if (_stage == Stage::Metronome) {
        paintMetronome(g, area);
    } else if (_stage == Stage::Looper) {
        paintLooper(g, area);
    } else if (_stage == Stage::FxLoop) {
        paintFxLoop(g, area);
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
                const float bpm = juce::jlimit(40.0f, 300.0f, get("tempo", 120.0f));
                timeMs = 60000.0f * beats[division] / bpm;
                timeText = juce::String(names[division]) + " @ " + juce::String(juce::roundToInt(bpm)) + " BPM";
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
        case Stage::DelayAnalog: {
            FxDsp::AnalogDelaySettings analog;
            analog.timeMs = get("bbdTime", 320.0f);
            analog.sync = get("bbdSync", 0.0f) > 0.5f;
            analog.division = (int)get("bbdDiv", 1.0f);
            analog.bpm = juce::jlimit(40.0f, 300.0f, get("tempo", 120.0f));
            timeMs = FxDsp::AnalogDelay::effectiveTimeMs(analog);
            feedback = juce::jlimit(0.0f, 0.95f, get("bbdFb", 40.0f) * 0.01f);
            mix = get("bbdMix", 30.0f);
            wobble = get("bbdMod", 25.0f) * 0.01f;
            // The buckets darken every repeat, more as the delay grows.
            darkness = juce::jlimit(0.2f, 1.0f, 2600.0f / FxDsp::AnalogDelay::bandwidthHz(timeMs) * 0.35f);
            timeText = milliseconds(timeMs) + "  /  " + juce::String(FxDsp::AnalogDelay::bandwidthHz(timeMs) / 1000.0f, 1) + " kHz";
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
        case Stage::Vibe:
            rate = get("vibeRate", 2.0f);
            if (get("vibeSync", 0.0f) > 0.5f) {
                rate = juce::jlimit(40.0f, 300.0f, get("tempo", 120.0f)) / 60.0f / FxDsp::noteBeats((int)get("vibeDiv", 1.0f));
            }
            depth = 0.2f + 0.8f * get("vibeInt", 70.0f) * 0.01f;
            shape = 3;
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
        if (shape == 3) {
            // The bulb: lit briefly, dark for longer.
            return 2.0f * std::pow(0.5f + 0.5f * std::sin(juce::MathConstants<float>::twoPi * x), 1.8f) - 1.0f;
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

namespace {
juce::Path curveThrough(juce::Rectangle<float> area, int points, const std::function<float(float)>& yForT) {
    juce::Path path;
    for (int point = 0; point <= points; ++point) {
        const float t = (float)point / (float)points;
        const float x = area.getX() + area.getWidth() * t;
        const float y = yForT(t);
        if (point == 0) {
            path.startNewSubPath(x, y);
        } else {
            path.lineTo(x, y);
        }
    }
    return path;
}
}  // namespace

// The volume envelope for the next two seconds; harmonic shows lows against highs, pan left against right.
void FxVisualDisplay::paintTremolo(juce::Graphics& g, juce::Rectangle<float> area) const {
    FxDsp::TremoloSettings settings;
    settings.mode = (int)get("tremMode", 0.0f);
    settings.rate = get("tremRate", 4.5f);
    settings.depth = get("tremDepth", 60.0f);
    settings.shape = get("tremShape", 30.0f);
    settings.sync = get("tremSync", 0.0f) > 0.5f;
    settings.division = (int)get("tremDiv", 2.0f);
    settings.bpm = juce::jlimit(40.0f, 300.0f, get("tempo", 120.0f));
    FxDsp::Tremolo maths;
    const float rate = maths.rateHz(settings);
    const char* modes[] = {"Classic", "Harmonic", "Opto", "Pan"};
    caption(g, area.removeFromTop(12.0f), tr(modes[juce::jlimit(0, 3, settings.mode)]), juce::String(rate, rate < 10.0f ? 2 : 1) + " Hz");
    area.removeFromTop(4.0f);
    constexpr float window = 1.0f;
    const float depth = juce::jlimit(0.0f, 1.0f, settings.depth * 0.01f);
    const float hardness = 0.05f + juce::jlimit(0.0f, 100.0f, settings.shape) * 0.09f;
    const float norm = 1.0f / std::tanh(hardness);
    const float now = (float)std::fmod(_clock * rate, 1.0);
    auto u = [&](float t) { return 0.5f + 0.5f * std::tanh(hardness * std::sin(juce::MathConstants<float>::twoPi * (now + t * window * rate))) * norm; };
    // Opto: the light-dependent resistor lags behind the lamp, as in the audio.
    std::vector<float> opto((size_t)kCurvePoints + 1, 0.0f);
    if (settings.mode == 2) {
        const float dt = window / (float)kCurvePoints;
        float ldr = 0.5f;
        for (int pass = 0; pass < 2; ++pass) {
            for (int point = 0; point <= kCurvePoints; ++point) {
                const float target = u((float)point / (float)kCurvePoints);
                const float coef = 1.0f - std::exp(-dt / (target > ldr ? 0.004f : 0.045f));
                ldr += coef * (target - ldr);
                opto[(size_t)point] = ldr;
            }
        }
    }
    g.setColour(kGrid);
    for (float level : {0.25f, 0.5f, 0.75f}) {
        g.drawHorizontalLine(juce::roundToInt(area.getBottom() - area.getHeight() * level), area.getX(), area.getRight());
    }
    g.setColour(kAxis);
    g.drawHorizontalLine(juce::roundToInt(area.getY() + 1.0f), area.getX(), area.getRight());
    const auto base = colour();
    auto yFor = [&](float gain) { return area.getBottom() - area.getHeight() * juce::jlimit(0.0f, 1.0f, gain); };
    auto gainAt = [&](float t, bool second) {
        const float value = settings.mode == 2 ? opto[(size_t)juce::jlimit(0, kCurvePoints, juce::roundToInt(t * (float)kCurvePoints))] : u(t);
        return 1.0f - depth * (second ? 1.0f - value : value);
    };
    const bool twoCurves = settings.mode == 1 || settings.mode == 3;
    if (twoCurves) {
        auto other = curveThrough(area, kCurvePoints, [&](float t) { return yFor(gainAt(t, true)); });
        strokeGlow(g, other, base.withRotatedHue(0.12f).withAlpha(0.8f), 1.1f, _bypassed);
    }
    auto main = curveThrough(area, kCurvePoints, [&](float t) { return yFor(gainAt(t, false)); });
    fillUnder(g, main, area, base, _bypassed);
    strokeGlow(g, main, base, 1.5f, _bypassed);
    if (twoCurves) {
        g.setFont(ProfilerStyle::Fonts::micro());
        g.setColour(ProfilerStyle::Colors::textMuted);
        const auto labels = area.removeFromBottom(12.0f);
        g.drawText(settings.mode == 1 ? tr("Bass") + "  /  " + tr("Treble") : juce::String("L  /  R"), labels, juce::Justification::centredRight);
    }
}

// The response of the filter where the pedal is now, inside the range it sweeps.
void FxVisualDisplay::paintWah(juce::Graphics& g, juce::Rectangle<float> area) const {
    struct Model {
        float low, high, q;
    };
    const Model models[] = {{380.0f, 2300.0f, 5.0f}, {450.0f, 1650.0f, 6.5f}, {260.0f, 3300.0f, 3.6f}};
    const int modelIndex = juce::jlimit(0, 2, (int)get("wahModel", 0.0f));
    const auto& model = models[modelIndex];
    const int mode = juce::jlimit(0, 2, (int)get("wahMode", 2.0f));
    // Live position from the audio when there is one, else the knob.
    const float position = _levelDb > -79.0f ? juce::jlimit(0.0f, 1.0f, _levelDb * 0.01f) : get("wahPos", 50.0f) * 0.01f;
    const float q = juce::jlimit(1.2f, 14.0f, model.q * std::exp2((get("wahRes", 55.0f) - 50.0f) / 50.0f));
    const float peakHz = model.low * std::exp2(std::log2(model.high / model.low) * position);
    const char* modes[] = {"Pedal", "Auto", "Envelope"};
    caption(g, area.removeFromTop(12.0f), tr(modes[mode]), juce::String(juce::roundToInt(peakHz)) + " Hz");
    area.removeFromTop(4.0f);
    auto axis = area.removeFromBottom(12.0f);
    auto xFor = [&](float hz) { return area.getX() + area.getWidth() * std::log(hz / 100.0f) / std::log(100.0f); };
    constexpr float topDb = 24.0f;
    constexpr float bottomDb = -24.0f;
    auto yFor = [&](float db) { return area.getY() + area.getHeight() * (topDb - juce::jlimit(bottomDb, topDb, db)) / (topDb - bottomDb); };
    // The sweep range.
    g.setColour(colour().withAlpha(0.07f));
    g.fillRect(juce::Rectangle<float>::leftTopRightBottom(xFor(model.low), area.getY(), xFor(model.high), area.getBottom()));
    g.setColour(kGrid);
    for (float db : {-12.0f, 12.0f}) {
        g.drawHorizontalLine(juce::roundToInt(yFor(db)), area.getX(), area.getRight());
    }
    g.setFont(ProfilerStyle::Fonts::micro());
    const float markers[] = {200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f};
    const char* names[] = {"200", "500", "1k", "2k", "5k"};
    for (int index = 0; index < 5; ++index) {
        g.setColour(kGrid);
        g.drawVerticalLine(juce::roundToInt(xFor(markers[index])), area.getY(), area.getBottom());
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText(names[index], juce::Rectangle<float>(30.0f, axis.getHeight()).withCentre({xFor(markers[index]), axis.getCentreY()}),
                   juce::Justification::centred);
    }
    g.setColour(kAxis);
    g.drawHorizontalLine(juce::roundToInt(yFor(0.0f)), area.getX(), area.getRight());
    // Analog prototype of what the audio runs: low-pass plus a little band-pass.
    const float trim = 20.0f * std::log10(0.62f * std::sqrt(5.0f / q));
    auto curve = curveThrough(area, kCurvePoints, [&](float t) {
        const float hz = 100.0f * std::pow(100.0f, t);
        const std::complex<float> s(0.0f, hz / peakHz);
        const std::complex<float> denominator = s * s + s / q + 1.0f;
        const std::complex<float> response = (1.0f + 0.35f * s) / denominator;
        return yFor(20.0f * std::log10(std::abs(response) + 1.0e-6f) + trim);
    });
    fillUnder(g, curve, area, colour(), _bypassed);
    strokeGlow(g, curve, colour(), 1.5f, _bypassed);
    // The treadle: a bar under the graph from heel to toe.
    auto treadle = area.removeFromBottom(5.0f).withTrimmedLeft(xFor(model.low) - area.getX()).withRight(xFor(model.high));
    g.setColour(kAxis);
    g.fillRoundedRectangle(treadle, 2.0f);
    g.setColour(colour().withAlpha(_bypassed ? 0.4f : 1.0f));
    g.fillEllipse(juce::Rectangle<float>(9.0f, 9.0f).withCentre({xFor(peakHz), treadle.getCentreY()}));
}

// Output against pedal travel: the taper, the floor and where the pedal is.
void FxVisualDisplay::paintVolume(juce::Graphics& g, juce::Rectangle<float> area) const {
    FxDsp::VolumeSettings settings;
    settings.level = get("volLevel", 100.0f);
    settings.taper = (int)get("volTaper", 0.0f);
    settings.minimum = get("volMin", 0.0f);
    const float gain = FxDsp::VolumePedal::gainFor(settings);
    caption(g, area.removeFromTop(12.0f), tr("Volume"), gain <= 1.0e-5f ? juce::String("-inf dB") : juce::String(gainToDb(gain), 1) + " dB");
    area.removeFromTop(4.0f);
    constexpr float floorDb = -60.0f;
    auto yFor = [&](float g2) { return area.getBottom() - area.getHeight() * juce::jlimit(0.0f, 1.0f, (gainToDb(g2) - floorDb) / -floorDb); };
    g.setColour(kGrid);
    for (float db : {-12.0f, -24.0f, -36.0f, -48.0f}) {
        g.drawHorizontalLine(juce::roundToInt(area.getBottom() - area.getHeight() * (db - floorDb) / -floorDb), area.getX(), area.getRight());
    }
    for (float travel : {0.25f, 0.5f, 0.75f}) {
        g.drawVerticalLine(juce::roundToInt(area.getX() + area.getWidth() * travel), area.getY(), area.getBottom());
    }
    auto curve = curveThrough(area, kCurvePoints, [&](float t) {
        auto at = settings;
        at.level = t * 100.0f;
        return yFor(FxDsp::VolumePedal::gainFor(at));
    });
    fillUnder(g, curve, area, colour(), _bypassed);
    strokeGlow(g, curve, colour(), 1.5f, _bypassed);
    const auto dot = juce::Point<float>(area.getX() + area.getWidth() * juce::jlimit(0.0f, 1.0f, settings.level * 0.01f), yFor(gain));
    g.setColour(ProfilerStyle::Colors::lightestGrey.withAlpha(_bypassed ? 0.4f : 1.0f));
    g.fillEllipse(juce::Rectangle<float>(10.0f, 10.0f).withCentre(dot));
}

// Where the signal sits between the speakers, how wide, and at what gain.
void FxVisualDisplay::paintUtility(juce::Graphics& g, juce::Rectangle<float> area) const {
    const float gainDb = get("utlGain", 0.0f);
    const float pan = juce::jlimit(-100.0f, 100.0f, get("utlPan", 0.0f)) * 0.01f;
    const bool mono = get("utlMono", 0.0f) > 0.5f;
    const float width = mono ? 0.0f : juce::jlimit(0.0f, 2.0f, get("utlWidth", 100.0f) * 0.01f);
    const int invert = (int)get("utlInvert", 0.0f);
    caption(g, area.removeFromTop(12.0f), mono ? tr("Mono") : tr("Width") + " " + juce::String(juce::roundToInt(width * 100.0f)) + " %",
            (gainDb >= 0.0f ? "+" : "") + juce::String(gainDb, 1) + " dB");
    area.removeFromTop(4.0f);
    // A half circle seen from the listener: left speaker, centre, right speaker.
    const auto centre = juce::Point<float>(area.getCentreX(), area.getBottom() - 4.0f);
    const float radius = juce::jmin(area.getWidth() * 0.45f, area.getHeight() - 8.0f);
    juce::Path arc;
    arc.addCentredArc(centre.x, centre.y, radius, radius, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
    g.setColour(kAxis);
    g.strokePath(arc, juce::PathStrokeType(1.0f));
    g.setFont(ProfilerStyle::Fonts::micro());
    g.setColour(ProfilerStyle::Colors::textMuted);
    g.drawText(invert == 1 || invert == 3 ? "L  -" : "L", juce::Rectangle<float>(30.0f, 12.0f).withCentre({centre.x - radius, centre.y - 8.0f}), juce::Justification::centred);
    g.drawText(invert == 2 || invert == 3 ? "R  -" : "R", juce::Rectangle<float>(30.0f, 12.0f).withCentre({centre.x + radius, centre.y - 8.0f}), juce::Justification::centred);
    // The image: centred on the pan, spread by the width.
    const float spread = 0.5f * width;
    const float from = juce::jlimit(-1.0f, 1.0f, pan - spread);
    const float to = juce::jlimit(-1.0f, 1.0f, pan + spread);
    const float level = juce::jlimit(0.15f, 1.0f, (gainDb + 24.0f) / 48.0f + 0.25f);
    juce::Path image;
    const float inner = radius * (1.0f - 0.55f * level);
    image.addCentredArc(centre.x, centre.y, radius - 2.0f, radius - 2.0f, 0.0f, from * juce::MathConstants<float>::halfPi,
                        juce::jmax(from + 0.02f, to) * juce::MathConstants<float>::halfPi, true);
    image.addCentredArc(centre.x, centre.y, inner, inner, 0.0f, juce::jmax(from + 0.02f, to) * juce::MathConstants<float>::halfPi,
                        from * juce::MathConstants<float>::halfPi, false);
    image.closeSubPath();
    g.setColour(colour().withAlpha(_bypassed ? 0.1f : 0.3f));
    g.fillPath(image);
    g.setColour(colour().withAlpha(_bypassed ? 0.35f : 0.95f));
    g.strokePath(image, juce::PathStrokeType(1.3f));
    const float angle = pan * juce::MathConstants<float>::halfPi;
    g.drawLine(centre.x, centre.y, centre.x + std::sin(angle) * radius, centre.y - std::cos(angle) * radius, 1.0f);
}

// One dot per beat of the bar; the one sounding lights up, the first is the accent.
void FxVisualDisplay::paintMetronome(juce::Graphics& g, juce::Rectangle<float> area) const {
    const int beats = juce::jlimit(1, 12, juce::roundToInt(get("metBeats", 4.0f)));
    const float bpm = juce::jlimit(40.0f, 300.0f, get("tempo", 120.0f));
    caption(g, area.removeFromTop(12.0f), tr("Bar"), juce::String(beats) + " " + tr("Beats").toLowerCase());
    const int beat = _levelDb > -79.0f ? juce::jlimit(0, beats - 1, juce::roundToInt(_levelDb)) : 0;
    const float phase = juce::jlimit(0.0f, 1.0f, _reductionDb);
    auto numbers = area.removeFromTop(area.getHeight() * 0.55f);
    g.setFont(ProfilerStyle::Fonts::bold(juce::jmin(46.0f, numbers.getHeight() * 0.8f)));
    g.setColour(ProfilerStyle::Colors::lightestGrey.withAlpha(_bypassed ? 0.4f : 1.0f));
    g.drawText(juce::String(bpm, bpm < 100.0f ? 1 : 0) + " " + tr("BPM"), numbers, juce::Justification::centred);
    const float size = juce::jmin(area.getHeight() * 0.6f, area.getWidth() / (float)(beats * 2));
    const float gap = (area.getWidth() - size * (float)beats) / (float)(beats + 1);
    const bool accent = get("metAccent", 1.0f) > 0.5f;
    for (int index = 0; index < beats; ++index) {
        auto dot = juce::Rectangle<float>(size, size).withPosition(area.getX() + gap + (float)index * (size + gap), area.getCentreY() - size * 0.5f);
        const bool lit = index == beat && !_bypassed;
        const auto tone = index == 0 && accent ? ProfilerStyle::Colors::rigLooper : colour();
        if (lit) {
            const float glow = 1.0f - phase;
            g.setColour(tone.withAlpha(0.25f * glow));
            g.fillEllipse(dot.expanded(size * 0.35f * glow));
            g.setColour(tone.withAlpha(0.55f + 0.45f * glow));
            g.fillEllipse(dot);
        } else {
            g.setColour(tone.withAlpha(0.35f));
            g.drawEllipse(dot.reduced(1.0f), 1.4f);
        }
    }
}

// The loop as a waveform, the play head on it, the state and the time.
void FxVisualDisplay::paintLooper(juce::Graphics& g, juce::Rectangle<float> area) const {
    using State = FxDsp::LooperState;
    const char* names[] = {"Empty", "Recording", "Playing", "Overdubbing", "Stopped"};
    const auto state = _looper.state;
    caption(g, area.removeFromTop(12.0f), tr(names[juce::jlimit(0, 4, (int)state)]),
            tr("{0} s of {1} s", {juce::String(_looper.lengthSeconds, 1), juce::String(juce::roundToInt(_looper.maxSeconds))}));
    area.removeFromTop(4.0f);
    const auto recording = juce::Colour(0xffEF4444);
    const auto tone = state == State::Recording || state == State::Overdubbing ? recording : colour();
    if (state == State::Empty) {
        g.setFont(ProfilerStyle::Fonts::control());
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText(tr("Press Record to start a loop"), area, juce::Justification::centred);
        return;
    }
    g.setColour(kAxis);
    g.drawHorizontalLine(juce::roundToInt(area.getCentreY()), area.getX(), area.getRight());
    const auto& peaks = _looper.overview;
    const float bins = (float)peaks.size();
    float loudest = 0.05f;
    for (auto peak : peaks) {
        loudest = juce::jmax(loudest, peak);
    }
    const float barWidth = area.getWidth() / bins;
    // While recording the picture grows against the time recorded so far.
    for (size_t bin = 0; bin < peaks.size(); ++bin) {
        const float h = area.getHeight() * 0.48f * juce::jlimit(0.0f, 1.0f, peaks[bin] / loudest);
        const float x = area.getX() + barWidth * (float)bin;
        const bool played = state != State::Recording && (float)bin / bins <= _looper.position;
        g.setColour(tone.withAlpha(_bypassed ? 0.25f : (played ? 0.95f : 0.55f)));
        g.fillRect(juce::Rectangle<float>(juce::jmax(1.0f, barWidth - 1.0f), juce::jmax(1.0f, 2.0f * h)).withCentre({x + barWidth * 0.5f, area.getCentreY()}));
    }
    if (state != State::Recording) {
        const float x = area.getX() + area.getWidth() * _looper.position;
        g.setColour(ProfilerStyle::Colors::lightestGrey.withAlpha(state == State::Stopped ? 0.4f : 1.0f));
        g.drawLine(x, area.getY(), x, area.getBottom(), 1.5f);
    }
}

// The signal going out to the pedals and what comes back, with the blend between dry and return.
void FxVisualDisplay::paintFxLoop(juce::Graphics& g, juce::Rectangle<float> area) const {
    const bool connected = _reductionDb > -79.5f;
    caption(g, area.removeFromTop(12.0f), tr("FX Loop"), connected ? tr("Return connected") : tr("No return: the dry signal passes"));
    area.removeFromTop(8.0f);
    auto meter = [&](juce::Rectangle<float> row, const juce::String& name, float db, bool live) {
        g.setFont(ProfilerStyle::Fonts::micro());
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText(upperText(name), row.removeFromLeft(70.0f), juce::Justification::centredLeft);
        auto value = row.removeFromRight(60.0f);
        auto bar = row.withSizeKeepingCentre(row.getWidth(), juce::jmin(14.0f, row.getHeight()));
        g.setColour(kGrid);
        g.fillRoundedRectangle(bar, 3.0f);
        const float fill = live ? juce::jlimit(0.0f, 1.0f, (db + 60.0f) / 60.0f) : 0.0f;
        g.setColour((db > -1.0f ? juce::Colour(0xffEF4444) : colour()).withAlpha(_bypassed ? 0.35f : 0.95f));
        g.fillRoundedRectangle(bar.withWidth(bar.getWidth() * fill), 3.0f);
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText(live && db > -79.0f ? juce::String(db, 1) + " dB" : juce::String("-"), value, juce::Justification::centredRight);
    };
    const float rowHeight = juce::jmin(34.0f, area.getHeight() / 3.0f);
    meter(area.removeFromTop(rowHeight), tr("Send"), _levelDb, !_bypassed);
    area.removeFromTop(6.0f);
    meter(area.removeFromTop(rowHeight), tr("Return"), _reductionDb, connected && !_bypassed);
    area.removeFromTop(10.0f);
    // The blend: all return (in series) or part dry (in parallel).
    const float mix = juce::jlimit(0.0f, 100.0f, get("fxlMix", 100.0f));
    g.setFont(ProfilerStyle::Fonts::micro());
    g.setColour(ProfilerStyle::Colors::textMuted);
    g.drawText(mix >= 99.5f ? tr("In series: everything goes through the pedals") : tr("In parallel: {0} % return", {juce::String(juce::roundToInt(mix))}),
               area.removeFromTop(14.0f), juce::Justification::centredLeft);
}
