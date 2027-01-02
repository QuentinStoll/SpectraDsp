#include "PresetManager.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "Localisation.h"
#include "SettingsPath.h"

namespace {
const juce::Identifier formatId{"format"};
const juce::Identifier versionId{"version"};
const juce::Identifier idId{"id"};
const juce::Identifier nameId{"name"};
const juce::Identifier createdAtId{"createdAt"};
const juce::Identifier updatedAtId{"updatedAt"};
const juce::Identifier parametersId{"parameters"};
const juce::Identifier chainLayoutLowId{"chainLayoutLow"};
const juce::Identifier chainLayoutHighId{"chainLayoutHigh"};
const juce::Identifier chainLayoutExtraId{"chainLayoutExtra"};
const juce::Identifier chainBypassId{"chainBypass"};
const juce::Identifier routeHeaderId{"routeHeader"};
const juce::Identifier routePathBId{"routePathB"};
const juce::Identifier routeBypassId{"routeBypass"};
const juce::Identifier ampProfileIdId{"ampProfileId"};
const juce::Identifier irProfileIdId{"irProfileId"};
const juce::Identifier pedalProfileIdId{"pedalProfileId"};
const juce::Identifier blockProgramsId{"blockPrograms"};
const juce::Identifier scenesId{"scenes"};
const juce::Identifier setlistId{"setlist"};
const juce::Identifier currentPresetIdId{"currentPresetId"};
const juce::Identifier authorId{"author"};
const juce::Identifier descriptionId{"description"};
const juce::Identifier tagsId{"tags"};
const juce::Identifier capturesId{"captures"};
const juce::Identifier kindId{"kind"};
const juce::Identifier titleId{"title"};
const juce::Identifier chainId{"chain"};
const juce::Identifier sourceId{"source"};
const juce::Identifier orderId{"order"};

constexpr int kMaxTags = 8;
constexpr int kMaxDescription = 2000;

juce::Array<juce::var> toArray(const juce::StringArray& values) {
    juce::Array<juce::var> list;
    for (const auto& value : values) {
        list.add(value);
    }
    return list;
}

juce::StringArray readStrings(const juce::var& value, int limit, int maxLength) {
    juce::StringArray result;
    if (auto* list = value.getArray()) {
        for (const auto& item : *list) {
            const auto text = item.toString().trim().substring(0, maxLength);
            if (text.isNotEmpty() && !result.contains(text, true) && result.size() < limit) {
                result.add(text);
            }
        }
    }
    return result;
}

bool isCaptureKind(const juce::String& kind) {
    return kind == "amp" || kind == "pedal" || kind == "ir";
}

const juce::String presetFormat{"spectrapreset"};
constexpr int presetFormatVersion = 1;
}  // namespace

PresetManager::PresetManager(juce::File directory)
    : _directory(std::move(directory)) {
    refresh();
    loadCurrentId();
    loadSetlist();
}

juce::StringArray PresetManager::getSetlist() const {
    // Presets deleted since keep no place in the order.
    juce::StringArray present;
    for (const auto& id : _setlist) {
        if (indexOfId(id) >= 0) {
            present.add(id);
        }
    }
    return present;
}

void PresetManager::setSetlist(const juce::StringArray& presetIds) {
    _setlist = presetIds;
    auto* root = new juce::DynamicObject();
    juce::Array<juce::var> ids;
    for (const auto& id : _setlist) {
        ids.add(id);
    }
    root->setProperty(setlistId, ids);
    const auto file = directory().getChildFile("setlist.json");
    directory().createDirectory();
    const auto temporary = file.getSiblingFile("setlist.json.tmp");
    if (temporary.replaceWithText(juce::JSON::toString(juce::var(root)))) {
        temporary.moveFileTo(file);
    }
    sendChangeMessage();
}

void PresetManager::loadSetlist() {
    _setlist.clear();
    const auto parsed = juce::JSON::parse(directory().getChildFile("setlist.json"));
    if (auto* ids = parsed.getProperty(setlistId, {}).getArray()) {
        for (const auto& id : *ids) {
            if (id.toString().isNotEmpty()) {
                _setlist.add(id.toString());
            }
        }
    }
}

