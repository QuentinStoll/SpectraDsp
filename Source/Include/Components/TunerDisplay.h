#pragma once

#include <JuceHeader.h>

#include "Fx/TunerSnapshot.h"

// Stage tuner readout, drawn to be read from a few metres away: one large note
// name, a cents meter with flat and sharp arrows, a strobe band for the last
// cent, and one bar per string in poly mode. Green means in tune (within 1 cent).
class TunerDisplay : public juce::Component {
   public:
    TunerDisplay() = default;

    void setSnapshot(const Fx::TunerSnapshot& snapshot);
    void paint(juce::Graphics& g) override;

    static juce::String noteName(int midi);
    static constexpr float kInTuneCents = 1.0f;

   private:
    void paintMono(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintPoly(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintMeter(juce::Graphics& g, juce::Rectangle<float> area, float cents, bool active) const;
    void paintStrobe(juce::Graphics& g, juce::Rectangle<float> area, bool active) const;
    void paintHeader(juce::Graphics& g, juce::Rectangle<float> area) const;

    Fx::TunerSnapshot _snapshot{};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TunerDisplay)
};
