#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "PluginProcessor.h"

#define RTNEURAL_DEFAULT_STATIC 1
#define RTNEURAL_ENABLE_LSTM 1
#define RTNEURAL_ENABLE_GRU 1
#define RTNEURAL_ENABLE_DENSE 1

#include <RTNeural/RTNeural.h>

namespace {
constexpr float kParamEpsilon = 1.0e-5f;

template <typename T>
void swapAtomic(std::atomic<T>& left, std::atomic<T>& right) {
    const T value = left.load(std::memory_order_relaxed);
    left.store(right.load(std::memory_order_relaxed), std::memory_order_relaxed);
    right.store(value, std::memory_order_relaxed);
}

void retarget(std::atomic<int>& owner, int fromSlot, int toSlot) {
    const int value = owner.load(std::memory_order_relaxed);
    if (value == fromSlot) {
        owner.store(toSlot, std::memory_order_relaxed);
    } else if (value == toSlot) {
        owner.store(fromSlot, std::memory_order_relaxed);
    }
}

juce::String cleanId(juce::String id) {
    return id.replaceCharacters("~;", "  ").trim();
}

}  // namespace

int ProfilerAudioProcessor::firstChainSlot(SignalChain::Stage stage) const {
    const auto layout = getChainLayout();
    for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
        const int slot = SignalChain::chainSlotForMovableIndex(index);
        if (layout.atSlot(slot) == stage) {
            return slot;
        }
    }

    int visual = 0;
    for (const auto& fork : getForkGraph().forks) {
        for (int lane = 0; lane < fork.columnCount(); ++lane, ++visual) {
            if (fork.laneAt(lane) == stage) {
                return SignalChain::pathBSlotForIndex(visual);
            }
        }
    }
    return -1;
}

SignalChain::Stage ProfilerAudioProcessor::stageAtSlot(int slot) const {
    if (slot < 0) {
        return SignalChain::Stage::Empty;
    }
    if (SignalChain::isPathBSlot(slot)) {
        return SignalChain::forkLaneStage(getForkGraph(), SignalChain::pathBIndexForSlot(slot));
    }
    if (slot >= SignalChain::slotCount) {
        return SignalChain::Stage::Empty;
    }
    return getChainLayout().atSlot(slot);
}

int ProfilerAudioProcessor::liveSlot(SignalChain::Stage stage) const noexcept {
    switch (stage) {
        case SignalChain::Stage::Pedal:
            return _livePedal.load(std::memory_order_acquire);
        case SignalChain::Stage::Amp:
            return _liveAmp.load(std::memory_order_acquire);
        case SignalChain::Stage::Eq:
            return _liveEq.load(std::memory_order_acquire);
        case SignalChain::Stage::Cab:
            return _liveCab.load(std::memory_order_acquire);
        default:
            return -3;
    }
}

void ProfilerAudioProcessor::storeLiveSlot(SignalChain::Stage stage, int slot) noexcept {
    switch (stage) {
        case SignalChain::Stage::Pedal:
            _livePedal.store(slot, std::memory_order_release);
            break;
        case SignalChain::Stage::Amp:
            _liveAmp.store(slot, std::memory_order_release);
            break;
        case SignalChain::Stage::Eq:
            _liveEq.store(slot, std::memory_order_release);
            break;
        case SignalChain::Stage::Cab:
            _liveCab.store(slot, std::memory_order_release);
            break;
        default:
            break;
    }
}

int ProfilerAudioProcessor::implicitSlot(SignalChain::Stage stage) const {
    const int live = liveSlot(stage);
    if (live >= 0) {
        return live;
    }
    if (stage == SignalChain::Stage::Pedal && _pedalOwner.load(std::memory_order_relaxed) >= 0) {
        return _pedalOwner.load(std::memory_order_relaxed);
    }
    if (stage == SignalChain::Stage::Amp && _ampOwner.load(std::memory_order_relaxed) >= 0) {
        return _ampOwner.load(std::memory_order_relaxed);
    }
    if (stage == SignalChain::Stage::Cab && _cabOwner.load(std::memory_order_relaxed) >= 0) {
        return _cabOwner.load(std::memory_order_relaxed);
    }
    return firstChainSlot(stage);
}

bool ProfilerAudioProcessor::readsLiveSlot(SignalChain::Stage stage, int slot) const noexcept {
    const int live = liveSlot(stage);
    if (live == -2) {
        return false;
    }
    if (live >= 0) {
        return live == slot;
    }
    if (stage == SignalChain::Stage::Pedal) {
        const int owner = _pedalOwner.load(std::memory_order_relaxed);
        if (owner >= 0) {
            return owner == slot;
        }
    } else if (stage == SignalChain::Stage::Amp) {
        const int owner = _ampOwner.load(std::memory_order_relaxed);
        if (owner >= 0) {
            return owner == slot;
        }
    } else if (stage == SignalChain::Stage::Cab) {
        const int owner = _cabOwner.load(std::memory_order_relaxed);
        if (owner >= 0) {
            return owner == slot;
        }
    }
    return slot == firstChainSlot(stage);
}

bool ProfilerAudioProcessor::claimsSharedEngine(SignalChain::Stage stage, int slot) const {
    const int owner = stage == SignalChain::Stage::Pedal ? _pedalOwner.load(std::memory_order_relaxed)
                      : stage == SignalChain::Stage::Amp ? _ampOwner.load(std::memory_order_relaxed)
                      : stage == SignalChain::Stage::Cab ? _cabOwner.load(std::memory_order_relaxed)
                                                         : -1;
    if (stage != SignalChain::Stage::Pedal && stage != SignalChain::Stage::Amp && stage != SignalChain::Stage::Cab) {
        return false;
    }
    if (slot >= 0 && owner == slot) {
        return true;
    }
    if (owner >= 0) {
        return false;
    }
    if (slot < 0) {
        return true;
    }
    const int first = firstChainSlot(stage);
    return first < 0 || first == slot;
}

int ProfilerAudioProcessor::targetSlot(SignalChain::Stage stage) const {
    const int live = liveSlot(stage);
    if (live >= 0 && stageAtSlot(live) == stage) {
        return live;
    }
    return firstChainSlot(stage);
}