void PresetManager::refresh() {
    _presets.clear();
    const auto folder = directory();
    if (!folder.isDirectory()) {
        return;
    }

    auto files = folder.findChildFiles(juce::File::findFiles, false, "*" + juce::String(fileExtension));
    for (const auto& file : files) {
        if (auto preset = readPreset(file, nullptr)) {
            preset->readOnly = false;
            _presets.push_back(*preset);
        }
    }

    std::sort(_presets.begin(), _presets.end(), [](const Preset& left, const Preset& right) {
        return left.name.compareIgnoreCase(right.name) < 0;
    });

    // Factory presets come after, in the order the marketplace gave them.
    std::vector<Preset> factory;
    const auto factoryFolder = factoryDirectory();
    if (factoryFolder.isDirectory()) {
        for (const auto& file : factoryFolder.findChildFiles(juce::File::findFiles, false, "*" + juce::String(fileExtension))) {
            if (auto preset = readPreset(file, nullptr)) {
                preset->readOnly = true;
                preset->sourceKind = "factory";
                factory.push_back(*preset);
            }
        }
    }
    juce::StringArray order;
    const auto orderFile = juce::JSON::parse(factoryFolder.getChildFile("order.json"));
    const auto orderList = orderFile.getProperty(orderId, {});
    if (auto* ids = orderList.getArray()) {
        for (const auto& id : *ids) {
            order.add(id.toString());
        }
    }
    std::stable_sort(factory.begin(), factory.end(), [&order](const Preset& left, const Preset& right) {
        auto rank = [&order](const Preset& preset) {
            const auto found = order.indexOf(preset.id);
            return found < 0 ? order.size() : found;
        };
        const auto a = rank(left);
        const auto b = rank(right);
        return a != b ? a < b : left.name.compareIgnoreCase(right.name) < 0;
    });
    for (auto& preset : factory) {
        _presets.push_back(std::move(preset));
    }
}

int PresetManager::getCount() const noexcept {
    return static_cast<int>(_presets.size());
}

int PresetManager::getUserCount() const noexcept {
    return static_cast<int>(std::count_if(_presets.begin(), _presets.end(), [](const Preset& preset) { return !preset.readOnly; }));
}

juce::StringArray PresetManager::getNames() const {
    juce::StringArray names;
    for (const auto& preset : _presets) {
        names.add(preset.name);
    }
    return names;
}

const Preset* PresetManager::getPreset(int index) const {
    if (index < 0 || index >= getCount()) {
        return nullptr;
    }
    return &_presets[static_cast<size_t>(index)];
}

int PresetManager::getCurrentIndex() const {
    return indexOfId(_currentPresetId);
}

juce::String PresetManager::getCurrentId() const {
    return _currentPresetId;
}

int PresetManager::indexOfId(const juce::String& presetId) const {
    if (presetId.isEmpty()) {
        return -1;
    }
    for (int index = 0; index < getCount(); ++index) {
        if (_presets[static_cast<size_t>(index)].id == presetId) {
            return index;
        }
    }
    return -1;
}

bool PresetManager::isNameTaken(const juce::String& name, const juce::String& ignoredId) const {
    const auto trimmed = name.trim();
    // Factory presets live in their own section: a user preset may share a factory name.
    return std::any_of(_presets.begin(), _presets.end(), [&](const Preset& preset) {
        return !preset.readOnly && preset.id != ignoredId && preset.name.trim().equalsIgnoreCase(trimmed);
    });
}

juce::String PresetManager::makeCopyName(const juce::String& sourceName) const {
    const auto base = tr("{0} copy", {sourceName.trim()});
    if (!isNameTaken(base)) {
        return base;
    }
    for (int suffix = 2;; ++suffix) {
        const auto candidate = base + " " + juce::String(suffix);
        if (!isNameTaken(candidate)) {
            return candidate;
        }
    }
}

