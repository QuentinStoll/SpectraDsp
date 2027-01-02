#include "SpectraAmp.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <exception>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "SpectraNeuralModel.h"
#include "SpectraRateAdapter.h"

namespace {
constexpr std::size_t kMaxModelBytes = std::size_t{32} * 1024 * 1024;
// NAM's default "Input Calibration Level": a 0 dBFS peak sine is 12 dBu RMS.
constexpr double kReferenceDbu = 12.0;
// NAM's "Normalized" output mode: every model with a stored loudness plays at -18 dB.
constexpr double kTargetLoudnessDb = -18.0;
// Keep the heavy network only when one instance stays under this share of a core.
constexpr double kRealtimeBudget = 0.25;
constexpr int kProbeFrames = 512;
constexpr int kProbeRuns = 8;
constexpr auto kProbeDeadline = std::chrono::milliseconds(100);

float loudnessGain(bool hasLoudness, double loudnessDb, bool calibrated) {
    if (!hasLoudness || calibrated || !std::isfinite(loudnessDb)) {
        return 1.0f;
    }
    const float gain = std::pow(10.0f, static_cast<float>((kTargetLoudnessDb - loudnessDb) / 20.0));
    if (!std::isfinite(gain) || gain <= 0.0f) {
        return 1.0f;
    }
    return std::clamp(gain, 0.1f, 10.0f);
}

bool needsExternalResample(double modelRate, double hostRate, bool arbitraryRate) {
    if (arbitraryRate || !(modelRate > 0.0) || !(hostRate > 0.0)) {
        return false;
    }
    return std::abs(modelRate - hostRate) > 1.0;
}

float calibrationGain(bool present, double levelDbu, bool output) {
    if (!present || !std::isfinite(levelDbu)) {
        return 1.0f;
    }
    const double decibels = output ? levelDbu - kReferenceDbu : kReferenceDbu - levelDbu;
    const float gain = std::pow(10.0f, static_cast<float>(decibels / 20.0));
    if (!std::isfinite(gain) || gain <= 0.0f) {
        return 1.0f;
    }
    return std::clamp(gain, 1.0e-2f, 1.0e2f);
}

double measureRealtimeShare(SpectraNeuralModel& model, double rate, int maxBlock) {
    const int frames = std::min(kProbeFrames, std::max(1, maxBlock));
    std::vector<float> input(static_cast<std::size_t>(frames));
    std::vector<float> output(static_cast<std::size_t>(frames));
    std::mt19937 rng(0xC0FFEEu);
    std::uniform_real_distribution<float> noise(-1.0e-3f, 1.0e-3f);
    for (float& sample : input) {
        sample = noise(rng);
    }

    model.reset(rate, maxBlock);
    model.process(input.data(), output.data(), frames);
    model.process(input.data(), output.data(), frames);

    const auto started = std::chrono::steady_clock::now();
    model.process(input.data(), output.data(), frames);
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    const double audio = static_cast<double>(frames) / rate;
    if (!(audio > 0.0) || !(elapsed >= 0.0)) {
        return 1.0;
    }
    return elapsed / audio;
}
}  // namespace

struct SpectraAmp::Instance {
    std::unique_ptr<SpectraNeuralModel> model;
    SpectraRateAdapter adapter;
    std::vector<float> hostIn;
    std::vector<float> modelScratch;
    float inputGain = 1.0f;
    float outputGain = 1.0f;
    float matchGain = 1.0f;
    float matchApplied = 1.0f;
    bool ready = false;
};

struct SpectraAmp::Engine {
    std::vector<Instance> instances;
    double modelRate = -1.0;
    double hostRate = 0.0;
    int maxHostBlock = 0;
    int modelBlock = 0;
    int latency = 0;
    bool resample = false;
    bool arbitraryRate = false;
};

SpectraAmp::SpectraAmp() = default;

SpectraAmp::~SpectraAmp() {
    clear();
}