float ProfilerAudioProcessor::stageKnob(SignalChain::Stage stage,
                                        int slot,
                                        const std::atomic<float>* live,
                                        const std::atomic<float>& stored) const noexcept {
    if (readsLiveSlot(stage, slot)) {
        return getParameterValue(live, stored.load(std::memory_order_relaxed));
    }
    return stored.load(std::memory_order_relaxed);
}

void ProfilerAudioProcessor::assignParameter(const char* parameterId, float value) {
    auto* parameter = _apvts.getParameter(parameterId);
    if (parameter == nullptr) {
        return;
    }
    const auto normalised = parameter->convertTo0to1(value);
    if (std::abs(parameter->getValue() - normalised) < kParamEpsilon) {
        return;
    }
    parameter->setValueNotifyingHost(normalised);
}

void ProfilerAudioProcessor::resetPedalKnobs(int slot) {
    if (slot < 0 || slot >= kSlotPrograms) {
        return;
    }
    auto& audio = _slotAudio[static_cast<size_t>(slot)];
    audio.pedalDrive.store(4.0f, std::memory_order_relaxed);
    audio.pedalTone.store(65.0f, std::memory_order_relaxed);
    audio.pedalLevel.store(0.0f, std::memory_order_relaxed);
    audio.pedalModel.store(0.0f, std::memory_order_relaxed);
    audio.pedalOn.store(1.0f, std::memory_order_relaxed);
}

void ProfilerAudioProcessor::resetAmpKnobs(int slot) {
    if (slot < 0 || slot >= kSlotPrograms) {
        return;
    }
    auto& audio = _slotAudio[static_cast<size_t>(slot)];
    audio.ampOn.store(1.0f, std::memory_order_relaxed);
    audio.ampGain.store(0.0f, std::memory_order_relaxed);
    audio.ampMatch.store(1.0f, std::memory_order_relaxed);
    audio.conditionProfile.store(0.0f, std::memory_order_relaxed);
    audio.conditionAmount.store(0.0f, std::memory_order_relaxed);
}

void ProfilerAudioProcessor::resetEqKnobs(int slot) {
    if (slot < 0 || slot >= kSlotPrograms) {
        return;
    }
    auto& audio = _slotAudio[static_cast<size_t>(slot)];
    audio.eqOn.store(1.0f, std::memory_order_relaxed);
    for (int band = 0; band < EqBands::count; ++band) {
        audio.eqGain[band].store(EqBands::specs[band].defaultDb, std::memory_order_relaxed);
        audio.eqFreq[band].store(EqBands::specs[band].defaultHz, std::memory_order_relaxed);
    }
}

void ProfilerAudioProcessor::resetCabKnobs(int slot) {
    if (slot < 0 || slot >= kSlotPrograms) {
        return;
    }
    auto& audio = _slotAudio[static_cast<size_t>(slot)];
    audio.cabOn.store(1.0f, std::memory_order_relaxed);
    audio.cabLowCut.store(80.0f, std::memory_order_relaxed);
}

void ProfilerAudioProcessor::clearPedalSlot(int slot) {
    if (slot < 0 || slot >= kSlotPrograms) {
        return;
    }
    const bool shared = _pedalOwner.load(std::memory_order_relaxed) == slot ||
                        (_pedalOwner.load(std::memory_order_relaxed) < 0 && slot == firstChainSlot(SignalChain::Stage::Pedal));
    if (shared) {
        _spectraPedal.clear();
        _pedalFidelity.clear();
        _activePedalProfileId.clear();
        _pedalOwner.store(-1, std::memory_order_relaxed);
    }
    if (_slotPedal[static_cast<size_t>(slot)] != nullptr) {
        _slotPedal[static_cast<size_t>(slot)]->clear();
    }
    _slotMeta[static_cast<size_t>(slot)].pedalId.clear();
    _slotMeta[static_cast<size_t>(slot)].pedalNote.clear();
    resetPedalKnobs(slot);
    if (_livePedal.load(std::memory_order_relaxed) == slot) {
        _livePedal.store(-1, std::memory_order_relaxed);
    }
}

void ProfilerAudioProcessor::clearAmpSlot(int slot) {
    if (slot < 0 || slot >= kSlotPrograms) {
        return;
    }
    const bool shared = _ampOwner.load(std::memory_order_relaxed) == slot ||
                        (_ampOwner.load(std::memory_order_relaxed) < 0 && slot == firstChainSlot(SignalChain::Stage::Amp));
    if (shared) {
        unloadAmpFile();
        _ampOwner.store(-1, std::memory_order_relaxed);
    } else {
        if (_slotAmp[static_cast<size_t>(slot)] != nullptr) {
            _slotAmp[static_cast<size_t>(slot)]->clear();
        }
        suspendProcessing(true);
        _slotNeural[static_cast<size_t>(slot)].reset();
        _slotAudio[static_cast<size_t>(slot)].ampNeural.store(false, std::memory_order_relaxed);
        suspendProcessing(false);
        _slotMeta[static_cast<size_t>(slot)].ampId.clear();
        _slotMeta[static_cast<size_t>(slot)].ampNote.clear();
    }
    resetAmpKnobs(slot);
    if (_liveAmp.load(std::memory_order_relaxed) == slot) {
        _liveAmp.store(-1, std::memory_order_relaxed);
    }
}

void ProfilerAudioProcessor::clearCabSlot(int slot) {
    if (slot < 0 || slot >= kSlotPrograms) {
        return;
    }
    const bool shared = _cabOwner.load(std::memory_order_relaxed) == slot ||
                        (_cabOwner.load(std::memory_order_relaxed) < 0 && slot == firstChainSlot(SignalChain::Stage::Cab));
    _slotAudio[static_cast<size_t>(slot)].irLoaded.store(false, std::memory_order_relaxed);
    _slotMeta[static_cast<size_t>(slot)].irBytes.reset();
    _slotMeta[static_cast<size_t>(slot)].irId.clear();
    _cabConvolvers[static_cast<size_t>(slot)].reset();
    resetCabKnobs(slot);
    if (shared) {
        _irLoaded = false;
        _irBytes.reset();
        _currentIRFile = juce::File{};
        _activeIrProfileId.clear();
        _cabOwner.store(-1, std::memory_order_relaxed);
    }
    if (_liveCab.load(std::memory_order_relaxed) == slot) {
        _liveCab.store(-1, std::memory_order_relaxed);
    }
}