bool PresetManager::savePreset(Preset& preset, juce::String* errorMessage) {
    if (preset.readOnly) {
        setError(errorMessage, tr("Factory presets cannot be changed. Save a copy instead."));
        return false;
    }
    const auto folder = directory();
    if (!folder.isDirectory() && !folder.createDirectory().wasOk()) {
        setError(errorMessage, tr("Could not create the preset folder."));
        return false;
    }

    if (preset.id.isEmpty()) {
        preset.id = juce::Uuid().toDashedString();
    }
    if (preset.name.trim().isEmpty()) {
        preset.name = "Preset " + juce::String(getUserCount() + 1);
    } else {
        preset.name = preset.name.trim();
    }

    const auto now = timestamp();
    if (preset.createdAt.isEmpty()) {
        preset.createdAt = now;
    }
    preset.updatedAt = now;
    preset.file = fileForId(preset.id);

    if (!writePreset(preset, errorMessage)) {
        return false;
    }

    refresh();
    sendChangeMessage();
    return true;
}

bool PresetManager::renamePreset(int index, const juce::String& newName, juce::String* errorMessage) {
    const auto* source = getPreset(index);
    if (source == nullptr) {
        setError(errorMessage, tr("Preset not found."));
        return false;
    }
    const auto trimmed = newName.trim();
    if (trimmed.isEmpty()) {
        setError(errorMessage, tr("The preset name cannot be empty."));
        return false;
    }
    if (isNameTaken(trimmed, source->id)) {
        setError(errorMessage, tr("A preset named \"{0}\" already exists.", {trimmed}));
        return false;
    }

    if (source->readOnly) {
        setError(errorMessage, tr("Factory presets cannot be changed. Save a copy instead."));
        return false;
    }
    auto renamed = *source;
    renamed.name = trimmed;
    return savePreset(renamed, errorMessage);
}

bool PresetManager::duplicatePreset(int index, juce::String* newPresetId, juce::String* errorMessage) {
    const auto* source = getPreset(index);
    if (source == nullptr) {
        setError(errorMessage, tr("Preset not found."));
        return false;
    }

    auto copy = *source;
    copy.id.clear();
    copy.createdAt.clear();
    // A factory preset becomes the user's under its own name, when it is free.
    copy.name = source->readOnly && !isNameTaken(source->name) ? source->name : makeCopyName(source->name);
    copy.readOnly = false;
    if (source->readOnly) {
        copy.sourceKind.clear();
        copy.sourceId.clear();
    }
    if (!savePreset(copy, errorMessage)) {
        return false;
    }
    if (newPresetId != nullptr) {
        *newPresetId = copy.id;
    }
    return true;
}

bool PresetManager::deletePreset(int index, juce::String* errorMessage) {
    const auto* preset = getPreset(index);
    if (preset == nullptr) {
        setError(errorMessage, tr("Preset not found."));
        return false;
    }

    if (preset->readOnly) {
        setError(errorMessage, tr("Factory presets cannot be changed. Save a copy instead."));
        return false;
    }
    const auto deletedId = preset->id;
    if (!preset->file.deleteFile()) {
        setError(errorMessage, tr("Could not delete the preset."));
        return false;
    }

    if (deletedId == _currentPresetId) {
        clearCurrentPreset();
    }

    refresh();
    sendChangeMessage();
    return true;
}

void PresetManager::setCurrentPresetId(const juce::String& presetId) {
    const auto trimmed = presetId.trim();
    if (trimmed.isEmpty()) {
        clearCurrentPreset();
        return;
    }

    const auto previous = _currentPresetId;
    _currentPresetId = trimmed;
    if (getCurrentIndex() < 0) {
        _currentPresetId = previous;
        return;
    }

    if (_currentPresetId != previous) {
        saveCurrentId();
        sendChangeMessage();
    }
}

void PresetManager::clearCurrentPreset() {
    if (_currentPresetId.isEmpty()) {
        return;
    }
    _currentPresetId.clear();
    saveCurrentId();
    sendChangeMessage();
}

juce::File PresetManager::directory() const {
    if (_directory != juce::File{}) {
        return _directory;
    }
    return getSettingsFolder().getChildFile("Presets");
}

