#include "Views/ProfilView.h"

#include <algorithm>

#include "Localisation.h"
#include "Stylesheet.h"

namespace {
constexpr int kColumnGap = 20;
constexpr int kSideMargin = 12;
constexpr int kBottomMargin = 16;

std::vector<ProfileCatalog::Listing> listingsFromAccount(const std::vector<Marketplace::LibraryItem>& items) {
    std::vector<ProfileCatalog::Listing> listings;
    for (const auto& item : items) {
        if (item.id.isEmpty()) {
            continue;
        }

        ProfileCatalog::Listing listing;
        listing.id = item.id;
        listing.title = item.title;
        listing.author = item.authorName;
        listing.summary = item.summary;
        listing.badge = Marketplace::badgeFor(item);
        listing.coverUrl = item.coverUrl;
        listing.conditionProfile = Marketplace::conditionProfileIndex(item.conditionProfile);
        listing.conditionAmount = item.conditionAmount;
        if (item.packId.isNotEmpty() && item.profileTitle.isNotEmpty()) {
            listing.sound = {item.packId, item.packTitle, item.profileTitle, item.gainLevel, item.variant, item.settings};
        }
        if (item.kind == "ir") {
            listing.kind = ProfileCatalog::Kind::Ir;
            listings.push_back(listing);
            continue;
        }
        if (item.kind == "pedal") {
            listing.kind = ProfileCatalog::Kind::Pedal;
            listings.push_back(listing);
            if (item.hasSeparateIr && !item.hasIntegratedIr) {
                ProfileCatalog::Listing impulse = listing;
                impulse.id = item.id + "-cab";
                impulse.title = item.title + " IR";
                impulse.kind = ProfileCatalog::Kind::Ir;
                impulse.badge = "IR";
                impulse.conditionProfile = 0;
                impulse.conditionAmount = 0.0f;
                impulse.sound.gain.clear();
                impulse.sound.variant.clear();
                impulse.sound.settings.clear();
                listings.push_back(impulse);
            }
            continue;
        }

        listing.kind = ProfileCatalog::Kind::Amp;
        listings.push_back(listing);
        if (item.hasSeparateIr && !item.hasIntegratedIr) {
            ProfileCatalog::Listing impulse = listing;
            impulse.id = item.id + "-cab";
            impulse.title = item.title + " IR";
            impulse.kind = ProfileCatalog::Kind::Ir;
            impulse.badge = "IR";
            impulse.conditionProfile = 0;
            impulse.conditionAmount = 0.0f;
            impulse.sound.gain.clear();
            impulse.sound.variant.clear();
            impulse.sound.settings.clear();
            listings.push_back(impulse);
        }
    }
    return listings;
}

bool isDownloaded(const ProfileCatalog& catalog, const Marketplace::LibraryItem& item) {
    const auto kind = ProfileCatalog::kindFromName(item.kind);
    const auto* entry = catalog.find(item.id, kind);
    if (entry == nullptr || !entry->cipherOnDisk) {
        return false;
    }
    if (item.kind != "amp" && item.kind != "pedal") {
        return true;
    }
    juce::MemoryBlock key;
    const auto unlocked = catalog.copyKey(item.id, kind, key);
    key.fillWith(0);
    return unlocked;
}
}  // namespace