void ProfilerAudioProcessor::noteSlotReplaced(int slot, SignalChain::Stage previous, SignalChain::Stage next) {
    if (previous == next || slot < 0 || slot >= kSlotPrograms) {
        return;
    }

    // The shared engine stays parked when its slot leaves the chain. bindSharedOwners puts it
    // back only when a single block of that type remains, so a second block never inherits it.
    if (previous == SignalChain::Stage::Pedal) {
        if (_pedalOwner.load(std::memory_order_relaxed) == slot) {
            _pedalOwner.store(-1, std::memory_order_relaxed);
        } else if (_slotPedal[static_cast<size_t>(slot)] != nullptr) {
            _slotPedal[static_cast<size_t>(slot)]->clear();
            _slotMeta[static_cast<size_t>(slot)].pedalId.clear();
            _slotMeta[static_cast<size_t>(slot)].pedalNote.clear();
        }
        resetPedalKnobs(slot);
        if (_livePedal.load(std::memory_order_relaxed) == slot) {
            _livePedal.store(-1, std::memory_order_relaxed);
        }
    } else if (next == SignalChain::Stage::Pedal) {
        if (_slotPedal[static_cast<size_t>(slot)] != nullptr) {
            _slotPedal[static_cast<size_t>(slot)]->clear();
        }
        _slotMeta[static_cast<size_t>(slot)].pedalId.clear();
        _slotMeta[static_cast<size_t>(slot)].pedalNote.clear();
        resetPedalKnobs(slot);
    }

    if (previous == SignalChain::Stage::Amp) {
        if (_ampOwner.load(std::memory_order_relaxed) == slot) {
            _ampOwner.store(-1, std::memory_order_relaxed);
        } else {
            if (_slotAmp[static_cast<size_t>(slot)] != nullptr) {
                _slotAmp[static_cast<size_t>(slot)]->clear();
            }
            _slotNeural[static_cast<size_t>(slot)].reset();
            _slotAudio[static_cast<size_t>(slot)].ampNeural.store(false, std::memory_order_relaxed);
            _slotMeta[static_cast<size_t>(slot)].ampId.clear();
            _slotMeta[static_cast<size_t>(slot)].ampNote.clear();
        }
        resetAmpKnobs(slot);
        if (_liveAmp.load(std::memory_order_relaxed) == slot) {
            _liveAmp.store(-1, std::memory_order_relaxed);
        }
    } else if (next == SignalChain::Stage::Amp) {
        if (_slotAmp[static_cast<size_t>(slot)] != nullptr) {
            _slotAmp[static_cast<size_t>(slot)]->clear();
        }
        _slotMeta[static_cast<size_t>(slot)].ampId.clear();
        _slotMeta[static_cast<size_t>(slot)].ampNote.clear();
        resetAmpKnobs(slot);
    }

    if (previous == SignalChain::Stage::Cab) {
        if (_cabOwner.load(std::memory_order_relaxed) == slot) {
            _cabOwner.store(-1, std::memory_order_relaxed);
        } else {
            _slotAudio[static_cast<size_t>(slot)].irLoaded.store(false, std::memory_order_relaxed);
            _slotMeta[static_cast<size_t>(slot)].irBytes.reset();
            _slotMeta[static_cast<size_t>(slot)].irId.clear();
            _cabConvolvers[static_cast<size_t>(slot)].reset();
        }
        resetCabKnobs(slot);
        if (_liveCab.load(std::memory_order_relaxed) == slot) {
            _liveCab.store(-1, std::memory_order_relaxed);
        }
    } else if (next == SignalChain::Stage::Cab) {
        _slotAudio[static_cast<size_t>(slot)].irLoaded.store(false, std::memory_order_relaxed);
        _slotMeta[static_cast<size_t>(slot)].irBytes.reset();
        _slotMeta[static_cast<size_t>(slot)].irId.clear();
        resetCabKnobs(slot);
    }

    if (previous == SignalChain::Stage::Eq || next == SignalChain::Stage::Eq) {
        resetEqKnobs(slot);
        if (_liveEq.load(std::memory_order_relaxed) == slot && previous == SignalChain::Stage::Eq) {
            _liveEq.store(-1, std::memory_order_relaxed);
        }
    }
}

void ProfilerAudioProcessor::diffChainSlots(const SignalChain::Layout& previous, const SignalChain::Layout& next) {
    for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
        const int slot = SignalChain::chainSlotForMovableIndex(index);
        noteSlotReplaced(slot, previous.atSlot(slot), next.atSlot(slot));
    }
}

void ProfilerAudioProcessor::diffPathBSlots(const SignalChain::ForkGraph& previous, const SignalChain::ForkGraph& next) {
    for (int visual = 0; visual < SignalChain::ParallelRoute::pathBCount; ++visual) {
        noteSlotReplaced(SignalChain::pathBSlotForIndex(visual),
                         SignalChain::forkLaneStage(previous, visual),
                         SignalChain::forkLaneStage(next, visual));
    }
}

int ProfilerAudioProcessor::countChainStage(SignalChain::Stage stage) const {
    int count = getChainLayout().count(stage);
    for (const auto& fork : getForkGraph().forks) {
        for (int lane = 0; lane < fork.columnCount(); ++lane) {
            if (fork.laneAt(lane) == stage) {
                ++count;
            }
        }
    }
    return count;
}

void ProfilerAudioProcessor::bindSharedOwners() {
    auto bindParked = [this](SignalChain::Stage stage, std::atomic<int>& owner, bool loaded, auto unload) {
        if (owner.load(std::memory_order_relaxed) >= 0 || !loaded) {
            return;
        }
        const int count = countChainStage(stage);
        if (count == 1) {
            const int slot = firstChainSlot(stage);
            if (slot >= 0) {
                owner.store(slot, std::memory_order_relaxed);
            }
        } else if (count > 1) {
            unload();
        }
    };

    bindParked(SignalChain::Stage::Pedal, _pedalOwner, _spectraPedal.isLoaded(), [this]() {
        _spectraPedal.clear();
        _pedalFidelity.clear();
        _activePedalProfileId.clear();
    });
    bindParked(SignalChain::Stage::Amp, _ampOwner, _spectraAmp.isLoaded() || _ampLoaded, [this]() { unloadAmpFile(); });
    bindParked(SignalChain::Stage::Cab, _cabOwner, _irLoaded, [this]() {
        _irLoaded = false;
        _irBytes.reset();
        _currentIRFile = juce::File{};
        _activeIrProfileId.clear();
    });

    const int cabOwner = _cabOwner.load(std::memory_order_relaxed);
    if (cabOwner >= 0 && cabOwner < kSlotPrograms && _irLoaded) {
        _slotAudio[static_cast<size_t>(cabOwner)].irLoaded.store(true, std::memory_order_relaxed);
    }
}

