#include "Components/PedalResponseDisplay.h"

#include <cmath>
#include <vector>

#include "Localisation.h"
#include "Stylesheet.h"

namespace {
constexpr double kRate = 48000.0;
constexpr float kLowHz = 40.0f;
constexpr float kHighHz = 12000.0f;
constexpr float kFloorDb = -30.0f;

float hzAt(int point) {
    const float t = (float)point / (float)(PedalResponseDisplay::kCurvePoints - 1);
    return kLowHz * std::pow(kHighHz / kLowHz, t);
}
}  // namespace

PedalResponseDisplay::PedalResponseDisplay() {
    _probe.prepare(kRate, 512);
    setInterceptsMouseClicks(false, false);
}

void PedalResponseDisplay::setSettings(int model, float drive, float tone, bool bypassed) {
    const bool changed = model != _model || std::abs(drive - _drive) > 0.01f || std::abs(tone - _tone) > 0.05f;
    _bypassed = bypassed;
    if (changed) {
        _model = model;
        _drive = drive;
        _tone = tone;
        analyse();
    }
    repaint();
}

void PedalResponseDisplay::analyse() {
    // One cycle of a 110 Hz note at guitar level, after the circuit has settled. The
    // period is a whole number of samples so the cycle shown starts at phase zero.
    constexpr int cycle = 436;
    std::vector<float> wave((size_t)cycle * 12);
    for (size_t index = 0; index < wave.size(); ++index) {
        wave[index] = (float)(0.25 * std::sin(juce::MathConstants<double>::twoPi * (double)(index % cycle) / cycle));
    }
    _probe.reset();
    for (int offset = 0; offset < (int)wave.size(); offset += 256) {
        _probe.process(wave.data() + offset, juce::jmin(256, (int)wave.size() - offset), _model, _drive, _tone, 0.0f);
    }
    const int start = cycle * 10;
    // Filters shift the phase; turn the cycle so its fundamental lines up with the
    // input, which leaves only the shape of the clipping to read.
    double re = 0.0;
    double im = 0.0;
    for (int index = 0; index < cycle; ++index) {
        const double phase = juce::MathConstants<double>::twoPi * index / cycle;
        re += wave[(size_t)(start + index)] * std::cos(phase);
        im += wave[(size_t)(start + index)] * std::sin(phase);
    }
    const double lag = std::atan2(-re, im) / juce::MathConstants<double>::twoPi * cycle;
    const int shift = (int)std::lround(lag) % cycle;
    float peak = 1.0e-6f;
    for (int point = 0; point < kWavePoints; ++point) {
        const int index = start + ((point * cycle / kWavePoints + shift) % cycle + cycle) % cycle;
        _output[(size_t)point] = wave[(size_t)index];
        _input[(size_t)point] = (float)std::sin(juce::MathConstants<double>::twoPi * (double)point / kWavePoints);
        peak = juce::jmax(peak, std::abs(_output[(size_t)point]));
    }
    for (auto& value : _output) {
        value /= peak;
    }

    // Tone curve: an impulse at a whisper, so the circuit stays nearly linear.
    constexpr int size = 8192;
    // -100 dBFS: even the Muff's two gain stages stay far from their diodes.
    constexpr float whisper = 1.0e-5f;
    std::vector<float> impulse((size_t)size * 2, 0.0f);
    _probe.reset();
    // Let the circuit settle first (bias, smoothing), so only the impulse is measured.
    for (int offset = 0; offset < size; offset += 256) {
        _probe.process(impulse.data() + offset, 256, _model, _drive, _tone, 0.0f);
    }
    std::fill(impulse.begin(), impulse.end(), 0.0f);
    impulse[0] = whisper;
    for (int offset = 0; offset < size; offset += 256) {
        _probe.process(impulse.data() + offset, 256, _model, _drive, _tone, 0.0f);
    }
    juce::dsp::FFT fft(13);
    fft.performFrequencyOnlyForwardTransform(impulse.data());
    float top = -200.0f;
    for (int point = 0; point < kCurvePoints; ++point) {
        const float bin = hzAt(point) * (float)size / (float)kRate;
        const int k = juce::jlimit(1, size / 2 - 2, (int)bin);
        const float t = bin - (float)k;
        const float magnitude = impulse[(size_t)k] * (1.0f - t) + impulse[(size_t)k + 1] * t;
        _curveDb[(size_t)point] = juce::Decibels::gainToDecibels(magnitude / whisper, -120.0f);
        top = juce::jmax(top, _curveDb[(size_t)point]);
    }
    // Shape, not loudness: the loudest band sits on the top line.
    for (auto& value : _curveDb) {
        value = juce::jmax(kFloorDb, value - top);
    }
    _probe.reset();
}

