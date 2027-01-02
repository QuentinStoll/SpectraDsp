#include "StageControl.h"

#include <cmath>
#include <thread>

namespace StageControl {
namespace {
const juce::Identifier kMapId{"MidiMap"};
const juce::Identifier kMappingId{"Mapping"};
const juce::Identifier kChannelId{"channel"};
const juce::Identifier kControllerId{"cc"};
const juce::Identifier kActionId{"action"};
const juce::Identifier kParameterId{"parameter"};
const juce::Identifier kSceneId{"scene"};
const juce::Identifier kInLowId{"inLow"};
const juce::Identifier kInHighId{"inHigh"};
const juce::Identifier kOutLowId{"outLow"};
const juce::Identifier kOutHighId{"outHigh"};
const juce::Identifier kToggleId{"toggle"};

constexpr int kPressed = 64;

int key(int channel, int controller) noexcept {
    return (channel << 8) | controller;
}
}  // namespace

juce::ValueTree Mapping::toTree() const {
    juce::ValueTree tree(kMappingId);
    tree.setProperty(kChannelId, channel, nullptr);
    tree.setProperty(kControllerId, controller, nullptr);
    tree.setProperty(kActionId, (int)action, nullptr);
    tree.setProperty(kParameterId, parameterId, nullptr);
    tree.setProperty(kSceneId, scene, nullptr);
    tree.setProperty(kInLowId, inLow, nullptr);
    tree.setProperty(kInHighId, inHigh, nullptr);
    tree.setProperty(kOutLowId, outLow, nullptr);
    tree.setProperty(kOutHighId, outHigh, nullptr);
    tree.setProperty(kToggleId, toggle, nullptr);
    return tree;
}

Mapping Mapping::fromTree(const juce::ValueTree& tree) {
    Mapping mapping;
    mapping.channel = juce::jlimit(0, 16, (int)tree.getProperty(kChannelId, 0));
    mapping.controller = juce::jlimit(-1, 127, (int)tree.getProperty(kControllerId, -1));
    mapping.action = (Action)juce::jlimit(0, (int)Action::PresetPrevious, (int)tree.getProperty(kActionId, 0));
    mapping.parameterId = tree.getProperty(kParameterId).toString();
    mapping.scene = juce::jlimit(0, 7, (int)tree.getProperty(kSceneId, 0));
    mapping.inLow = juce::jlimit(0, 127, (int)tree.getProperty(kInLowId, 0));
    mapping.inHigh = juce::jlimit(0, 127, (int)tree.getProperty(kInHighId, 127));
    mapping.outLow = juce::jlimit(0.0f, 1.0f, (float)(double)tree.getProperty(kOutLowId, 0.0));
    mapping.outHigh = juce::jlimit(0.0f, 1.0f, (float)(double)tree.getProperty(kOutHighId, 1.0));
    mapping.toggle = (bool)tree.getProperty(kToggleId, true);
    return mapping;
}

bool Mapping::operator==(const Mapping& other) const {
    return channel == other.channel && controller == other.controller && action == other.action && parameterId == other.parameterId &&
           scene == other.scene && inLow == other.inLow && inHigh == other.inHigh && outLow == other.outLow && outHigh == other.outHigh &&
           toggle == other.toggle;
}

//==============================================================================
MidiMap::MidiMap(juce::AudioProcessorValueTreeState& apvts)
    : _apvts(apvts) {}

void MidiMap::setMappings(std::vector<Mapping> mappings) {
    if (mappings.size() > (size_t)kCapacity) {
        mappings.resize((size_t)kCapacity);
    }
    _mappings = std::move(mappings);
    publish();
}

void MidiMap::add(const Mapping& mapping) {
    // One control drives one target: moving a CC to a new target replaces the old one.
    for (auto it = _mappings.begin(); it != _mappings.end();) {
        const bool sameControl = it->controller == mapping.controller && (it->channel == mapping.channel || it->channel == 0 || mapping.channel == 0);
        it = sameControl ? _mappings.erase(it) : it + 1;
    }
    if ((int)_mappings.size() < kCapacity) {
        _mappings.push_back(mapping);
    }
    publish();
}

void MidiMap::remove(int index) {
    if (index >= 0 && index < (int)_mappings.size()) {
        _mappings.erase(_mappings.begin() + index);
        publish();
    }
}

void MidiMap::replace(int index, const Mapping& mapping) {
    if (index >= 0 && index < (int)_mappings.size()) {
        _mappings[(size_t)index] = mapping;
        publish();
    }
}

void MidiMap::publish() {
    const int target = 1 - _active.load();
    // The audio thread may still be reading the table we are about to overwrite.
    for (int wait = 0; wait < 200 && _inUse.load() == target; ++wait) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    auto& table = _tables[(size_t)target];
    table.count = 0;
    for (const auto& mapping : _mappings) {
        if (mapping.controller < 0 || mapping.controller > 127 || mapping.channel < 0 || mapping.channel > 16 ||
            !std::isfinite(mapping.outLow) || !std::isfinite(mapping.outHigh) || table.count >= kCapacity) {
            continue;
        }
        Compiled compiled;
        compiled.channel = mapping.channel;
        compiled.controller = mapping.controller;
        compiled.action = mapping.action;
        compiled.scene = mapping.scene;
        compiled.inHigh = juce::jlimit(1, 127, mapping.inHigh);
        compiled.inLow = juce::jlimit(0, compiled.inHigh - 1, mapping.inLow);
        compiled.outLow = juce::jlimit(0.0f, 1.0f, mapping.outLow);
        compiled.outHigh = juce::jlimit(0.0f, 1.0f, mapping.outHigh);
        if (mapping.action == Action::Parameter) {
            compiled.parameter = _apvts.getParameter(mapping.parameterId);
            if (compiled.parameter == nullptr) {
                continue;
            }
            compiled.onOff = dynamic_cast<juce::AudioParameterBool*>(compiled.parameter) != nullptr;
            compiled.toggle = mapping.toggle;
        }
        table.entries[(size_t)table.count++] = compiled;
    }
    _generation.fetch_add(1);
    _active.store(target, std::memory_order_release);
}

void MidiMap::armLearn(const Mapping& target) {
    _learnTarget = target;
    _learned.store(-1);
    _learning.store(true);
}

void MidiMap::cancelLearn() noexcept {
    _learning.store(false);
    _learned.store(-1);
}

bool MidiMap::finishLearn() {
    const int learned = _learned.exchange(-1);
    if (learned < 0) {
        return false;
    }
    _learning.store(false);
    auto mapping = _learnTarget;
    mapping.channel = (learned >> 8) & 0xFF;
    mapping.controller = learned & 0xFF;
    add(mapping);
    return true;
}

void MidiMap::startCalibration(int index) {
    if (index < 0 || index >= (int)_mappings.size()) {
        return;
    }
    _calibrating = index;
    _calibrationLow.store(127);
    _calibrationHigh.store(0);
    const auto& mapping = _mappings[(size_t)index];
    _calibrationKey.store(key(mapping.channel, mapping.controller));
}

void MidiMap::stopCalibration() {
    const int index = _calibrating;
    _calibrating = -1;
    _calibrationKey.store(-1);
    if (index < 0 || index >= (int)_mappings.size()) {
        return;
    }
    const int low = _calibrationLow.load();
    const int high = _calibrationHigh.load();
    // Ignore a pedal that was barely moved.
    if (high - low >= 16) {
        auto mapping = _mappings[(size_t)index];
        mapping.inLow = low;
        mapping.inHigh = high;
        replace(index, mapping);
    }
}

bool MidiMap::nextEvent(Event& event) noexcept {
    if (_fifo.getNumReady() <= 0) {
        return false;
    }
    const auto scope = _fifo.read(1);
    if (scope.blockSize1 <= 0) {
        return false;
    }
    event = _events[(size_t)scope.startIndex1];
    return true;
}

void MidiMap::post(Action action, int value) noexcept {
    const auto scope = _fifo.write(1);
    if (scope.blockSize1 > 0) {
        _events[(size_t)scope.startIndex1] = {action, value};
    }
}

juce::ValueTree MidiMap::toTree() const {
    juce::ValueTree tree(kMapId);
    for (const auto& mapping : _mappings) {
        tree.appendChild(mapping.toTree(), nullptr);
    }
    return tree;
}

void MidiMap::fromTree(const juce::ValueTree& tree) {
    std::vector<Mapping> mappings;
    if (tree.hasType(kMapId)) {
        for (const auto& child : tree) {
            if (child.hasType(kMappingId)) {
                mappings.push_back(Mapping::fromTree(child));
            }
        }
    }
    setMappings(std::move(mappings));
}

bool MidiMap::save(const juce::File& file) const {
    if (auto xml = toTree().createXml()) {
        file.getParentDirectory().createDirectory();
        const auto temporary = file.getSiblingFile(file.getFileName() + ".tmp");
        return xml->writeTo(temporary) && temporary.moveFileTo(file);
    }
    return false;
}

void MidiMap::load(const juce::File& file) {
    if (!file.existsAsFile()) {
        return;
    }
    if (auto xml = juce::XmlDocument::parse(file)) {
        fromTree(juce::ValueTree::fromXml(*xml));
    }
}

void MidiMap::handleController(int channel, int controller, int value, double seconds, Listener& listener) noexcept {
    _lastSeen.store((channel << 16) | (controller << 8) | value, std::memory_order_relaxed);
    if (_learning.load(std::memory_order_relaxed)) {
        // A footswitch sends its press (127) then its release (0): either is enough.
        int expected = -1;
        _learned.compare_exchange_strong(expected, key(channel, controller));
        return;
    }
    if (_calibrationKey.load(std::memory_order_relaxed) == key(channel, controller)) {
        if (value < _calibrationLow.load(std::memory_order_relaxed)) {
            _calibrationLow.store(value, std::memory_order_relaxed);
        }
        if (value > _calibrationHigh.load(std::memory_order_relaxed)) {
            _calibrationHigh.store(value, std::memory_order_relaxed);
        }
    }
    const int tableIndex = _inUse.load(std::memory_order_relaxed);
    const auto& table = _tables[(size_t)tableIndex];
    for (int index = 0; index < table.count; ++index) {
        const auto& entry = table.entries[(size_t)index];
        if (entry.controller != controller || (entry.channel != 0 && entry.channel != channel)) {
            continue;
        }
        const int previous = _lastValue[(size_t)index];
        _lastValue[(size_t)index] = value;
        const bool pressed = value >= kPressed && previous < kPressed;
        if (entry.action == Action::Parameter) {
            if (entry.onOff) {
                if (entry.toggle && pressed) {
                    listener.stageParameter(entry.parameter->getParameterIndex());
                    entry.parameter->setValueNotifyingHost(entry.parameter->getValue() < 0.5f ? 1.0f : 0.0f);
                } else if (!entry.toggle && (value >= kPressed) != (previous >= kPressed)) {
                    listener.stageParameter(entry.parameter->getParameterIndex());
                    entry.parameter->setValueNotifyingHost(value >= kPressed ? 1.0f : 0.0f);
                }
                continue;
            }
            const float travel = juce::jlimit(0.0f, 1.0f, (float)(value - entry.inLow) / (float)(entry.inHigh - entry.inLow));
            listener.stageParameter(entry.parameter->getParameterIndex());
            entry.parameter->setValueNotifyingHost(entry.outLow + travel * (entry.outHigh - entry.outLow));
            continue;
        }
        if (!pressed) {
            continue;
        }
        switch (entry.action) {
            case Action::LooperMain:
            case Action::LooperStop:
            case Action::LooperUndo:
            case Action::LooperClear:
                listener.stageLooper(entry.action);
                break;
            case Action::TapTempo:
                listener.stageTap(seconds);
                break;
            case Action::Scene:
                post(Action::Scene, entry.scene);
                break;
            case Action::PresetNext:
            case Action::PresetPrevious:
                post(entry.action, 0);
                break;
            default:
                break;
        }
    }
}

void MidiMap::process(const juce::MidiBuffer& midi, int numSamples, double sampleRate, Listener& listener) noexcept {
    const int tableIndex = _active.load(std::memory_order_acquire);
    _inUse.store(tableIndex, std::memory_order_release);
    const int generation = _generation.load(std::memory_order_relaxed);
    if (generation != _lastGeneration) {
        // A new map: forget the press state, so a held switch does not fire on its own.
        _lastGeneration = generation;
        _lastValue.fill(0);
    }
    const double rate = juce::jmax(1.0, sampleRate);
    for (const auto metadata : midi) {
        const auto message = metadata.getMessage();
        const double seconds = (double)(_sampleClock + (std::uint64_t)juce::jmax(0, metadata.samplePosition)) / rate;
        if (message.isController()) {
            handleController(message.getChannel(), message.getControllerNumber(), message.getControllerValue(), seconds, listener);
        } else if (message.isProgramChange()) {
            post(Action::Program, message.getProgramChangeNumber());
        }
    }
    _sampleClock += (std::uint64_t)juce::jmax(0, numSamples);
    _inUse.store(-1, std::memory_order_release);
}

//==============================================================================
double TapTempo::tap(double seconds) noexcept {
    // A pause over two seconds starts a new count.
    if (_count > 0 && seconds - _taps[(size_t)((_count - 1) % (int)_taps.size())] > 2.0) {
        _count = 0;
    }
    if (_count > 0 && seconds <= _taps[(size_t)((_count - 1) % (int)_taps.size())]) {
        return 0.0;
    }
    _taps[(size_t)(_count % (int)_taps.size())] = seconds;
    ++_count;
    const int used = juce::jmin(_count, (int)_taps.size());
    if (used < 2) {
        return 0.0;
    }
    const double newest = _taps[(size_t)((_count - 1) % (int)_taps.size())];
    const double oldest = _taps[(size_t)((_count - used) % (int)_taps.size())];
    const double interval = (newest - oldest) / (double)(used - 1);
    return interval > 0.0 ? juce::jlimit(40.0, 300.0, 60.0 / interval) : 0.0;
}
}  // namespace StageControl