SpectraAmp::LoadStatus SpectraAmp::load(const void* data, std::size_t size) {
    if (data == nullptr || size == 0 || size > kMaxModelBytes) {
        return LoadStatus::Invalid;
    }

    std::string text(static_cast<const char*>(data), size);
    _source = std::move(text);
    _sizeCache.valid = false;
    std::unique_ptr<SpectraNeuralModel> probed;
    const auto status = SpectraNeuralModel::load(_source, probed);
    probed.reset();
    if (status == SpectraNeuralModel::LoadStatus::NotNeural) {
        _source.clear();
        return LoadStatus::NotNeural;
    }
    if (status != SpectraNeuralModel::LoadStatus::Loaded) {
        _source.clear();
        return LoadStatus::Invalid;
    }

    auto engine = build(1);
    if (engine == nullptr) {
        _source.clear();
        return LoadStatus::Invalid;
    }

    if (!publish(std::move(engine))) {
        if (!isLoaded()) {
            _source.clear();
        }
        return LoadStatus::Invalid;
    }
    return LoadStatus::Loaded;
}

void SpectraAmp::clear() {
    _source.clear();
    _sizeCache.valid = false;
    _active.store(-1, std::memory_order_release);
    _latency.store(0, std::memory_order_relaxed);

    const auto start = std::chrono::steady_clock::now();
    while ((std::chrono::steady_clock::now() - start) < std::chrono::milliseconds(1000)) {
        if (_readers[0].load(std::memory_order_acquire) == 0 && _readers[1].load(std::memory_order_acquire) == 0) {
            break;
        }
        std::this_thread::yield();
    }
    retire();
}

void SpectraAmp::prepare(double sampleRate, int maxBlockSize) {
    _hostRate = sampleRate;
    _maxBlock = std::max(1, maxBlockSize);

    const int slot = _active.load(std::memory_order_acquire);
    if (slot < 0 || _owned[slot] == nullptr) {
        _latency.store(0, std::memory_order_relaxed);
        return;
    }

    try {
        configure(*_owned[slot]);
    } catch (const std::exception&) {
        for (auto& instance : _owned[slot]->instances) {
            instance.ready = false;
        }
        _latency.store(0, std::memory_order_relaxed);
        return;
    }
    _latency.store(_owned[slot]->latency, std::memory_order_relaxed);
}

void SpectraAmp::setInstanceCount(int count) {
    if (_source.empty()) {
        return;
    }

    count = std::max(1, count);
    const int slot = _active.load(std::memory_order_acquire);
    if (slot >= 0 && _owned[slot] != nullptr && static_cast<int>(_owned[slot]->instances.size()) == count) {
        return;
    }

    _sizeCache.valid = false;
    auto engine = build(count);
    if (engine != nullptr) {
        publish(std::move(engine));
    }
}

void SpectraAmp::setQuality(Quality quality) {
    if (quality != Quality::Auto && quality != Quality::Full && quality != Quality::Light) {
        quality = Quality::Auto;
    }
    if (_quality == quality) {
        return;
    }
    _quality = quality;
    _sizeCache.valid = false;
    if (_source.empty()) {
        return;
    }

    const int slot = _active.load(std::memory_order_acquire);
    const int count = (slot >= 0 && _owned[slot] != nullptr)
                          ? std::max(1, static_cast<int>(_owned[slot]->instances.size()))
                          : 1;
    auto engine = build(count);
    if (engine != nullptr) {
        publish(std::move(engine));
    }
}

bool SpectraAmp::render(int instance, const float* input, float* wet, int numSamples) noexcept {
    if (input == nullptr || wet == nullptr || numSamples <= 0) {
        return false;
    }

    for (int attempt = 0; attempt < 2; ++attempt) {
        const int slot = _active.load(std::memory_order_acquire);
        if (slot < 0 || _owned[slot] == nullptr) {
            return false;
        }

        _readers[slot].fetch_add(1, std::memory_order_acq_rel);
        if (_active.load(std::memory_order_acquire) == slot) {
            const bool rendered = renderEngine(*_owned[slot], instance, input, wet, numSamples);
            _readers[slot].fetch_sub(1, std::memory_order_release);
            return rendered;
        }
        _readers[slot].fetch_sub(1, std::memory_order_release);
    }

    return false;
}

int SpectraAmp::latencySamples() const noexcept {
    return _latency.load(std::memory_order_relaxed);
}

bool SpectraAmp::isLoaded() const noexcept {
    return _active.load(std::memory_order_acquire) >= 0;
}

