#pragma once

#include <atomic>
#include <cstddef>
#include <memory>
#include <string>

class SpectraNeuralModel;

// Clear-model amp engine. The on-disk JSON stays intact; this type only owns the
// realtime instance and the sample-rate adapter around it.
class SpectraAmp {
   public:
    static constexpr std::size_t kMaxModelBytes = 32u * 1024u * 1024u;

    enum class LoadStatus {
        NotNeural,
        Loaded,
        Invalid
    };

    // Network size for a packed SlimmableContainer. Auto times the heavy size off
    // the audio thread and keeps it only when it stays under about 25 % of one core.
    enum class Quality {
        Auto = 1,
        Full = 2,
        Light = 3
    };

    SpectraAmp();
    ~SpectraAmp();

    SpectraAmp(const SpectraAmp&) = delete;
    SpectraAmp& operator=(const SpectraAmp&) = delete;

    LoadStatus load(const void* data, std::size_t size);
    void clear();
    void prepare(double sampleRate, int maxBlockSize);
    void setInstanceCount(int count);
    void setQuality(Quality quality);
    Quality quality() const noexcept { return _quality; }

    // Audio thread. Writes numSamples wet frames. False leaves the caller on the dry signal.
    bool render(int instance, const float* input, float* wet, int numSamples) noexcept;

    int latencySamples() const noexcept;
    bool isLoaded() const noexcept;

    // Level match: scales the wet signal so that models of different loudness play at the same
    // level, to NAM's -18 dB target. It only acts on a model that stores its loudness and has no
    // output calibration. Safe to call from the audio thread.
    void setLevelMatch(bool enabled) noexcept { _levelMatch.store(enabled, std::memory_order_relaxed); }

   private:
    struct Engine;
    struct Instance;

    struct SizeCache {
        bool valid = false;
        Quality quality = Quality::Auto;
        double resetRate = 0.0;
        int modelBlock = 0;
        int instanceCount = 0;
        int size = 0;
    };

    std::unique_ptr<Engine> build(int instanceCount) const;
    void configure(Engine& engine) const;
    int chooseSize(SpectraNeuralModel& model, double resetRate, int modelBlock, int instanceCount) const;
    bool publish(std::unique_ptr<Engine> engine);
    void retire();
    bool renderEngine(Engine& engine, int instance, const float* input, float* wet, int numSamples) noexcept;

    std::string _source;
    double _hostRate = 0.0;
    int _maxBlock = 0;
    Quality _quality = Quality::Auto;

    std::unique_ptr<Engine> _owned[2]{};
    std::atomic<std::uint32_t> _readers[2]{};
    std::atomic<int> _active{-1};
    std::atomic<int> _latency{0};
    std::atomic<bool> _levelMatch{true};

    mutable SizeCache _sizeCache{};
};