void PedalResponseDisplay::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds().toFloat();
    g.setColour(juce::Colour(0xff08080A));
    g.fillRoundedRectangle(bounds, 5.0f);
    g.setColour(juce::Colour(0xff2A2A32));
    g.drawRoundedRectangle(bounds.reduced(0.5f), 5.0f, 1.0f);
    if (_model < 0) {
        return;
    }
    auto area = bounds.reduced(8.0f);
    auto left = area.removeFromLeft(area.getWidth() * 0.38f);
    area.removeFromLeft(8.0f);
    paintWave(g, left);
    paintCurve(g, area);
}

void PedalResponseDisplay::paintWave(juce::Graphics& g, juce::Rectangle<float> area) const {
    g.setFont(ProfilerStyle::Fonts::micro());
    g.setColour(ProfilerStyle::Colors::textMuted);
    g.drawText(upperText(tr("Waveform")), area.removeFromTop(12.0f), juce::Justification::centredLeft);
    area.removeFromTop(4.0f);
    g.setColour(juce::Colour(0xff16161C));
    g.drawHorizontalLine(juce::roundToInt(area.getCentreY()), area.getX(), area.getRight());
    auto pathFor = [&](const std::array<float, kWavePoints>& values) {
        juce::Path path;
        for (int point = 0; point < kWavePoints; ++point) {
            const float x = area.getX() + area.getWidth() * (float)point / (float)(kWavePoints - 1);
            const float y = area.getCentreY() - values[(size_t)point] * area.getHeight() * 0.45f;
            if (point == 0) {
                path.startNewSubPath(x, y);
            } else {
                path.lineTo(x, y);
            }
        }
        return path;
    };
    const auto colour = ProfilerStyle::Colors::rigPedal;
    g.setColour(ProfilerStyle::Colors::lighterGrey);
    g.strokePath(pathFor(_input), juce::PathStrokeType(1.0f));
    g.setColour(colour.withAlpha(_bypassed ? 0.3f : 0.25f));
    g.strokePath(pathFor(_output), juce::PathStrokeType(4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(colour.withAlpha(_bypassed ? 0.35f : 0.96f));
    g.strokePath(pathFor(_output), juce::PathStrokeType(1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void PedalResponseDisplay::paintCurve(juce::Graphics& g, juce::Rectangle<float> area) const {
    g.setFont(ProfilerStyle::Fonts::micro());
    g.setColour(ProfilerStyle::Colors::textMuted);
    g.drawText(upperText(tr("Tone curve")), area.removeFromTop(12.0f), juce::Justification::centredLeft);
    area.removeFromTop(4.0f);
    auto labels = area.removeFromBottom(12.0f);
    auto xFor = [&](float hz) { return area.getX() + area.getWidth() * std::log(hz / kLowHz) / std::log(kHighHz / kLowHz); };
    auto yFor = [&](float db) { return area.getY() + area.getHeight() * (db / kFloorDb); };

    g.setColour(juce::Colour(0xff16161C));
    for (float db : {-6.0f, -12.0f, -18.0f, -24.0f}) {
        g.drawHorizontalLine(juce::roundToInt(yFor(db)), area.getX(), area.getRight());
    }
    const float markers[] = {100.0f, 1000.0f, 10000.0f};
    const char* names[] = {"100", "1k", "10k"};
    for (int index = 0; index < 3; ++index) {
        const float x = xFor(markers[index]);
        g.setColour(juce::Colour(0xff16161C));
        g.drawVerticalLine(juce::roundToInt(x), area.getY(), area.getBottom());
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText(names[index], juce::Rectangle<float>(30.0f, labels.getHeight()).withCentre({x, labels.getCentreY()}), juce::Justification::centred);
    }

    juce::Path curve;
    juce::Path fill;
    fill.startNewSubPath(area.getX(), area.getBottom());
    for (int point = 0; point < kCurvePoints; ++point) {
        const float x = xFor(hzAt(point));
        const float y = yFor(_curveDb[(size_t)point]);
        if (point == 0) {
            curve.startNewSubPath(x, y);
        } else {
            curve.lineTo(x, y);
        }
        fill.lineTo(x, y);
    }
    fill.lineTo(area.getRight(), area.getBottom());
    fill.closeSubPath();
    const auto colour = ProfilerStyle::Colors::rigPedal;
    juce::Graphics::ScopedSaveState clip(g);
    g.reduceClipRegion(area.toNearestInt());
    g.setGradientFill(juce::ColourGradient(colour.withAlpha(_bypassed ? 0.04f : 0.22f), area.getCentreX(), area.getY(),
                                           colour.withAlpha(0.0f), area.getCentreX(), area.getBottom(), false));
    g.fillPath(fill);
    g.setColour(colour.withAlpha(_bypassed ? 0.32f : 0.96f));
    g.strokePath(curve, juce::PathStrokeType(1.4f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
}
