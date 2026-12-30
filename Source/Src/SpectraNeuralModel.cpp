#include "SpectraNeuralModel.h"

#include <NAM/get_dsp.h>
#include <NAM/slimmable.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <limits>
#include <utility>
#include <vector>

struct SpectraNeuralModel::Impl {
    std::unique_ptr<nam::DSP> model;
    std::string source;
    double expectedRate = -1.0;
    bool arbitraryRate = false;
};

SpectraNeuralModel::SpectraNeuralModel() = default;

SpectraNeuralModel::~SpectraNeuralModel() = default;

SpectraNeuralModel::LoadStatus SpectraNeuralModel::load(const std::string& json, std::unique_ptr<SpectraNeuralModel>& out) {
    out.reset();

    nlohmann::json parsed;
    try {
        parsed = nlohmann::json::parse(json);
    } catch (const std::exception&) {
        return LoadStatus::NotNeural;
    }

    if (!parsed.is_object() || !parsed.contains("architecture") || !parsed["architecture"].is_string()) {
        return LoadStatus::NotNeural;
    }

    try {
        if (parsed.contains("sample_rate")) {
            const auto rate = parsed.at("sample_rate").get<double>();
            if (!(rate >= 8000.0 && rate <= 384000.0)) {
                return LoadStatus::Invalid;
            }
        }
        const auto validWeights = [](const nlohmann::json& weights) {
            return weights.is_array() && std::all_of(weights.begin(), weights.end(), [](const auto& weight) {
                       return weight.is_number() && std::abs(weight.template get<double>()) <= std::numeric_limits<float>::max();
                   });
        };
        if (!validWeights(parsed.at("weights"))) {
            return LoadStatus::Invalid;
        }
        if (parsed.at("architecture") == "SlimmableContainer") {
            for (const auto& entry : parsed.at("config").at("submodels")) {
                const auto& nested = entry.at("model").at("weights");
                if (nested.empty() || !validWeights(nested)) {
                    return LoadStatus::Invalid;
                }
            }
        }

        nam::DspLoadOptions options;
        // Skip the constructor prewarm: Reset below runs it once the host rate and
        // block size are known, still off the audio thread.
        options.prewarm = false;
        auto model = nam::get_dsp(parsed, options);
        if (model == nullptr) {
            return LoadStatus::Invalid;
        }

        // Start on the lightest network. SpectraAmp may move to a heavier size after
        // it times the CPU, still off the audio thread.
        if (auto* slimmable = dynamic_cast<nam::SlimmableModel*>(model.get())) {
            slimmable->SetSlimmableSize(0.0);
        }

        auto loaded = std::unique_ptr<SpectraNeuralModel>(new SpectraNeuralModel());
        loaded->_impl = std::make_unique<Impl>();
        loaded->_impl->expectedRate = model->GetExpectedSampleRate();
        loaded->_impl->arbitraryRate = model->SupportsArbitrarySampleRate();
        loaded->_impl->model = std::move(model);
        loaded->_impl->source = json;
        out = std::move(loaded);
        return LoadStatus::Loaded;
    } catch (const std::exception&) {
        return LoadStatus::Invalid;
    }
}

std::unique_ptr<SpectraNeuralModel> SpectraNeuralModel::clone() const {
    if (_impl == nullptr || _impl->source.empty()) {
        return nullptr;
    }

    std::unique_ptr<SpectraNeuralModel> copy;
    if (load(_impl->source, copy) != LoadStatus::Loaded) {
        return nullptr;
    }
    return copy;
}

double SpectraNeuralModel::expectedSampleRate() const {
    return _impl != nullptr ? _impl->expectedRate : -1.0;
}

bool SpectraNeuralModel::supportsArbitrarySampleRate() const {
    return _impl != nullptr && _impl->arbitraryRate;
}

bool SpectraNeuralModel::hasInputLevel() {
    return _impl != nullptr && _impl->model != nullptr && _impl->model->HasInputLevel();
}

bool SpectraNeuralModel::hasOutputLevel() {
    return _impl != nullptr && _impl->model != nullptr && _impl->model->HasOutputLevel();
}

double SpectraNeuralModel::inputLevelDbu() {
    return hasInputLevel() ? _impl->model->GetInputLevel() : 0.0;
}

double SpectraNeuralModel::outputLevelDbu() {
    return hasOutputLevel() ? _impl->model->GetOutputLevel() : 0.0;
}

bool SpectraNeuralModel::hasLoudness() {
    return _impl != nullptr && _impl->model != nullptr && _impl->model->HasLoudness();
}

double SpectraNeuralModel::loudnessDb() {
    return hasLoudness() ? _impl->model->GetLoudness() : 0.0;
}

int SpectraNeuralModel::sizeCount() const {
    if (_impl == nullptr || _impl->model == nullptr) {
        return 0;
    }
    if (auto* slimmable = dynamic_cast<nam::SlimmableModel*>(_impl->model.get())) {
        return static_cast<int>(slimmable->GetSlimmableSizeBreakpoints().size()) + 1;
    }
    return 1;
}

void SpectraNeuralModel::selectSize(int size) {
    if (_impl == nullptr || _impl->model == nullptr) {
        return;
    }
    auto* slimmable = dynamic_cast<nam::SlimmableModel*>(_impl->model.get());
    if (slimmable == nullptr) {
        return;
    }

    const auto breakpoints = slimmable->GetSlimmableSizeBreakpoints();
    const int count = static_cast<int>(breakpoints.size()) + 1;
    if (count <= 1) {
        return;
    }
    size = std::clamp(size, 0, count - 1);

    double value = 0.0;
    if (size == 0) {
        value = breakpoints.front() * 0.5;
    } else if (size >= count - 1) {
        value = (breakpoints.back() + 1.0) * 0.5;
    } else {
        value = (breakpoints[static_cast<std::size_t>(size - 1)] + breakpoints[static_cast<std::size_t>(size)]) * 0.5;
    }
    slimmable->SetSlimmableSize(value);
}

void SpectraNeuralModel::reset(double sampleRate, int maxBlock) {
    if (_impl != nullptr && _impl->model != nullptr) {
        _impl->model->SetPrewarmOnReset(true);
        _impl->model->Reset(sampleRate, maxBlock);
    }
}

void SpectraNeuralModel::process(float* input, float* output, int frames) {
    if (_impl == nullptr || _impl->model == nullptr || input == nullptr || output == nullptr || frames <= 0) {
        return;
    }

    float* inputs[] = {input};
    float* outputs[] = {output};
    _impl->model->process(inputs, outputs, frames);
}