std::unique_ptr<SpectraAmp::Engine> SpectraAmp::build(int instanceCount) const {
    if (_source.empty() || instanceCount <= 0) {
        return nullptr;
    }

    std::unique_ptr<SpectraNeuralModel> prototype;
    const auto status = SpectraNeuralModel::load(_source, prototype);
    if (status != SpectraNeuralModel::LoadStatus::Loaded || prototype == nullptr) {
        return nullptr;
    }

    auto engine = std::make_unique<Engine>();
    engine->modelRate = prototype->expectedSampleRate();
    engine->arbitraryRate = prototype->supportsArbitrarySampleRate();
    engine->instances.resize(static_cast<std::size_t>(instanceCount));
    engine->instances.front().model = std::move(prototype);
    for (int index = 1; index < instanceCount; ++index) {
        engine->instances[static_cast<std::size_t>(index)].model = engine->instances.front().model->clone();
        if (engine->instances[static_cast<std::size_t>(index)].model == nullptr) {
            return nullptr;
        }
    }

    try {
        configure(*engine);
    } catch (const std::exception&) {
        return nullptr;
    }
    return engine;
}

int SpectraAmp::chooseSize(SpectraNeuralModel& model, double resetRate, int modelBlock, int instanceCount) const {
    const int sizes = model.sizeCount();
    if (sizes <= 1) {
        return 0;
    }

    if (_quality == Quality::Light) {
        return 0;
    }
    if (_quality == Quality::Full) {
        return sizes - 1;
    }

    if (_sizeCache.valid && _sizeCache.quality == _quality && _sizeCache.resetRate == resetRate &&
        _sizeCache.modelBlock == modelBlock && _sizeCache.instanceCount == instanceCount) {
        return std::clamp(_sizeCache.size, 0, sizes - 1);
    }

    const auto deadline = std::chrono::steady_clock::now() + kProbeDeadline;
    int chosen = 0;
    for (int size = sizes - 1; size >= 0; --size) {
        model.selectSize(size);
        double bestShare = 1.0e9;
        bool accepted = false;
        for (int run = 0; run < kProbeRuns; ++run) {
            if (std::chrono::steady_clock::now() >= deadline) {
                break;
            }
            bestShare = std::min(bestShare, measureRealtimeShare(model, resetRate, modelBlock));
            if (bestShare * static_cast<double>(instanceCount) <= kRealtimeBudget) {
                accepted = true;
                break;
            }
        }
        if (accepted) {
            chosen = size;
            break;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            chosen = 0;
            break;
        }
    }

    _sizeCache.valid = true;
    _sizeCache.quality = _quality;
    _sizeCache.resetRate = resetRate;
    _sizeCache.modelBlock = modelBlock;
    _sizeCache.instanceCount = instanceCount;
    _sizeCache.size = chosen;
    return chosen;
}

void SpectraAmp::configure(Engine& engine) const {
    const int hostBlock = std::max(1, _maxBlock);
    const bool resample = needsExternalResample(engine.modelRate, _hostRate, engine.arbitraryRate);
    const double ratio = resample ? engine.modelRate / _hostRate : 1.0;
    const double modelFrames = std::ceil(static_cast<double>(hostBlock) * ratio);
    if (!(modelFrames <= std::numeric_limits<int>::max() - 8)) {
        throw std::invalid_argument("Unsupported resampling block size");
    }
    engine.hostRate = _hostRate;
    engine.maxHostBlock = hostBlock;
    engine.resample = resample;
    engine.latency = 0;

    engine.modelBlock = engine.resample
                            ? static_cast<int>(modelFrames) + 8
                            : engine.maxHostBlock;
    engine.modelBlock = std::max(engine.modelBlock, 1);

    if (!(_hostRate > 0.0)) {
        return;
    }

    const double resetRate = engine.resample ? engine.modelRate : _hostRate;
    const int instanceCount = std::max(1, static_cast<int>(engine.instances.size()));
    int selectedSize = 0;
    bool sized = false;

    for (auto& instance : engine.instances) {
        if (instance.model == nullptr) {
            instance.ready = false;
            continue;
        }
        instance.ready = false;
        instance.inputGain = calibrationGain(instance.model->hasInputLevel(), instance.model->inputLevelDbu(), false);
        instance.outputGain = calibrationGain(instance.model->hasOutputLevel(), instance.model->outputLevelDbu(), true);
        instance.matchGain = loudnessGain(instance.model->hasLoudness(), instance.model->loudnessDb(),
                                          instance.model->hasOutputLevel());
        instance.matchApplied = 1.0f;
        if (engine.resample) {
            instance.adapter.prepare(engine.hostRate, engine.modelRate, engine.maxHostBlock);
            engine.modelBlock = std::max(engine.modelBlock, instance.adapter.maxCallbackFrames());
            engine.latency = instance.adapter.latencySamples();
        }
        if (!sized) {
            selectedSize = chooseSize(*instance.model, resetRate, engine.modelBlock, instanceCount);
            sized = true;
        }
        instance.model->selectSize(selectedSize);
        instance.model->reset(resetRate, engine.modelBlock);
        instance.hostIn.assign(static_cast<std::size_t>(engine.maxHostBlock), 0.0f);
        instance.modelScratch.assign(static_cast<std::size_t>(engine.modelBlock), 0.0f);
        instance.ready = true;
    }
}