void ProfilerAudioProcessor::captureStage(SignalChain::Stage stage, int slot) {
    if (slot < 0 || slot >= kSlotPrograms) {
        return;
    }
    auto& audio = _slotAudio[static_cast<size_t>(slot)];
    if (stage == SignalChain::Stage::Pedal) {
        audio.pedalDrive.store(getParameterValue(_pedalDriveParam, 4.0f), std::memory_order_relaxed);
        audio.pedalTone.store(getParameterValue(_pedalToneParam, 65.0f), std::memory_order_relaxed);
        audio.pedalLevel.store(getParameterValue(_pedalLevelParam, 0.0f), std::memory_order_relaxed);
        audio.pedalModel.store(getParameterValue(_pedalModelParam, 0.0f), std::memory_order_relaxed);
        audio.pedalOn.store(getParameterValue(_isPedalEnabledParam, 1.0f), std::memory_order_relaxed);
    } else if (stage == SignalChain::Stage::Amp) {
        audio.ampOn.store(getParameterValue(_isAmpEnabledParam, 1.0f), std::memory_order_relaxed);
        audio.ampGain.store(getParameterValue(_gainParam, 0.0f), std::memory_order_relaxed);
        audio.ampMatch.store(getParameterValue(_ampLevelMatchParam, 1.0f), std::memory_order_relaxed);
        audio.conditionProfile.store(getParameterValue(_conditionProfileParam, 0.0f), std::memory_order_relaxed);
        audio.conditionAmount.store(getParameterValue(_conditionAmountParam, 0.0f), std::memory_order_relaxed);
    } else if (stage == SignalChain::Stage::Eq) {
        audio.eqOn.store(getParameterValue(_isEqEnabledParam, 1.0f), std::memory_order_relaxed);
        for (int band = 0; band < EqBands::count; ++band) {
            audio.eqGain[band].store(getParameterValue(_eqGainParams[static_cast<size_t>(band)], EqBands::specs[band].defaultDb),
                                     std::memory_order_relaxed);
            audio.eqFreq[band].store(getParameterValue(_eqFreqParams[static_cast<size_t>(band)], EqBands::specs[band].defaultHz),
                                     std::memory_order_relaxed);
        }
    } else if (stage == SignalChain::Stage::Cab) {
        audio.cabOn.store(getParameterValue(_isCabEnabledParam, 1.0f), std::memory_order_relaxed);
        audio.cabLowCut.store(getParameterValue(_cabLowCutParam, 80.0f), std::memory_order_relaxed);
    }
}

void ProfilerAudioProcessor::pushStage(SignalChain::Stage stage, int slot) {
    if (slot < 0 || slot >= kSlotPrograms) {
        return;
    }
    const auto& audio = _slotAudio[static_cast<size_t>(slot)];
    if (stage == SignalChain::Stage::Pedal) {
        assignParameter("pedalDrive", audio.pedalDrive.load(std::memory_order_relaxed));
        assignParameter("pedalTone", audio.pedalTone.load(std::memory_order_relaxed));
        assignParameter("pedalLevel", audio.pedalLevel.load(std::memory_order_relaxed));
        assignParameter("pedalModel", audio.pedalModel.load(std::memory_order_relaxed));
        assignParameter("isPedalEnabled", audio.pedalOn.load(std::memory_order_relaxed));
    } else if (stage == SignalChain::Stage::Amp) {
        assignParameter("isAmpEnabled", audio.ampOn.load(std::memory_order_relaxed));
        assignParameter("gain", audio.ampGain.load(std::memory_order_relaxed));
        assignParameter("ampLevelMatch", audio.ampMatch.load(std::memory_order_relaxed));
        assignParameter("conditionProfile", audio.conditionProfile.load(std::memory_order_relaxed));
        assignParameter("conditionAmount", audio.conditionAmount.load(std::memory_order_relaxed));
    } else if (stage == SignalChain::Stage::Eq) {
        assignParameter("isEqEnabled", audio.eqOn.load(std::memory_order_relaxed));
        for (int band = 0; band < EqBands::count; ++band) {
            assignParameter(EqBands::specs[band].gainId, audio.eqGain[band].load(std::memory_order_relaxed));
            assignParameter(EqBands::specs[band].freqId, audio.eqFreq[band].load(std::memory_order_relaxed));
        }
    } else if (stage == SignalChain::Stage::Cab) {
        assignParameter("isCabEnabled", audio.cabOn.load(std::memory_order_relaxed));
        assignParameter("cabLowCut", audio.cabLowCut.load(std::memory_order_relaxed));
    }
}

void ProfilerAudioProcessor::setEditingChainSlot(int chainSlot) {
    const auto stage = stageAtSlot(chainSlot);
    if (stage != SignalChain::Stage::Pedal && stage != SignalChain::Stage::Amp && stage != SignalChain::Stage::Eq &&
        stage != SignalChain::Stage::Cab) {
        return;
    }

    const int current = implicitSlot(stage);
    if (current == chainSlot && liveSlot(stage) == chainSlot) {
        return;
    }
    if (current == chainSlot && liveSlot(stage) < 0) {
        storeLiveSlot(stage, chainSlot);
        return;
    }

    storeLiveSlot(stage, -2);
    captureStage(stage, current);
    pushStage(stage, chainSlot);
    storeLiveSlot(stage, chainSlot);
    _eqCoeffsDirty = true;
}