juce::File PresetManager::factoryDirectory() const {
    return directory().getChildFile("Factory");
}

juce::File PresetManager::settingsFile() const {
    return directory().getChildFile("current.json");
}

juce::File PresetManager::fileForId(const juce::String& presetId) const {
    return directory().getChildFile(presetId + fileExtension);
}

juce::var PresetManager::toJson(const Preset& preset, bool shared) const {
    auto root = std::make_unique<juce::DynamicObject>();
    root->setProperty(formatId, presetFormat);
    root->setProperty(versionId, presetFormatVersion);
    root->setProperty(idId, preset.id);
    root->setProperty(nameId, preset.name);
    root->setProperty(createdAtId, preset.createdAt);
    root->setProperty(updatedAtId, preset.updatedAt);
    root->setProperty(chainLayoutLowId, static_cast<int>(preset.chainLayout & 0xFFFFFFFFu));
    root->setProperty(chainLayoutHighId, static_cast<int>((preset.chainLayout >> 32) & 0xFFFFFFFFu));
    if (preset.chainLayoutExtra != 0) {
        root->setProperty(chainLayoutExtraId, static_cast<int>(preset.chainLayoutExtra));
    }
    root->setProperty(chainBypassId, static_cast<int>(preset.chainBypass));
    root->setProperty(routeHeaderId, static_cast<int>(preset.routeHeader));
    root->setProperty(routePathBId, static_cast<int>(preset.routePathB));
    root->setProperty(routeBypassId, static_cast<int>(preset.routeBypass));
    root->setProperty(ampProfileIdId, preset.ampProfileId);
    root->setProperty(irProfileIdId, preset.irProfileId);
    root->setProperty(pedalProfileIdId, preset.pedalProfileId);
    root->setProperty(blockProgramsId, preset.blockPrograms);
    if (preset.scenes.isNotEmpty()) {
        root->setProperty(scenesId, preset.scenes);
    }
    if (preset.author.isNotEmpty()) {
        root->setProperty(authorId, preset.author);
    }
    if (preset.description.isNotEmpty()) {
        root->setProperty(descriptionId, preset.description);
    }
    if (!preset.tags.isEmpty()) {
        root->setProperty(tagsId, toArray(preset.tags));
    }
    if (!preset.chain.isEmpty()) {
        root->setProperty(chainId, toArray(preset.chain));
    }
    juce::Array<juce::var> captures;
    for (const auto& capture : preset.captures) {
        auto item = std::make_unique<juce::DynamicObject>();
        item->setProperty(idId, capture.id);
        item->setProperty(kindId, capture.kind);
        item->setProperty(titleId, capture.title);
        captures.add(juce::var(item.release()));
    }
    if (!captures.isEmpty()) {
        root->setProperty(capturesId, captures);
    }
    if (!shared && preset.sourceKind.isNotEmpty()) {
        auto source = std::make_unique<juce::DynamicObject>();
        source->setProperty(kindId, preset.sourceKind);
        source->setProperty(idId, preset.sourceId);
        root->setProperty(sourceId, juce::var(source.release()));
    }

    auto parameters = std::make_unique<juce::DynamicObject>();
    for (int index = 0; index < preset.parameters.size(); ++index) {
        parameters->setProperty(preset.parameters.getName(index), preset.parameters.getValueAt(index));
    }
    root->setProperty(parametersId, juce::var(parameters.release()));
    return juce::var(root.release());
}

bool PresetManager::writePreset(const Preset& preset, juce::String* errorMessage) const {
    if (preset.file.replaceWithText(juce::JSON::toString(toJson(preset, false), false))) {
        return true;
    }

    setError(errorMessage, tr("Could not write the preset."));
    return false;
}

std::optional<Preset> PresetManager::readPreset(const juce::File& file, juce::String* errorMessage) const {
    if (file.getSize() > 4 * 1024 * 1024) {
        setError(errorMessage, tr("Unsupported preset file: {0}", {file.getFileName()}));
        return std::nullopt;
    }
    auto preset = parsePreset(file.loadFileAsString(), file.getFileName(), errorMessage);
    if (preset) {
        preset->file = file;
        if (preset->id.isEmpty()) {
            preset->id = file.getFileNameWithoutExtension();
        }
        if (preset->name.isEmpty()) {
            preset->name = preset->id;
        }
    }
    return preset;
}

