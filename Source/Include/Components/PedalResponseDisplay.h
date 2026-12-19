#pragma once

#include <JuceHeader.h>

#include <array>

#include "Fx/PedalDrive.h"

// What a drive pedal does, drawn from the pedal itself: one cycle of a guitar-level
// 110 Hz note before and after (the clipping shape, lopsided for germanium), and the
// tone curve at a whisper, before the clipping takes over (the mid hump, the scoop).
// A private copy of the circuit is run each time a setting changes.
class PedalResponseDisplay : public juce::Component {
   public:
    PedalResponseDisplay();

    void setSettings(int model, float drive, float tone, bool bypassed);
    void paint(juce::Graphics& g) override;

    static constexpr int kWavePoints = 160;
    static constexpr int kCurvePoints = 160;

   private:
    void analyse();
    void paintWave(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintCurve(juce::Graphics& g, juce::Rectangle<float> area) const;

    PedalDrive _probe;
    int _model = -1;
    float _drive = -1.0f;
    float _tone = -1.0f;
    bool _bypassed = false;
    std::array<float, kWavePoints> _input{};
    std::array<float, kWavePoints> _output{};
    std::array<float, kCurvePoints> _curveDb{};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PedalResponseDisplay)
};