ProfilView::ProfilView(ProfilerAudioProcessor& p)
    : _audioProcessor(p),
      _presetPanel(p) {
    addAndMakeVisible(_presetPanel);
    addAndMakeVisible(_marketplacePanel);
    addAndMakeVisible(_accountPanel);
    _accountPanel.setDeviceId(_audioProcessor.spectraDeviceId());
    addChildComponent(_notificationBanner);

    _presetPanel.onPresetLoaded = [this](const juce::String& warning) {
        if (onPresetLoaded) {
            onPresetLoaded(warning);
        }
    };
    _presetPanel.onStatus = [this](const juce::String& message, bool success) { showMessage(message, success); };
    _presetPanel.onPresetsChanged = [this]() {
        _accountPanel.setSavedPresetCount(_audioProcessor.getPresetManager().getUserCount());
    };
    _accountPanel.setSavedPresetCount(_audioProcessor.getPresetManager().getUserCount());

    _marketplacePanel.onDownloadClicked = [this](const std::vector<juce::String>& ids) {
        if (ids.size() == 1) {
            _accountPanel.downloadById(ids.front());
            return;
        }
        _accountPanel.downloadSounds(ids, [this](bool success, const juce::String& message) {
            showMessage(message, success);
            refreshMarketplace();
        });
    };

    _accountPanel.onStateChanged = [this, previous = _accountPanel.getLibraryState()]() mutable {
        const auto current = _accountPanel.getLibraryState();
        if (previous != current) {
            if (current == MarketplaceAccountPanel::LibraryState::Failed)
                _audioProcessor.logAction(Log::LogLevel::Warning, Log::LogCategory::Io, "Library refresh failed. Check connectivity.");
            else if (current == MarketplaceAccountPanel::LibraryState::Ready)
                _audioProcessor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Library ready.");
            previous = current;
        }
        refreshMarketplace();
    };
    _accountPanel.onLibraryChanged = [this](const std::vector<Marketplace::LibraryItem>& items) {
        auto listings = listingsFromAccount(items);
        auto& catalog = _audioProcessor.getProfileCatalog();
        for (auto& listing : listings) {
            if (listing.kind == ProfileCatalog::Kind::Amp && catalog.find(listing.id, ProfileCatalog::Kind::Pedal) != nullptr) {
                listing.kind = ProfileCatalog::Kind::Pedal;
                listing.badge = "PEDAL";
            }
        }
        catalog.syncAccount(listings);
    };
    _accountPanel.onSessionEnded = [this]() {
        _audioProcessor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Library session ended.");
        _audioProcessor.getProfileCatalog().forgetAccountKeys();
    };
    _accountPanel.onMissingKeys = [this]() {
        const auto& catalog = _audioProcessor.getProfileCatalog();
        std::vector<juce::String> ids;
        for (const auto kind : {ProfileCatalog::Kind::Amp, ProfileCatalog::Kind::Pedal, ProfileCatalog::Kind::Ir}) {
            for (const auto& entry : catalog.entries(kind)) {
                juce::MemoryBlock key;
                if (entry.cipherOnDisk && !entry.local && !entry.factory && !entry.id.endsWith("-cab") &&
                    !catalog.copyKey(entry.id, kind, key)) {
                    ids.push_back(entry.id);
                }
                key.fillWith(0);
            }
        }
        return ids;
    };
    _accountPanel.onKeyFetched = [this](const juce::String& id, const juce::MemoryBlock& key) {
        auto& catalog = _audioProcessor.getProfileCatalog();
        for (const auto kind : {ProfileCatalog::Kind::Amp, ProfileCatalog::Kind::Pedal, ProfileCatalog::Kind::Ir}) {
            const auto* entry = catalog.find(id, kind);
            if (entry != nullptr && entry->cipherOnDisk) {
                catalog.rememberKey(id, kind, key);
            }
        }
        refreshMarketplace();
    };
    _accountPanel.onEncryptedProfile = [this](const juce::String& accessToken, const juce::String& id, const juce::String& title,
                                              const juce::String& kind, const juce::MemoryBlock& cipher, const juce::MemoryBlock& key,
                                              int conditionProfile, float conditionAmount, juce::String* errorMessage) {
        return storeEncryptedProfile(accessToken, id, title, kind, cipher, key, conditionProfile, conditionAmount, true,
                                     errorMessage);
    };
    _accountPanel.onStoredProfile = [this](const juce::String& accessToken, const juce::String& id, const juce::String& title,
                                           const juce::String& kind, const juce::MemoryBlock& cipher, const juce::MemoryBlock& key,
                                           int conditionProfile, float conditionAmount, juce::String* errorMessage) {
        return storeEncryptedProfile(accessToken, id, title, kind, cipher, key, conditionProfile, conditionAmount, false,
                                     errorMessage);
    };
    _audioProcessor.getProfileCatalog().addChangeListener(this);
    _accountPanel.start();
    refreshMarketplace();
    syncFactoryContent();
}

void ProfilView::syncFactoryContent() {
    const auto deviceId = _audioProcessor.spectraDeviceId();
    if (deviceId.isEmpty()) {
        return;
    }
    FactoryContent::Hooks hooks;
    hooks.needsDownload = [this](const juce::String& id, ProfileCatalog::Kind kind) {
        return _audioProcessor.getProfileCatalog().needsFactoryDownload(id, kind);
    };
    hooks.store = [this](const FactoryContent::Sound& sound, juce::String* errorMessage) {
        const auto conditionProfile = Marketplace::conditionProfileIndex(sound.item.conditionProfile);
        auto ok = _audioProcessor.storeEncryptedProfile(sound.kind, sound.item.id, sound.item.title, sound.cipher, sound.key,
                                                        conditionProfile, sound.item.conditionAmount, false, errorMessage, true);
        if (ok && sound.cab.getSize() > 0) {
            ok = _audioProcessor.storeEncryptedProfile(ProfileCatalog::Kind::Ir, sound.item.id + "-cab", sound.item.title + " IR",
                                                       sound.cab, juce::MemoryBlock{}, 0, 0.0f, false, errorMessage, true);
        }
        return ok;
    };
    hooks.installPresets = [this](const std::vector<std::pair<juce::String, juce::String>>& documents) {
        return _audioProcessor.getPresetManager().installFactoryPresets(documents);
    };
    hooks.finished = [safeThis = juce::Component::SafePointer<ProfilView>(this)](int presets, int sounds, const juce::String& error) {
        if (safeThis == nullptr) {
            return;
        }
        if (sounds > 0) {
            safeThis->showMessage(tr("Factory content ready: {0} presets.", {juce::String(presets)}), true);
        } else if (error.isNotEmpty() && presets == 0 && safeThis->_audioProcessor.getPresetManager().factoryIds().isEmpty()) {
            juce::Logger::writeToLog("Factory content: " + error);
        }
        safeThis->refreshMarketplace();
    };
    _factory.sync(deviceId, std::move(hooks));
}

