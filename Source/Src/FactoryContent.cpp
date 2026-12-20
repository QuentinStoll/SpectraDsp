#include "FactoryContent.h"

#include "Localisation.h"
#include "SpectraEngine.h"

FactoryContent::FactoryContent(std::shared_ptr<Marketplace::HttpTransport> transport)
    : _client(std::move(transport)) {}

FactoryContent::~FactoryContent() {
    _alive->store(false);
    _jobs.removeAllJobs(true, 10000);
}

ProfileCatalog::Kind FactoryContent::kindOf(const Marketplace::LibraryItem& item) {
    if (item.kind == "ir") {
        return ProfileCatalog::Kind::Ir;
    }
    if (item.kind == "pedal") {
        return ProfileCatalog::Kind::Pedal;
    }
    return ProfileCatalog::Kind::Amp;
}

FactoryContent::Download FactoryContent::downloadSounds(const Marketplace::Client& client,
                                                        const std::vector<Marketplace::LibraryItem>& items,
                                                        const juce::String& deviceId) {
    Download result;
    for (const auto& item : items) {
        Sound sound;
        sound.item = item;
        sound.kind = kindOf(item);
        const auto isIr = sound.kind == ProfileCatalog::Kind::Ir;
        const auto url = isIr && item.irFileUrl.isNotEmpty() ? item.irFileUrl : item.fileUrl;
        if (url.isEmpty()) {
            result.error = tr("A factory sound is not ready yet.");
            continue;
        }
        const auto downloaded = client.download(url, {});
        if (downloaded.status != Marketplace::Status::Success) {
            result.error = downloaded.message.isNotEmpty() ? downloaded.message : tr("A download failed.");
            continue;
        }
        sound.cipher = downloaded.body;

        const auto keyResult = client.factoryKey(item.id, deviceId);
        juce::MemoryOutputStream decoded;
        const auto hasKey = keyResult.status == Marketplace::Status::Success &&
                            juce::Base64::convertFromBase64(decoded, keyResult.message) &&
                            SpectraEngine::isProfileKey(decoded.getDataSize());
        if (hasKey) {
            sound.key = decoded.getMemoryBlock();
        } else if (!isIr) {
            // Un modèle sans sa clé ne s'ouvrira pas : inutile de le garder.
            result.error = keyResult.message.isNotEmpty() ? keyResult.message : tr("Could not open a factory sound.");
            sound.cipher.fillWith(0);
            continue;
        }

        if (!isIr && item.hasSeparateIr && !item.hasIntegratedIr) {
            const auto impulse = client.download(item.irFileUrl, {});
            if (impulse.status == Marketplace::Status::Success) {
                sound.cab = impulse.body;
            } else {
                result.error = tr("Could not download a cabinet.");
            }
        }
        result.sounds.push_back(std::move(sound));
    }
    return result;
}

void FactoryContent::sync(const juce::String& deviceId, Hooks hooks) {
    if (_running.exchange(true)) {
        return;
    }

    auto alive = _alive;
    auto shared = std::make_shared<Hooks>(std::move(hooks));
    _jobs.addJob([this, alive, shared, deviceId]() {
        auto listing = std::make_shared<Marketplace::FactoryResult>(_client.fetchFactory());
        juce::MessageManager::callAsync([this, alive, shared, listing, deviceId]() {
            if (!alive->load()) {
                return;
            }
            if (listing->status != Marketplace::Status::Success) {
                _running.store(false);
                if (shared->finished) {
                    shared->finished(0, 0, listing->message);
                }
                return;
            }

            std::vector<Marketplace::LibraryItem> wanted;
            for (const auto& item : listing->captures) {
                if (!shared->needsDownload || shared->needsDownload(item.id, kindOf(item))) {
                    wanted.push_back(item);
                }
            }

            _jobs.addJob([this, alive, shared, listing, wanted, deviceId]() {
                auto download = std::make_shared<Download>(downloadSounds(_client, wanted, deviceId));
                juce::MessageManager::callAsync([this, alive, shared, listing, download]() {
                    if (!alive->load()) {
                        return;
                    }
                    auto error = download->error;
                    int stored = 0;
                    for (auto& sound : download->sounds) {
                        juce::String storeError;
                        if (shared->store && shared->store(sound, &storeError)) {
                            ++stored;
                        } else if (error.isEmpty()) {
                            error = storeError;
                        }
                        sound.cipher.fillWith(0);
                        sound.key.fillWith(0);
                        sound.cab.fillWith(0);
                    }

                    std::vector<std::pair<juce::String, juce::String>> documents;
                    for (const auto& preset : listing->presets) {
                        documents.emplace_back(preset.id, preset.document);
                    }
                    // Une liste vide garde l'usine déjà installée : mieux vaut un vieux preset que plus rien.
                    const auto installed = shared->installPresets && !documents.empty() ? shared->installPresets(documents) : 0;
                    _running.store(false);
                    if (shared->finished) {
                        shared->finished(installed, stored, error);
                    }
                });
            });
        });
    });
}
