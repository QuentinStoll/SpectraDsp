#include "ProfileCatalog.h"

#include <algorithm>
#include <utility>

#include "KeyVault.h"
#include "Localisation.h"
#include "SettingsPath.h"
#include "SpectraEngine.h"

namespace {
const juce::Identifier profilesId{"profiles"};
const juce::Identifier idId{"id"};
const juce::Identifier titleId{"title"};
const juce::Identifier kindId{"kind"};
const juce::Identifier conditionProfileId{"conditionProfile"};
const juce::Identifier conditionAmountId{"conditionAmount"};
const juce::Identifier localId{"local"};
const juce::Identifier authorId{"author"};
const juce::Identifier summaryId{"summary"};
const juce::Identifier badgeId{"badge"};
const juce::Identifier coverId{"coverUrl"};
const juce::Identifier packId{"packId"};
const juce::Identifier packTitleId{"packTitle"};
const juce::Identifier soundNameId{"soundName"};
const juce::Identifier gainId{"gain"};
const juce::Identifier variantId{"variant"};
const juce::Identifier settingsId{"settings"};
const juce::Identifier nameId{"name"};
const juce::Identifier valueId{"value"};
const juce::Identifier keyId{"key"};
const juce::Identifier factoryId{"factory"};

void writeSound(juce::DynamicObject& object, const ProfileCatalog::Sound& sound) {
    if (sound.packId.isEmpty()) {
        return;
    }
    object.setProperty(packId, sound.packId);
    object.setProperty(packTitleId, sound.packTitle);
    object.setProperty(soundNameId, sound.name);
    object.setProperty(gainId, sound.gain);
    object.setProperty(variantId, sound.variant);
    juce::Array<juce::var> settings;
    for (const auto& knob : sound.settings) {
        auto item = std::make_unique<juce::DynamicObject>();
        item->setProperty(nameId, knob.name);
        item->setProperty(valueId, knob.value);
        settings.add(juce::var(item.release()));
    }
    object.setProperty(settingsId, settings);
}

ProfileCatalog::Sound readSound(const juce::DynamicObject& object) {
    ProfileCatalog::Sound sound;
    sound.packId = object.getProperty(packId).toString();
    sound.packTitle = object.getProperty(packTitleId).toString();
    sound.name = object.getProperty(soundNameId).toString();
    sound.gain = object.getProperty(gainId).toString();
    sound.variant = object.getProperty(variantId).toString();
    const auto settings = object.getProperty(settingsId);
    if (auto* list = settings.getArray()) {
        for (const auto& item : *list) {
            if (auto* knob = item.getDynamicObject()) {
                sound.settings.push_back({knob->getProperty(nameId).toString(),
                                          static_cast<float>(static_cast<double>(knob->getProperty(valueId)))});
            }
        }
    }
    return sound;
}

juce::String kindToString(ProfileCatalog::Kind kind) {
    return ProfileCatalog::nameOf(kind);
}

ProfileCatalog::Kind kindFromString(const juce::String& kind) {
    return ProfileCatalog::kindFromName(kind);
}
}  // namespace

juce::String ProfileCatalog::nameOf(Kind kind) {
    if (kind == Kind::Ir) {
        return "ir";
    }
    if (kind == Kind::Pedal) {
        return "pedal";
    }
    return "amp";
}

ProfileCatalog::Kind ProfileCatalog::kindFromName(const juce::String& name) {
    if (name == "ir") {
        return Kind::Ir;
    }
    if (name == "pedal") {
        return Kind::Pedal;
    }
    return Kind::Amp;
}

ProfileCatalog::ProfileCatalog(juce::File directory)
    : _directory(std::move(directory)) {
    loadIndex();
}

ProfileCatalog::~ProfileCatalog() {
    wipeKeys();
}