ProfilView::~ProfilView() {
    _audioProcessor.getProfileCatalog().removeChangeListener(this);
}

void ProfilView::downloadAccountProfile(const juce::String& id) {
    _accountPanel.downloadById(id);
}

void ProfilView::downloadSounds(std::vector<juce::String> ids,
                                std::function<void(bool, const juce::String&)> done) {
    _accountPanel.downloadSounds(std::move(ids), std::move(done));
}

void ProfilView::paint(juce::Graphics& g) {
    for (auto* column : {static_cast<juce::Component*>(&_presetPanel),
                         static_cast<juce::Component*>(&_marketplacePanel),
                         static_cast<juce::Component*>(&_accountPanel)}) {
        ProfilerStyle::Surfaces::fillPanel(g, column->getBounds().toFloat());
    }
}

void ProfilView::resized() {
    auto area = getLocalBounds().reduced(kSideMargin, 0).withTrimmedBottom(kBottomMargin);
    const auto unit = juce::jmax(0, area.getWidth() - 2 * kColumnGap) / 4;
    _presetPanel.setBounds(area.removeFromLeft(unit));
    area.removeFromLeft(kColumnGap);
    _marketplacePanel.setBounds(area.removeFromLeft(unit * 2));
    area.removeFromLeft(kColumnGap);
    _accountPanel.setBounds(area);

    const auto bannerWidth = juce::jmin(_notificationBanner.getIdealWidth(), juce::jmax(220, getWidth() - 50));
    _notificationBanner.setBounds(getLocalBounds()
                                      .withSizeKeepingCentre(bannerWidth, _notificationBanner.getIdealHeight())
                                      .withRightX(getWidth() - 25)
                                      .withY(25));
}

void ProfilView::visibilityChanged() {
    if (isShowing()) {
        _presetPanel.grabKeyboardFocus();
    }
}

void ProfilView::refreshMarketplace() {
    const auto& catalog = _audioProcessor.getProfileCatalog();
    // Une carte par pack : ses sons sont choisis ensuite dans le bloc.
    std::vector<MarketplaceGridPanel::Entry> entries;
    for (const auto& item : _accountPanel.getItems()) {
        if (item.id.isEmpty()) {
            continue;
        }
        const auto downloaded = isDownloaded(catalog, item);
        const auto pack = item.packId.isNotEmpty()
                              ? std::find_if(entries.begin(), entries.end(),
                                             [&](const MarketplaceGridPanel::Entry& entry) {
                                                 return entry.item.packId == item.packId;
                                             })
                              : entries.end();
        if (pack != entries.end()) {
            pack->ids.push_back(item.id);
            pack->downloaded = pack->downloaded && downloaded;
            continue;
        }
        entries.push_back({item, downloaded, {item.id}});
    }
    for (auto& entry : entries) {
        if (entry.ids.size() > 1 && entry.item.packTitle.isNotEmpty()) {
            entry.item.title = entry.item.packTitle;
        }
    }
    _marketplacePanel.setContent(_accountPanel.getLibraryState(),
                                 std::move(entries),
                                 _accountPanel.getLibraryMessage(),
                                 _accountPanel.isBusy());
}

void ProfilView::showMessage(const juce::String& message, bool success) {
    _notificationBanner.showMessage(message,
                                    success ? NotificationBanner::Type::Success : NotificationBanner::Type::Error,
                                    5000);
    _notificationBanner.toFront(false);
}

bool ProfilView::storeEncryptedProfile(const juce::String& accessToken,
                                       const juce::String& id,
                                       const juce::String& title,
                                       const juce::String& kind,
                                       const juce::MemoryBlock& cipher,
                                       const juce::MemoryBlock& key,
                                       int conditionProfile,
                                       float conditionAmount,
                                       bool loadIntoChain,
                                       juce::String* errorMessage) {
    if (accessToken.isNotEmpty()) {
        _audioProcessor.unlockSpectraSession(accessToken);
    }
    auto catalogKind = ProfileCatalog::kindFromName(kind);
    if (catalogKind == ProfileCatalog::Kind::Amp &&
        _audioProcessor.getProfileCatalog().find(id, ProfileCatalog::Kind::Pedal) != nullptr) {
        catalogKind = ProfileCatalog::Kind::Pedal;
    }
    if (loadIntoChain) {
        return _audioProcessor.importEncryptedProfile(catalogKind, id, title, cipher, key, conditionProfile, conditionAmount, false,
                                                      errorMessage);
    }
    return _audioProcessor.storeEncryptedProfile(catalogKind, id, title, cipher, key, conditionProfile, conditionAmount, false,
                                                 errorMessage);
}

void ProfilView::changeListenerCallback(juce::ChangeBroadcaster* source) {
    if (source == &_audioProcessor.getProfileCatalog()) {
        refreshMarketplace();
    }
}