bool ProfilerAudioProcessor::isStageEnabledAt(int chainSlot, SignalChain::Stage stage) const noexcept {
    if (chainSlot < 0 || chainSlot >= kSlotPrograms) {
        return false;
    }
    const auto& audio = _slotAudio[static_cast<size_t>(chainSlot)];
    switch (stage) {
        case SignalChain::Stage::Pedal:
            return stageKnob(stage, chainSlot, _isPedalEnabledParam, audio.pedalOn) > 0.5f;
        case SignalChain::Stage::Amp:
            return stageKnob(stage, chainSlot, _isAmpEnabledParam, audio.ampOn) > 0.5f;
        case SignalChain::Stage::Eq:
            return stageKnob(stage, chainSlot, _isEqEnabledParam, audio.eqOn) > 0.5f;
        case SignalChain::Stage::Cab:
            return stageKnob(stage, chainSlot, _isCabEnabledParam, audio.cabOn) > 0.5f;
        default:
            return true;
    }
}

int ProfilerAudioProcessor::blockOrdinal(SignalChain::Stage stage) const {
    const int focus = implicitSlot(stage);
    int count = 0;
    int ordinal = 0;
    const auto layout = getChainLayout();
    for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
        const int slot = SignalChain::chainSlotForMovableIndex(index);
        if (layout.atSlot(slot) != stage) {
            continue;
        }
        ++count;
        if (slot == focus) {
            ordinal = count;
        }
    }
    int visual = 0;
    for (const auto& fork : getForkGraph().forks) {
        for (int lane = 0; lane < fork.columnCount(); ++lane, ++visual) {
            if (fork.laneAt(lane) != stage) {
                continue;
            }
            ++count;
            if (SignalChain::pathBSlotForIndex(visual) == focus) {
                ordinal = count;
            }
        }
    }
    if (count <= 1) {
        return 0;
    }
    return ordinal;
}

void ProfilerAudioProcessor::prepareExtraEngine(SpectraAmp& engine, bool pedal) {
    engine.setQuality(_spectraAmp.quality());
    engine.setLevelMatch(!pedal && getParameterValue(_ampLevelMatchParam, 1.0f) > 0.5f);
    engine.setInstanceCount(1);
    if (getSampleRate() > 0.0) {
        engine.prepare(getSampleRate(), juce::jmax(1, getBlockSize()));
    }
}

const SpectraAmp* ProfilerAudioProcessor::pedalEngineFor(int slot) const noexcept {
    if (slot < 0 || slot >= kSlotPrograms) {
        return nullptr;
    }
    const int owner = _pedalOwner.load(std::memory_order_relaxed);
    if (owner == slot && _spectraPedal.isLoaded()) {
        return &_spectraPedal;
    }
    if (owner < 0 && _spectraPedal.isLoaded() && slot == firstChainSlot(SignalChain::Stage::Pedal)) {
        return &_spectraPedal;
    }
    const auto& extra = _slotPedal[static_cast<size_t>(slot)];
    if (extra != nullptr && extra->isLoaded()) {
        return extra.get();
    }
    return nullptr;
}

SpectraAmp* ProfilerAudioProcessor::pedalEngineFor(int slot) noexcept {
    return const_cast<SpectraAmp*>(static_cast<const ProfilerAudioProcessor*>(this)->pedalEngineFor(slot));
}

bool ProfilerAudioProcessor::usesSharedAmp(int slot) const noexcept {
    const int owner = _ampOwner.load(std::memory_order_relaxed);
    if (owner == slot && (_spectraAmp.isLoaded() || _ampLoaded)) {
        return true;
    }
    if (owner < 0 && (_spectraAmp.isLoaded() || _ampLoaded) && slot == firstChainSlot(SignalChain::Stage::Amp)) {
        return true;
    }
    return false;
}

const SpectraAmp* ProfilerAudioProcessor::ampEngineFor(int slot) const noexcept {
    if (slot < 0 || slot >= kSlotPrograms) {
        return nullptr;
    }
    if (usesSharedAmp(slot) && _spectraAmp.isLoaded()) {
        return &_spectraAmp;
    }
    const auto& extra = _slotAmp[static_cast<size_t>(slot)];
    if (extra != nullptr && extra->isLoaded()) {
        return extra.get();
    }
    return nullptr;
}

SpectraAmp* ProfilerAudioProcessor::ampEngineFor(int slot) noexcept {
    return const_cast<SpectraAmp*>(static_cast<const ProfilerAudioProcessor*>(this)->ampEngineFor(slot));
}

bool ProfilerAudioProcessor::usesSharedCab(int slot) const noexcept {
    const int owner = _cabOwner.load(std::memory_order_relaxed);
    if (owner == slot && _irLoaded) {
        return true;
    }
    if (owner < 0 && _irLoaded && slot == firstChainSlot(SignalChain::Stage::Cab)) {
        return true;
    }
    return false;
}

bool ProfilerAudioProcessor::isAmpLoadedAt(int chainSlot) const noexcept {
    if (const auto* engine = ampEngineFor(chainSlot); engine != nullptr && engine->isLoaded()) {
        return true;
    }
    if (usesSharedAmp(chainSlot)) {
        const juce::ScopedLock ampLock(_ampModelLock);
        return _ampLoaded;
    }
    if (chainSlot < 0 || chainSlot >= kSlotPrograms) {
        return false;
    }
    return _slotAudio[static_cast<size_t>(chainSlot)].ampNeural.load(std::memory_order_acquire);
}

bool ProfilerAudioProcessor::isPedalLoadedAt(int chainSlot) const noexcept {
    const auto* engine = pedalEngineFor(chainSlot);
    return engine != nullptr && engine->isLoaded();
}

bool ProfilerAudioProcessor::isIrLoadedAt(int chainSlot) const noexcept {
    if (chainSlot < 0 || chainSlot >= kSlotPrograms) {
        return false;
    }
    if (usesSharedCab(chainSlot)) {
        return true;
    }
    return _slotAudio[static_cast<size_t>(chainSlot)].irLoaded.load(std::memory_order_acquire);
}