std::optional<Preset> PresetManager::parsePreset(const juce::String& text,
                                                 const juce::String& label,
                                                 juce::String* errorMessage) const {
    if (text.getNumBytesAsUTF8() > 4 * 1024 * 1024) {
        setError(errorMessage, tr("Unsupported preset file: {0}", {label}));
        return std::nullopt;
    }
    const auto parsed = juce::JSON::parse(text);
    auto* root = parsed.getDynamicObject();
    if (root == nullptr || root->getProperty(formatId).toString() != presetFormat) {
        setError(errorMessage, tr("Unsupported preset file: {0}", {label}));
        return std::nullopt;
    }

    for (const auto& key : {versionId, chainLayoutLowId, chainLayoutHighId, chainLayoutExtraId, chainBypassId,
                            routeHeaderId, routePathBId, routeBypassId}) {
        if (!root->hasProperty(key)) {
            continue;
        }
        const auto value = root->getProperty(key);
        if (!value.isInt() && !value.isInt64()) {
            setError(errorMessage, tr("Unsupported preset file: {0}", {label}));
            return std::nullopt;
        }
        const auto number = static_cast<juce::int64>(value);
        if (number < std::numeric_limits<int>::min() || number > std::numeric_limits<int>::max()) {
            setError(errorMessage, tr("Unsupported preset file: {0}", {label}));
            return std::nullopt;
        }
    }

    const auto version = root->getProperty(versionId);
    if (!version.isVoid() && static_cast<int>(version) != presetFormatVersion) {
        setError(errorMessage, tr("Unsupported preset version: {0}", {label}));
        return std::nullopt;
    }

    Preset preset;
    preset.id = root->getProperty(idId).toString();
    preset.name = root->getProperty(nameId).toString().trim().substring(0, 80);
    preset.createdAt = root->getProperty(createdAtId).toString();
    preset.updatedAt = root->getProperty(updatedAtId).toString();

    const auto low = static_cast<std::uint32_t>(static_cast<int>(root->getProperty(chainLayoutLowId)));
    const auto high = static_cast<std::uint32_t>(static_cast<int>(root->getProperty(chainLayoutHighId)));
    preset.chainLayout = (static_cast<std::uint64_t>(high) << 32) | static_cast<std::uint64_t>(low);
    preset.chainLayoutExtra = static_cast<std::uint16_t>(static_cast<int>(root->hasProperty(chainLayoutExtraId) ? root->getProperty(chainLayoutExtraId) : juce::var(0)) & 0x0FFF);
    preset.chainBypass = static_cast<std::uint16_t>(static_cast<int>(root->getProperty(chainBypassId)) & 0x0FFF);
    preset.routeHeader = static_cast<std::uint32_t>(static_cast<int>(root->getProperty(routeHeaderId)));
    preset.routePathB = static_cast<std::uint32_t>(static_cast<int>(root->getProperty(routePathBId)));
    preset.routeBypass = static_cast<std::uint8_t>(static_cast<int>(root->getProperty(routeBypassId)) & 0x3F);
    preset.ampProfileId = root->getProperty(ampProfileIdId).toString();
    preset.irProfileId = root->getProperty(irProfileIdId).toString();
    preset.pedalProfileId = root->getProperty(pedalProfileIdId).toString();
    preset.blockPrograms = root->getProperty(blockProgramsId).toString();
    preset.scenes = root->getProperty(scenesId).toString();
    preset.author = root->getProperty(authorId).toString().trim().substring(0, 80);
    preset.description = root->getProperty(descriptionId).toString().trim().substring(0, kMaxDescription);
    preset.tags = readStrings(root->getProperty(tagsId), kMaxTags, 24);
    preset.chain = readStrings(root->getProperty(chainId), 64, 48);
    if (auto* list = root->getProperty(capturesId).getArray()) {
        for (const auto& item : *list) {
            PresetCapture capture;
            capture.id = item.getProperty(idId, {}).toString().trim();
            capture.kind = item.getProperty(kindId, {}).toString();
            capture.title = item.getProperty(titleId, {}).toString().trim().substring(0, 120);
            if (capture.id.isNotEmpty() && isCaptureKind(capture.kind)) {
                preset.captures.push_back(capture);
            }
        }
    }
    const auto source = root->getProperty(sourceId);
    preset.sourceKind = source.getProperty(kindId, {}).toString();
    preset.sourceId = source.getProperty(idId, {}).toString();

    const auto parameters = root->getProperty(parametersId);
    if (auto* object = parameters.getDynamicObject()) {
        const auto& properties = object->getProperties();
        for (int index = 0; index < properties.size(); ++index) {
            const auto& value = properties.getValueAt(index);
            // Values are numbers. Anything else in a file from elsewhere is dropped.
            if (value.isInt() || value.isInt64() || value.isBool() ||
                (value.isDouble() && std::abs(static_cast<double>(value)) <= std::numeric_limits<float>::max())) {
                preset.parameters.set(properties.getName(index), value);
            }
        }
    }

    return preset;
}