bool SpectraAmp::publish(std::unique_ptr<Engine> engine) {
    if (engine == nullptr) {
        return false;
    }

    const int active = _active.load(std::memory_order_acquire);
    const int next = active < 0 ? 0 : 1 - active;
    const auto start = std::chrono::steady_clock::now();
    while (_readers[next].load(std::memory_order_acquire) != 0) {
        if ((std::chrono::steady_clock::now() - start) > std::chrono::milliseconds(1000)) {
            return false;
        }
        std::this_thread::yield();
    }

    const int latency = engine->latency;
    _owned[next] = std::move(engine);
    _latency.store(latency, std::memory_order_relaxed);
    _active.store(next, std::memory_order_release);
    retire();
    return true;
}

void SpectraAmp::retire() {
    const int active = _active.load(std::memory_order_acquire);
    for (int slot = 0; slot < 2; ++slot) {
        if (slot == active) {
            continue;
        }
        if (_readers[slot].load(std::memory_order_acquire) == 0) {
            _owned[slot].reset();
        }
    }
}

bool SpectraAmp::renderEngine(Engine& engine, int instance, const float* input, float* wet, int numSamples) noexcept {
    if (instance < 0 || instance >= static_cast<int>(engine.instances.size()) || engine.maxHostBlock <= 0) {
        return false;
    }

    auto& slot = engine.instances[static_cast<std::size_t>(instance)];
    if (!slot.ready || slot.model == nullptr) {
        return false;
    }

    const bool levelMatch = _levelMatch.load(std::memory_order_relaxed);
    // Ramp to the target over the block, so toggling the match or loading a model does not click.
    const auto applyLevelMatch = [](Instance& instance, bool enabled, float* samples, int frames) {
        const float target = enabled ? instance.matchGain : 1.0f;
        const float from = instance.matchApplied;
        if (from == 1.0f && target == 1.0f) {
            return;
        }
        const float step = (target - from) / static_cast<float>(std::max(1, frames));
        float gain = from;
        for (int frame = 0; frame < frames; ++frame) {
            gain += step;
            samples[frame] *= gain;
        }
        instance.matchApplied = target;
    };
    int offset = 0;
    while (offset < numSamples) {
        const int count = std::min(numSamples - offset, engine.maxHostBlock);
        const float* in = input + offset;
        float* out = wet + offset;
        try {
            if (!engine.resample) {
                std::memcpy(slot.hostIn.data(), in, sizeof(float) * static_cast<std::size_t>(count));
                for (int frame = 0; frame < count; ++frame) {
                    slot.hostIn[static_cast<std::size_t>(frame)] *= slot.inputGain;
                }
                slot.model->process(slot.hostIn.data(), out, count);
                for (int frame = 0; frame < count; ++frame) {
                    out[frame] *= slot.outputGain;
                }
            } else {
                const float inputGain = slot.inputGain;
                const float outputGain = slot.outputGain;
                slot.adapter.process(in, out, count, [&](const float* modelIn, float* modelOut, int frames) {
                    const int used = std::min(frames, static_cast<int>(slot.modelScratch.size()));
                    for (int frame = 0; frame < used; ++frame) {
                        slot.modelScratch[static_cast<std::size_t>(frame)] = modelIn[frame] * inputGain;
                    }
                    slot.model->process(slot.modelScratch.data(), modelOut, used);
                    for (int frame = 0; frame < used; ++frame) {
                        modelOut[frame] *= outputGain;
                    }
                });
            }
            applyLevelMatch(slot, levelMatch, out, count);
        } catch (const std::exception&) {
            return false;
        }
        offset += count;
    }

    return true;
}