void ProfilerAudioProcessor::swapSlotPrograms(int fromSlot, int toSlot) {
    if (fromSlot < 0 || toSlot < 0 || fromSlot >= kSlotPrograms || toSlot >= kSlotPrograms || fromSlot == toSlot) {
        return;
    }

    captureStage(SignalChain::Stage::Pedal, implicitSlot(SignalChain::Stage::Pedal));
    captureStage(SignalChain::Stage::Amp, implicitSlot(SignalChain::Stage::Amp));
    captureStage(SignalChain::Stage::Eq, implicitSlot(SignalChain::Stage::Eq));
    captureStage(SignalChain::Stage::Cab, implicitSlot(SignalChain::Stage::Cab));

    suspendProcessing(true);
    auto& left = _slotAudio[static_cast<size_t>(fromSlot)];
    auto& right = _slotAudio[static_cast<size_t>(toSlot)];
    swapAtomic(left.pedalDrive, right.pedalDrive);
    swapAtomic(left.pedalTone, right.pedalTone);
    swapAtomic(left.pedalLevel, right.pedalLevel);
    swapAtomic(left.pedalModel, right.pedalModel);
    swapAtomic(left.pedalOn, right.pedalOn);
    swapAtomic(left.ampOn, right.ampOn);
    swapAtomic(left.ampGain, right.ampGain);
    swapAtomic(left.ampMatch, right.ampMatch);
    swapAtomic(left.conditionProfile, right.conditionProfile);
    swapAtomic(left.conditionAmount, right.conditionAmount);
    swapAtomic(left.eqOn, right.eqOn);
    for (int band = 0; band < EqBands::count; ++band) {
        swapAtomic(left.eqGain[band], right.eqGain[band]);
        swapAtomic(left.eqFreq[band], right.eqFreq[band]);
    }
    swapAtomic(left.cabOn, right.cabOn);
    swapAtomic(left.cabLowCut, right.cabLowCut);
    swapAtomic(left.irLoaded, right.irLoaded);
    swapAtomic(left.ampSkip, right.ampSkip);
    swapAtomic(left.ampIn, right.ampIn);
    swapAtomic(left.ampOut, right.ampOut);
    swapAtomic(left.ampNeural, right.ampNeural);
    std::swap(_slotMeta[static_cast<size_t>(fromSlot)], _slotMeta[static_cast<size_t>(toSlot)]);
    std::swap(_slotPedal[static_cast<size_t>(fromSlot)], _slotPedal[static_cast<size_t>(toSlot)]);
    std::swap(_slotAmp[static_cast<size_t>(fromSlot)], _slotAmp[static_cast<size_t>(toSlot)]);
    std::swap(_slotNeural[static_cast<size_t>(fromSlot)], _slotNeural[static_cast<size_t>(toSlot)]);
    retarget(_pedalOwner, fromSlot, toSlot);
    retarget(_ampOwner, fromSlot, toSlot);
    retarget(_cabOwner, fromSlot, toSlot);
    retarget(_livePedal, fromSlot, toSlot);
    retarget(_liveAmp, fromSlot, toSlot);
    retarget(_liveEq, fromSlot, toSlot);
    retarget(_liveCab, fromSlot, toSlot);
    suspendProcessing(false);

    auto publish = [this](SignalChain::Stage stage) {
        const int live = liveSlot(stage);
        if (live >= 0) {
            pushStage(stage, live);
            return;
        }
        const int owner = implicitSlot(stage);
        if (owner >= 0) {
            pushStage(stage, owner);
        }
    };
    publish(SignalChain::Stage::Pedal);
    publish(SignalChain::Stage::Amp);
    publish(SignalChain::Stage::Eq);
    publish(SignalChain::Stage::Cab);
    _eqCoeffsDirty = true;
}

bool ProfilerAudioProcessor::installAmpAtSlot(int slot, const void* data, size_t size, const juce::File& sourceFile) {
    juce::ignoreUnused(sourceFile);
    if (slot < 0 || slot >= kSlotPrograms || data == nullptr || size == 0) {
        return false;
    }

    if (_slotAmp[static_cast<size_t>(slot)] == nullptr) {
        _slotAmp[static_cast<size_t>(slot)] = std::make_unique<SpectraAmp>();
    }
    auto& engine = *_slotAmp[static_cast<size_t>(slot)];
    const auto status = engine.load(data, size);
    if (status == SpectraAmp::LoadStatus::Loaded) {
        suspendProcessing(true);
        _slotNeural[static_cast<size_t>(slot)].reset();
        _slotAudio[static_cast<size_t>(slot)].ampNeural.store(false, std::memory_order_relaxed);
        suspendProcessing(false);
        _slotMeta[static_cast<size_t>(slot)].ampNote = fidelityNoteFromModel(data, size);
        prepareExtraEngine(engine, false);
        updateReportedLatency();
        return true;
    }
    if (status == SpectraAmp::LoadStatus::Invalid) {
        return false;
    }

    AmpModelMetadata metadata;
    auto loaded = parseAmpModel(data, size, &metadata);
    if (loaded == nullptr) {
        return false;
    }

    engine.clear();
    suspendProcessing(true);
    _slotNeural[static_cast<size_t>(slot)] = std::move(loaded);
    _slotAudio[static_cast<size_t>(slot)].ampSkip.store(metadata.inputSkip, std::memory_order_relaxed);
    _slotAudio[static_cast<size_t>(slot)].ampIn.store(metadata.inputGain, std::memory_order_relaxed);
    _slotAudio[static_cast<size_t>(slot)].ampOut.store(metadata.outputGain, std::memory_order_relaxed);
    _slotAudio[static_cast<size_t>(slot)].ampNeural.store(true, std::memory_order_release);
    suspendProcessing(false);
    _slotMeta[static_cast<size_t>(slot)].ampNote = fidelityNoteFromModel(data, size);
    updateReportedLatency();
    return true;
}