void ProfileCatalog::syncAccount(const std::vector<Listing>& listings) {
    std::vector<Entry> next;
    for (const auto& existing : _entries) {
        if (existing.local || existing.factory) {
            next.push_back(existing);
        }
    }

    for (const auto& listing : listings) {
        if (listing.id.isEmpty()) {
            continue;
        }

        Entry entry;
        entry.id = listing.id;
        entry.title = listing.title.isNotEmpty() ? listing.title : listing.id;
        entry.kind = listing.kind;
        entry.author = listing.author;
        entry.summary = listing.summary;
        entry.badge = listing.badge;
        entry.coverUrl = listing.coverUrl;
        entry.conditionProfile = listing.conditionProfile;
        entry.conditionAmount = listing.conditionAmount;
        entry.sound = listing.sound;
        entry.local = false;
        entry.cipherOnDisk = cipherFile(entry.id, entry.kind).existsAsFile();

        bool replaced = false;
        for (auto& current : next) {
            if (current.id == entry.id && current.kind == entry.kind) {
                entry.factory = current.factory;
                current = entry;
                replaced = true;
                break;
            }
        }
        if (!replaced) {
            next.push_back(entry);
        }
    }

    // Un achat sorti de la bibliothèque perd sa clé.
    for (const auto& existing : _entries) {
        const auto kept = std::any_of(next.begin(), next.end(), [&](const Entry& entry) {
            return entry.id == existing.id && entry.kind == existing.kind;
        });
        if (!kept) {
            forgetKey(keyToken(existing.id, existing.kind));
        }
    }

    _entries = std::move(next);
    saveIndex();
    sendChangeMessage();
}

bool ProfileCatalog::storeCipher(const juce::String& id,
                                 const juce::String& title,
                                 Kind kind,
                                 const juce::MemoryBlock& cipher,
                                 int conditionProfile,
                                 float conditionAmount,
                                 bool local,
                                 juce::String* errorMessage,
                                 bool factory) {
    if (id.isEmpty() || cipher.getSize() == 0) {
        if (errorMessage != nullptr) {
            *errorMessage = tr("This profile has no encrypted data.");
        }
        return false;
    }

    const auto folder = directory();
    if (!folder.isDirectory() && !folder.createDirectory().wasOk()) {
        if (errorMessage != nullptr) {
            *errorMessage = tr("Could not create the profile folder.");
        }
        return false;
    }

    const auto file = cipherFile(id, kind);
    if (!file.replaceWithData(cipher.getData(), cipher.getSize())) {
        if (errorMessage != nullptr) {
            *errorMessage = tr("Could not store the encrypted profile.");
        }
        return false;
    }

    // A clear key must never sit beside the cipher. Drop any leftover from older builds.
    const auto leftoverKey = file.withFileExtension(".key");
    if (leftoverKey.existsAsFile()) {
        leftoverKey.deleteFile();
    }

    auto* entry = findMutable(id, kind);
    if (entry == nullptr) {
        _entries.push_back({});
        entry = &_entries.back();
    }

    entry->id = id;
    entry->title = title.isNotEmpty() ? title : id;
    entry->kind = kind;
    entry->conditionProfile = conditionProfile;
    entry->conditionAmount = conditionAmount;
    entry->cipherOnDisk = true;
    entry->local = local;
    entry->factory = entry->factory || factory;
    if (entry->badge.isEmpty()) {
        entry->badge = kind == Kind::Ir ? "IR" : kind == Kind::Pedal ? "PEDAL"
                                                                     : "AMP";
    }
    if (local && (kind == Kind::Ir || kind == Kind::Pedal) && entry->summary.isEmpty()) {
        entry->summary = tr("Captured in Spectra.");
    }
    saveIndex();
    sendChangeMessage();
    return true;
}

void ProfileCatalog::rememberKey(const juce::String& id, Kind kind, const juce::MemoryBlock& key) {
    if (!SpectraEngine::isProfileKey(key.getSize())) {
        return;
    }

    const auto token = keyToken(id, kind);
    cacheKey(token, key);

    juce::MemoryBlock sealed;
    if (!KeyVault::seal(key, token, sealed)) {
        return;
    }
    const auto* entry = find(id, kind);
    auto object = std::make_unique<juce::DynamicObject>();
    object->setProperty(keyId, sealed.toBase64Encoding());
    object->setProperty(localId, entry != nullptr && entry->local);
    object->setProperty(factoryId, entry != nullptr && entry->factory);
    auto vault = readVault();
    vault.getDynamicObject()->setProperty(juce::Identifier(token), juce::var(object.release()));
    writeVault(vault);
}