juce::String PresetManager::toSharedText(const Preset& preset) const {
    auto shared = preset;
    shared.readOnly = false;
    return juce::JSON::toString(toJson(shared, true), false);
}

bool PresetManager::exportPreset(int index, const juce::File& target, juce::String* errorMessage) const {
    const auto* preset = getPreset(index);
    if (preset == nullptr) {
        setError(errorMessage, tr("Preset not found."));
        return false;
    }
    if (!target.replaceWithText(toSharedText(*preset))) {
        setError(errorMessage, tr("Could not write the preset."));
        return false;
    }
    return true;
}

bool PresetManager::importPresetText(const juce::String& text,
                                     const juce::String& sourceKind,
                                     const juce::String& sourceIdValue,
                                     juce::String* newPresetId,
                                     juce::String* errorMessage) {
    auto parsed = parsePreset(text, tr("this file"), errorMessage);
    if (!parsed) {
        return false;
    }

    auto preset = *parsed;
    preset.readOnly = false;
    preset.sourceKind = sourceKind;
    preset.sourceId = sourceKind.isNotEmpty() ? sourceIdValue : juce::String{};
    preset.id.clear();
    preset.createdAt.clear();

    // The same marketplace preset taken twice updates the first copy.
    const Preset* existing = nullptr;
    if (preset.sourceKind.isNotEmpty() && preset.sourceId.isNotEmpty()) {
        for (const auto& candidate : _presets) {
            if (!candidate.readOnly && candidate.sourceKind == preset.sourceKind && candidate.sourceId == preset.sourceId) {
                existing = &candidate;
                break;
            }
        }
    }
    if (existing != nullptr) {
        preset.id = existing->id;
        preset.name = existing->name;
        preset.createdAt = existing->createdAt;
    } else {
        if (preset.name.isEmpty()) {
            preset.name = tr("Imported preset");
        }
        if (isNameTaken(preset.name)) {
            int suffix = 2;
            while (isNameTaken(preset.name + " (" + juce::String(suffix) + ")")) {
                ++suffix;
            }
            preset.name = preset.name + " (" + juce::String(suffix) + ")";
        }
    }

    if (!savePreset(preset, errorMessage)) {
        return false;
    }
    if (newPresetId != nullptr) {
        *newPresetId = preset.id;
    }
    return true;
}

bool PresetManager::importPresetFile(const juce::File& source, juce::String* newPresetId, juce::String* errorMessage) {
    constexpr juce::int64 maxPresetBytes = 4LL * 1024 * 1024;
    if (!source.existsAsFile() || source.getSize() > maxPresetBytes) {
        setError(errorMessage, tr("Unsupported preset file: {0}", {source.getFileName()}));
        return false;
    }
    return importPresetText(source.loadFileAsString(), {}, {}, newPresetId, errorMessage);
}

