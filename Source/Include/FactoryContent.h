#pragma once

#include <JuceHeader.h>

#include <atomic>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

#include "MarketplaceClient.h"
#include "ProfileCatalog.h"

// Le contenu d'usine : presets officiels et captures gratuites qu'ils jouent.
// Il se télécharge sans compte au lancement, puis se met à jour quand le site change la liste.
class FactoryContent {
   public:
    struct Sound {
        Marketplace::LibraryItem item;
        ProfileCatalog::Kind kind = ProfileCatalog::Kind::Amp;
        juce::MemoryBlock cipher;
        juce::MemoryBlock key;
        juce::MemoryBlock cab;
    };

    struct Download {
        std::vector<Sound> sounds;
        juce::String error;
    };

    struct Hooks {
        // Appelés sur le fil des messages.
        std::function<bool(const juce::String& id, ProfileCatalog::Kind kind)> needsDownload;
        std::function<bool(const Sound& sound, juce::String* errorMessage)> store;
        std::function<int(const std::vector<std::pair<juce::String, juce::String>>& documents)> installPresets;
        std::function<void(int presets, int sounds, const juce::String& error)> finished;
    };

    explicit FactoryContent(std::shared_ptr<Marketplace::HttpTransport> transport = nullptr);
    ~FactoryContent();

    // Lance la synchronisation en arrière-plan. Ne fait rien si une autre tourne déjà.
    void sync(const juce::String& deviceId, Hooks hooks);
    bool isRunning() const noexcept { return _running.load(); }

    static ProfileCatalog::Kind kindOf(const Marketplace::LibraryItem& item);
    // Télécharge les sons demandés, avec leur clé emballée pour cet ordinateur.
    static Download downloadSounds(const Marketplace::Client& client,
                                   const std::vector<Marketplace::LibraryItem>& items,
                                   const juce::String& deviceId);

   private:
    Marketplace::Client _client;
    juce::ThreadPool _jobs{1};
    std::shared_ptr<std::atomic<bool>> _alive = std::make_shared<std::atomic<bool>>(true);
    std::atomic<bool> _running{false};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FactoryContent)
};