void ProfileCatalog::forgetAccountKeys() {
    auto vault = readVault();
    auto& stored = vault.getDynamicObject()->getProperties();
    juce::StringArray kept;
    for (int index = stored.size(); --index >= 0;) {
        const auto name = stored.getName(index);
        const auto value = stored.getValueAt(index);
        if (static_cast<bool>(value.getProperty(localId, false)) || static_cast<bool>(value.getProperty(factoryId, false))) {
            kept.add(name.toString());
        } else {
            vault.getDynamicObject()->removeProperty(name);
        }
    }
    writeVault(vault);
    for (auto it = _keys.begin(); it != _keys.end();) {
        if (kept.contains(it->first)) {
            ++it;
        } else {
            it->second.fillWith(0);
            it = _keys.erase(it);
        }
    }
    sendChangeMessage();
}

void ProfileCatalog::remove(const juce::String& id, Kind kind) {
    cipherFile(id, kind).deleteFile();
    forgetKey(keyToken(id, kind));
    _entries.erase(std::remove_if(_entries.begin(), _entries.end(), [&](const Entry& entry) {
                       return entry.id == id && entry.kind == kind;
                   }),
                   _entries.end());
    saveIndex();
    sendChangeMessage();
}

bool ProfileCatalog::readCipher(const juce::String& id, Kind kind, juce::MemoryBlock& cipher) const {
    cipher.reset();
    const auto file = cipherFile(id, kind);
    return file.existsAsFile() && file.loadFileAsData(cipher) && cipher.getSize() > 0;
}

bool ProfileCatalog::copyKey(const juce::String& id, Kind kind, juce::MemoryBlock& key) const {
    key.reset();
    const auto token = keyToken(id, kind);
    for (const auto& stored : _keys) {
        if (stored.first == token && SpectraEngine::isProfileKey(stored.second.getSize())) {
            key = stored.second;
            return true;
        }
    }

    const auto vault = readVault();
    const auto item = vault.getProperty(juce::Identifier(token), {});
    juce::MemoryBlock sealed;
    if (!sealed.fromBase64Encoding(item.getProperty(keyId, {}).toString()) || !KeyVault::open(sealed, token, key)) {
        return false;
    }
    cacheKey(token, key);
    return true;
}

const ProfileCatalog::Entry* ProfileCatalog::find(const juce::String& id, Kind kind) const {
    for (const auto& entry : _entries) {
        if (entry.id == id && entry.kind == kind) {
            return &entry;
        }
    }
    return nullptr;
}

bool ProfileCatalog::needsFactoryDownload(const juce::String& id, Kind kind) const {
    const auto* entry = find(id, kind);
    if (entry == nullptr || !entry->cipherOnDisk) {
        return true;
    }
    juce::MemoryBlock key;
    const auto hasKey = copyKey(id, kind, key);
    key.fillWith(0);
    return !hasKey;
}

std::vector<ProfileCatalog::Entry> ProfileCatalog::entries(Kind kind) const {
    std::vector<Entry> matches;
    for (const auto& entry : _entries) {
        if (entry.kind == kind) {
            matches.push_back(entry);
        }
    }
    return matches;
}

juce::File ProfileCatalog::directory() const {
    if (_directory != juce::File{}) {
        return _directory;
    }
    return getSettingsFolder().getChildFile("Catalog");
}

juce::File ProfileCatalog::indexFile() const {
    return directory().getChildFile("catalog.json");
}

juce::File ProfileCatalog::cipherFile(const juce::String& id, Kind kind) const {
    const auto prefix = kind == Kind::Ir ? "ir-" : kind == Kind::Pedal ? "pedal-"
                                                                       : "amp-";
    return directory().getChildFile(prefix + safeId(id) + ".spectra");
}

juce::String ProfileCatalog::safeId(const juce::String& id) {
    auto safe = id.retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_");
    return safe.isNotEmpty() ? safe : "profile";
}

juce::String ProfileCatalog::keyToken(const juce::String& id, Kind kind) {
    return kindToString(kind) + ":" + id;
}