bool ProfilerAudioProcessor::loadIrAtSlot(int slot, const void* data, size_t size) {
    // A parked IR must pass the same checks before its bytes can be retained.
    if (slot < -1 || slot >= kSlotPrograms || data == nullptr || size == 0 || size > kMaxIrBytes) {
        return false;
    }

    auto stream = std::make_unique<juce::MemoryInputStream>(data, size, false);
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(std::move(stream)));
    if (reader == nullptr || reader->numChannels < 1 || reader->lengthInSamples <= 0 ||
        !(reader->sampleRate >= 8000.0 && reader->sampleRate <= 384000.0)) {
        return false;
    }

    constexpr juce::int64 kMaxIrSamples = 48000LL * 30;
    if (reader->lengthInSamples > kMaxIrSamples) {
        return false;
    }

    const int length = static_cast<int>(reader->lengthInSamples);
    const int channels = reader->numChannels == 1 ? 1 : 2;
    juce::AudioBuffer<float> decoded(channels, length);
    if (!reader->read(decoded.getArrayOfWritePointers(), channels, 0, length)) {
        return false;
    }

    for (int channel = 0; channel < channels; ++channel) {
        const auto* samples = decoded.getReadPointer(channel);
        if (!std::all_of(samples, samples + length, [](float sample) { return std::isfinite(sample); })) {
            return false;
        }
    }
    if (slot < 0) {
        return true;
    }

    _cabConvolvers[static_cast<size_t>(slot)].loadImpulseResponse(std::move(decoded),
                                                                  reader->sampleRate,
                                                                  juce::dsp::Convolution::Stereo::no,
                                                                  juce::dsp::Convolution::Trim::yes,
                                                                  juce::dsp::Convolution::Normalise::yes);
    _slotMeta[static_cast<size_t>(slot)].irBytes.replaceAll(data, size);
    _slotAudio[static_cast<size_t>(slot)].irLoaded.store(true, std::memory_order_release);
    return true;
}

void ProfilerAudioProcessor::reloadSlotIrs() {
    for (int slot = 0; slot < kSlotPrograms; ++slot) {
        const auto& bytes = _slotMeta[static_cast<size_t>(slot)].irBytes;
        if (bytes.getSize() == 0) {
            continue;
        }
        loadIrAtSlot(slot, bytes.getData(), bytes.getSize());
    }
}

juce::String ProfilerAudioProcessor::encodeBlockPrograms() const {
    juce::StringArray records;
    const auto layout = getChainLayout();
    auto appendSlot = [&](int slot, SignalChain::Stage stage) {
        if (slot < 0 || slot >= kSlotPrograms) {
            return;
        }
        const auto& audio = _slotAudio[static_cast<size_t>(slot)];
        auto knob = [&](const std::atomic<float>* live, const std::atomic<float>& stored) {
            return juce::String(stageKnob(stage, slot, live, stored), 4);
        };
        if (stage == SignalChain::Stage::Pedal) {
            const auto id = cleanId(claimsSharedEngine(stage, slot) ? _activePedalProfileId
                                                                    : _slotMeta[static_cast<size_t>(slot)].pedalId);
            records.add("p~" + juce::String(slot) + "~" + knob(_isPedalEnabledParam, audio.pedalOn) + "~" +
                        knob(_pedalDriveParam, audio.pedalDrive) + "~" + knob(_pedalToneParam, audio.pedalTone) + "~" +
                        knob(_pedalLevelParam, audio.pedalLevel) + "~" + knob(_pedalModelParam, audio.pedalModel) + "~" + id);
        } else if (stage == SignalChain::Stage::Amp) {
            const auto id = cleanId(claimsSharedEngine(stage, slot) ? _activeAmpProfileId
                                                                    : _slotMeta[static_cast<size_t>(slot)].ampId);
            records.add("a~" + juce::String(slot) + "~" + knob(_isAmpEnabledParam, audio.ampOn) + "~" +
                        knob(_gainParam, audio.ampGain) + "~" + knob(_ampLevelMatchParam, audio.ampMatch) + "~" +
                        knob(_conditionProfileParam, audio.conditionProfile) + "~" +
                        knob(_conditionAmountParam, audio.conditionAmount) + "~" + id);
        } else if (stage == SignalChain::Stage::Eq) {
            juce::String line = "e~" + juce::String(slot) + "~" + knob(_isEqEnabledParam, audio.eqOn);
            for (int band = 0; band < EqBands::count; ++band) {
                line += "~" + knob(_eqGainParams[static_cast<size_t>(band)], audio.eqGain[band]);
            }
            for (int band = 0; band < EqBands::count; ++band) {
                line += "~" + knob(_eqFreqParams[static_cast<size_t>(band)], audio.eqFreq[band]);
            }
            records.add(line);
        } else if (stage == SignalChain::Stage::Cab) {
            const auto id = cleanId(claimsSharedEngine(stage, slot) ? _activeIrProfileId
                                                                    : _slotMeta[static_cast<size_t>(slot)].irId);
            records.add("c~" + juce::String(slot) + "~" + knob(_isCabEnabledParam, audio.cabOn) + "~" +
                        knob(_cabLowCutParam, audio.cabLowCut) + "~" + id);
        }
    };

    for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
        const int slot = SignalChain::chainSlotForMovableIndex(index);
        appendSlot(slot, layout.atSlot(slot));
    }
    int visual = 0;
    for (const auto& fork : getForkGraph().forks) {
        for (int lane = 0; lane < fork.columnCount(); ++lane, ++visual) {
            appendSlot(SignalChain::pathBSlotForIndex(visual), fork.laneAt(lane));
        }
    }
    return records.joinIntoString(";");
}

