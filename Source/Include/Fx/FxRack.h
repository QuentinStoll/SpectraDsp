#pragma once

#include <JuceHeader.h>

#include <memory>

#include "Fx/LooperTypes.h"
#include "Fx/TunerSnapshot.h"
#include "SignalChainLayout.h"

namespace Fx {
class FxRack {
   public:
    explicit FxRack(juce::AudioProcessorValueTreeState& apvts);
    ~FxRack();

    void prepare(double sampleRate, int maxBlock);
    void reset();
    void setTempo(double bpm) noexcept;
    // Host transport position in quarter notes, when the host is playing; the metronome follows it.
    void setBeatPosition(bool valid, double beat) noexcept;
    // lane selects a private scratch set so two branches can run at once.
    // Calls that share a lane, or the same instance, must stay on one thread.
    void process(SignalChain::Stage stage,
                 int instance,
                 float* left,
                 float* right,
                 int numSamples,
                 bool enabled,
                 const float* monitorLeft = nullptr,
                 const float* monitorRight = nullptr,
                 int lane = 0);
    int latencySamplesFor(SignalChain::Stage stage) const;
    double tailSecondsFor(SignalChain::Stage stage) const;
    bool readTuner(TunerSnapshot& snapshot) const;
    // Compressors and the gate: detector level and gain reduction in dB, for the meters.
    // The wah gives its position (0..100) as the level, the metronome its beat and the phase in it.
    bool readMeter(SignalChain::Stage stage, float& levelDb, float& reductionDb) const;
    // Looper: allocate its memory once placed (message thread), send it commands, read it.
    void setLooperWanted(bool wanted);
    void looperCommand(FxDsp::LooperCommand command) noexcept;
    void looperCommandNow(FxDsp::LooperCommand command) noexcept;
    void readLooper(FxDsp::LooperSnapshot& snapshot) const noexcept;
    double tempo() const noexcept;
    // FX loop: where this block's send goes and its return comes from, block-relative.
    // A null return means nothing is plugged in: the loop block then passes the dry signal.
    void setFxLoopIo(float* sendLeft, float* sendRight, const float* returnLeft, const float* returnRight, int numSamples) noexcept;

   private:
    struct Impl;
    std::unique_ptr<Impl> _impl;
};
}  // namespace Fx