void ProfileCatalog::loadIndex() {
    _entries.clear();
    const auto file = indexFile();
    if (!file.existsAsFile()) {
        return;
    }

    const auto parsed = juce::JSON::parse(file.loadFileAsString());
    auto* root = parsed.getDynamicObject();
    if (root == nullptr) {
        return;
    }

    const auto profiles = root->getProperty(profilesId);
    if (auto* list = profiles.getArray()) {
        for (const auto& item : *list) {
            auto* object = item.getDynamicObject();
            if (object == nullptr) {
                continue;
            }
            Entry entry;
            entry.id = object->getProperty(idId).toString();
            entry.title = object->getProperty(titleId).toString();
            entry.kind = kindFromString(object->getProperty(kindId).toString());
            entry.conditionProfile = static_cast<int>(object->getProperty(conditionProfileId));
            entry.conditionAmount = static_cast<float>(static_cast<double>(object->getProperty(conditionAmountId)));
            entry.local = static_cast<bool>(object->getProperty(localId));
            entry.factory = static_cast<bool>(object->getProperty(factoryId));
            entry.author = object->getProperty(authorId).toString();
            entry.summary = object->getProperty(summaryId).toString();
            entry.badge = object->getProperty(badgeId).toString();
            entry.coverUrl = object->getProperty(coverId).toString();
            entry.sound = readSound(*object);
            if (entry.id.isEmpty()) {
                continue;
            }
            if (entry.title.isEmpty()) {
                entry.title = entry.id;
            }
            entry.cipherOnDisk = cipherFile(entry.id, entry.kind).existsAsFile();
            _entries.push_back(entry);
        }
    }
}

void ProfileCatalog::saveIndex() const {
    const auto folder = directory();
    if (!folder.isDirectory() && !folder.createDirectory().wasOk()) {
        return;
    }

    auto list = juce::Array<juce::var>();
    for (const auto& entry : _entries) {
        auto object = std::make_unique<juce::DynamicObject>();
        object->setProperty(idId, entry.id);
        object->setProperty(titleId, entry.title);
        object->setProperty(kindId, kindToString(entry.kind));
        object->setProperty(conditionProfileId, entry.conditionProfile);
        object->setProperty(conditionAmountId, entry.conditionAmount);
        object->setProperty(localId, entry.local);
        object->setProperty(factoryId, entry.factory);
        object->setProperty(authorId, entry.author);
        object->setProperty(summaryId, entry.summary);
        object->setProperty(badgeId, entry.badge);
        object->setProperty(coverId, entry.coverUrl);
        writeSound(*object, entry.sound);
        list.add(juce::var(object.release()));
    }

    auto root = std::make_unique<juce::DynamicObject>();
    root->setProperty(profilesId, list);
    indexFile().replaceWithText(juce::JSON::toString(juce::var(root.release()), false));
}

ProfileCatalog::Entry* ProfileCatalog::findMutable(const juce::String& id, Kind kind) {
    for (auto& entry : _entries) {
        if (entry.id == id && entry.kind == kind) {
            return &entry;
        }
    }
    return nullptr;
}

void ProfileCatalog::cacheKey(const juce::String& token, const juce::MemoryBlock& key) const {
    for (auto& stored : _keys) {
        if (stored.first == token) {
            stored.second.fillWith(0);
            stored.second = key;
            return;
        }
    }
    _keys.emplace_back(token, key);
}

void ProfileCatalog::forgetKey(const juce::String& token) {
    for (auto it = _keys.begin(); it != _keys.end(); ++it) {
        if (it->first == token) {
            it->second.fillWith(0);
            _keys.erase(it);
            break;
        }
    }
    auto vault = readVault();
    if (vault.getDynamicObject()->hasProperty(juce::Identifier(token))) {
        vault.getDynamicObject()->removeProperty(juce::Identifier(token));
        writeVault(vault);
    }
}

juce::File ProfileCatalog::vaultFile() const {
    return directory().getChildFile("keys.vault");
}

juce::var ProfileCatalog::readVault() const {
    const auto file = vaultFile();
    const auto parsed = file.existsAsFile() ? juce::JSON::parse(file.loadFileAsString()) : juce::var{};
    return parsed.getDynamicObject() != nullptr ? parsed : juce::var(new juce::DynamicObject());
}

void ProfileCatalog::writeVault(const juce::var& vault) const {
    const auto folder = directory();
    if (!folder.isDirectory() && !folder.createDirectory().wasOk()) {
        return;
    }
    if (vaultFile().replaceWithText(juce::JSON::toString(vault, false))) {
        keepPrivate(vaultFile());
    }
}

void ProfileCatalog::wipeKeys() {
    for (auto& stored : _keys) {
        stored.second.fillWith(0);
    }
    _keys.clear();
}