void ProfilerAudioProcessor::readBlockPrograms(const juce::String& encoded, juce::String* warning) {
    if (encoded.isEmpty()) {
        return;
    }

    const auto records = juce::StringArray::fromTokens(encoded, ";", "");
    for (const auto& record : records) {
        const auto fields = juce::StringArray::fromTokens(record, "~", "");
        if (fields.size() < 3) {
            continue;
        }
        if (fields[1].isEmpty() || !fields[1].containsOnly("0123456789") || fields[1].length() > 2) {
            continue;
        }
        const int slot = fields[1].getIntValue();
        if (slot < 0 || slot >= kSlotPrograms) {
            continue;
        }
        const auto kind = fields[0];
        const auto fieldFloat = [&](int index, const char* id) {
            const auto* parameter = _apvts.getParameter(id);
            const auto& range = parameter->getNormalisableRange();
            const auto text = fields[index].trim();
            auto cursor = text.getCharPointer();
            const auto value = juce::CharacterFunctions::readDoubleValue(cursor);
            if (!text.isEmpty() && cursor.isEmpty() && std::abs(value) <= std::numeric_limits<float>::max()) {
                const auto physical = static_cast<float>(value);
                if (physical >= range.start && physical <= range.end) {
                    return range.snapToLegalValue(physical);
                }
            }
            return parameter->convertFrom0to1(parameter->getDefaultValue());
        };
        auto& audio = _slotAudio[static_cast<size_t>(slot)];
        if (kind == "p" && stageAtSlot(slot) == SignalChain::Stage::Pedal && fields.size() >= 8) {
            audio.pedalOn.store(fieldFloat(2, "isPedalEnabled"), std::memory_order_relaxed);
            audio.pedalDrive.store(fieldFloat(3, "pedalDrive"), std::memory_order_relaxed);
            audio.pedalTone.store(fieldFloat(4, "pedalTone"), std::memory_order_relaxed);
            audio.pedalLevel.store(fieldFloat(5, "pedalLevel"), std::memory_order_relaxed);
            audio.pedalModel.store(fieldFloat(6, "pedalModel"), std::memory_order_relaxed);
            const auto id = fields[7];
            storeLiveSlot(SignalChain::Stage::Pedal, slot);
            if (id.isNotEmpty() && !loadCatalogProfile(ProfileCatalog::Kind::Pedal, id, warning)) {
                const bool shared = claimsSharedEngine(SignalChain::Stage::Pedal, slot);
                clearPedalSlot(slot);
                (shared ? _activePedalProfileId : _slotMeta[static_cast<size_t>(slot)].pedalId) = id;
            }
            audio.pedalOn.store(fieldFloat(2, "isPedalEnabled"), std::memory_order_relaxed);
            audio.pedalDrive.store(fieldFloat(3, "pedalDrive"), std::memory_order_relaxed);
            audio.pedalTone.store(fieldFloat(4, "pedalTone"), std::memory_order_relaxed);
            audio.pedalLevel.store(fieldFloat(5, "pedalLevel"), std::memory_order_relaxed);
            audio.pedalModel.store(fieldFloat(6, "pedalModel"), std::memory_order_relaxed);
        } else if (kind == "a" && stageAtSlot(slot) == SignalChain::Stage::Amp && fields.size() >= 8) {
            audio.ampOn.store(fieldFloat(2, "isAmpEnabled"), std::memory_order_relaxed);
            audio.ampGain.store(fieldFloat(3, "gain"), std::memory_order_relaxed);
            audio.ampMatch.store(fieldFloat(4, "ampLevelMatch"), std::memory_order_relaxed);
            audio.conditionProfile.store(fieldFloat(5, "conditionProfile"), std::memory_order_relaxed);
            audio.conditionAmount.store(fieldFloat(6, "conditionAmount"), std::memory_order_relaxed);
            const auto id = fields[7];
            storeLiveSlot(SignalChain::Stage::Amp, slot);
            if (id.isNotEmpty() && !loadCatalogProfile(ProfileCatalog::Kind::Amp, id, warning)) {
                const bool shared = claimsSharedEngine(SignalChain::Stage::Amp, slot);
                clearAmpSlot(slot);
                (shared ? _activeAmpProfileId : _slotMeta[static_cast<size_t>(slot)].ampId) = id;
            }
            audio.ampOn.store(fieldFloat(2, "isAmpEnabled"), std::memory_order_relaxed);
            audio.ampGain.store(fieldFloat(3, "gain"), std::memory_order_relaxed);
            audio.ampMatch.store(fieldFloat(4, "ampLevelMatch"), std::memory_order_relaxed);
            audio.conditionProfile.store(fieldFloat(5, "conditionProfile"), std::memory_order_relaxed);
            audio.conditionAmount.store(fieldFloat(6, "conditionAmount"), std::memory_order_relaxed);
        } else if (kind == "e" && stageAtSlot(slot) == SignalChain::Stage::Eq && fields.size() >= 3 + EqBands::count * 2) {
            audio.eqOn.store(fieldFloat(2, "isEqEnabled"), std::memory_order_relaxed);
            for (int band = 0; band < EqBands::count; ++band) {
                audio.eqGain[band].store(fieldFloat(3 + band, EqBands::specs[band].gainId), std::memory_order_relaxed);
                audio.eqFreq[band].store(fieldFloat(3 + EqBands::count + band, EqBands::specs[band].freqId),
                                         std::memory_order_relaxed);
            }
        } else if (kind == "c" && stageAtSlot(slot) == SignalChain::Stage::Cab && fields.size() >= 5) {
            audio.cabOn.store(fieldFloat(2, "isCabEnabled"), std::memory_order_relaxed);
            audio.cabLowCut.store(fieldFloat(3, "cabLowCut"), std::memory_order_relaxed);
            const auto id = fields[4];
            storeLiveSlot(SignalChain::Stage::Cab, slot);
            if (id.isNotEmpty() && !loadCatalogProfile(ProfileCatalog::Kind::Ir, id, warning)) {
                const bool shared = claimsSharedEngine(SignalChain::Stage::Cab, slot);
                clearCabSlot(slot);
                (shared ? _activeIrProfileId : _slotMeta[static_cast<size_t>(slot)].irId) = id;
            }
            audio.cabOn.store(fieldFloat(2, "isCabEnabled"), std::memory_order_relaxed);
            audio.cabLowCut.store(fieldFloat(3, "cabLowCut"), std::memory_order_relaxed);
        }
    }

    _livePedal.store(-1, std::memory_order_relaxed);
    _liveAmp.store(-1, std::memory_order_relaxed);
    _liveEq.store(-1, std::memory_order_relaxed);
    _liveCab.store(-1, std::memory_order_relaxed);
    const int pedal = implicitSlot(SignalChain::Stage::Pedal);
    const int amp = implicitSlot(SignalChain::Stage::Amp);
    const int eq = implicitSlot(SignalChain::Stage::Eq);
    const int cab = implicitSlot(SignalChain::Stage::Cab);
    if (pedal >= 0) {
        pushStage(SignalChain::Stage::Pedal, pedal);
    }
    if (amp >= 0) {
        pushStage(SignalChain::Stage::Amp, amp);
    }
    if (eq >= 0) {
        pushStage(SignalChain::Stage::Eq, eq);
    }
    if (cab >= 0) {
        pushStage(SignalChain::Stage::Cab, cab);
    }
    _eqCoeffsDirty = true;
    updateReportedLatency();
}