int PresetManager::installFactoryPresets(const std::vector<std::pair<juce::String, juce::String>>& documents) {
    const auto folder = factoryDirectory();
    if (!folder.isDirectory() && !folder.createDirectory().wasOk()) {
        return 0;
    }

    juce::StringArray kept;
    juce::Array<juce::var> order;
    for (const auto& [marketplaceId, text] : documents) {
        auto parsed = parsePreset(text, marketplaceId, nullptr);
        const auto safe = marketplaceId.retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-");
        if (!parsed || safe.isEmpty()) {
            continue;
        }
        auto preset = *parsed;
        preset.id = "factory-" + safe;
        preset.sourceKind = "factory";
        preset.sourceId = safe;
        preset.readOnly = false;
        if (preset.name.isEmpty()) {
            preset.name = tr("Factory preset");
        }
        preset.file = folder.getChildFile(preset.id + fileExtension);
        if (!writePreset(preset, nullptr)) {
            continue;
        }
        kept.add(preset.file.getFileName());
        order.add(preset.id);
    }

    // A preset the marketplace no longer lists leaves the factory set.
    for (const auto& file : folder.findChildFiles(juce::File::findFiles, false, "*" + juce::String(fileExtension))) {
        if (!kept.contains(file.getFileName())) {
            file.deleteFile();
        }
    }
    auto root = std::make_unique<juce::DynamicObject>();
    root->setProperty(orderId, order);
    folder.getChildFile("order.json").replaceWithText(juce::JSON::toString(juce::var(root.release()), false));

    refresh();
    if (getCurrentIndex() < 0 && _currentPresetId.isNotEmpty()) {
        clearCurrentPreset();
    }
    sendChangeMessage();
    return kept.size();
}

juce::StringArray PresetManager::factoryIds() const {
    juce::StringArray ids;
    for (const auto& preset : _presets) {
        if (preset.readOnly) {
            ids.add(preset.id);
        }
    }
    return ids;
}

std::vector<PresetCapture> PresetManager::referencedCaptures(const Preset& preset) {
    std::vector<PresetCapture> found;
    auto add = [&found](const juce::String& id, const juce::String& kind) {
        const auto clean = id.trim();
        if (clean.isEmpty() || clean.endsWith("-cab")) {
            return;
        }
        for (const auto& capture : found) {
            if (capture.id == clean && capture.kind == kind) {
                return;
            }
        }
        found.push_back({clean, kind, {}});
    };

    if (preset.blockPrograms.isNotEmpty()) {
        for (const auto& record : juce::StringArray::fromTokens(preset.blockPrograms, ";", "")) {
            const auto fields = juce::StringArray::fromTokens(record, "~", "");
            if (fields.size() >= 8 && fields[0] == "p") {
                add(fields[7], "pedal");
            } else if (fields.size() >= 8 && fields[0] == "a") {
                add(fields[7], "amp");
            } else if (fields.size() >= 5 && fields[0] == "c") {
                add(fields[4], "ir");
            }
        }
    }
    add(preset.ampProfileId, "amp");
    add(preset.pedalProfileId, "pedal");
    add(preset.irProfileId, "ir");
    return found;
}

void PresetManager::loadCurrentId() {
    _currentPresetId.clear();
    if (!settingsFile().existsAsFile()) {
        return;
    }
    const auto parsed = juce::JSON::parse(settingsFile().loadFileAsString());
    if (auto* object = parsed.getDynamicObject()) {
        _currentPresetId = object->getProperty(currentPresetIdId).toString().trim();
    }
}

void PresetManager::saveCurrentId() const {
    const auto folder = directory();
    if (!folder.isDirectory() && !folder.createDirectory().wasOk()) {
        return;
    }
    auto object = std::make_unique<juce::DynamicObject>();
    object->setProperty(currentPresetIdId, _currentPresetId);
    settingsFile().replaceWithText(juce::JSON::toString(juce::var(object.release()), false));
}

juce::String PresetManager::timestamp() {
    return juce::Time::getCurrentTime().toISO8601(true);
}

void PresetManager::setError(juce::String* errorMessage, const juce::String& message) {
    if (errorMessage != nullptr) {
        *errorMessage = message;
    }
}
