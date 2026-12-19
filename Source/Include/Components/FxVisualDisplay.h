#pragma once

#include <JuceHeader.h>

#include <array>
#include <functional>

#include "Fx/LooperTypes.h"
#include "SignalChainLayout.h"

// One picture per effect, drawn from its settings and, for dynamics, from live
// meters: the echoes of a delay in time, the decay of a reverb, the sweep of a
// modulation, the response curve of an EQ, the transfer curve of a compressor or
// gate with the signal moving on it, and the interval of a pitch effect.
class FxVisualDisplay : public juce::Component {
   public:
    using Reader = std::function<float(const char* id, float fallback)>;

    FxVisualDisplay();

    // Nothing is drawn for a stage without a picture (the tuner has its own display).
    static bool hasVisual(SignalChain::Stage stage) noexcept;

    void setStage(SignalChain::Stage stage, Reader reader);
    void setMeter(float levelDb, float reductionDb);
    // Seconds since an arbitrary start, to animate modulation without the audio clock.
    void setClock(double seconds);
    void setBypassed(bool bypassed);
    void setLooper(const FxDsp::LooperSnapshot& snapshot);
    void paint(juce::Graphics& g) override;

    static constexpr int kCurvePoints = 200;

   private:
    void paintDelay(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintReverb(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintModulation(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintDynamics(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintEq(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintPitch(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintTremolo(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintWah(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintVolume(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintUtility(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintMetronome(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintLooper(juce::Graphics& g, juce::Rectangle<float> area) const;
    void paintFxLoop(juce::Graphics& g, juce::Rectangle<float> area) const;
    void computeEqCurve() const;
    float get(const char* id, float fallback) const;
    juce::Colour colour() const;

    SignalChain::Stage _stage = SignalChain::Stage::Empty;
    Reader _reader;
    float _levelDb = -80.0f;
    float _reductionDb = 0.0f;
    double _clock = 0.0;
    bool _bypassed = false;
    FxDsp::LooperSnapshot _looper;
    mutable std::array<float, kCurvePoints> _eqDb{};
    mutable std::array<float, 16> _eqKey{};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FxVisualDisplay)
};
