#pragma once

#include <JuceHeader.h>

#include <vector>

#include "MarketplaceClient.h"

// Account amp and IR profiles. The audio stays encrypted on disk.
// Keys are kept too, sealed for this computer (KeyVault), so a profile is downloaded once.
class ProfileCatalog : public juce::ChangeBroadcaster {
   public:
    enum class Kind {
        Amp,
        Ir,
        Pedal
    };

    static juce::String nameOf(Kind kind);
    static Kind kindFromName(const juce::String& name);

    // Place d'un profil dans un pack. Tout est vide pour un profil seul.
    struct Sound {
        juce::String packId;
        juce::String packTitle;
        juce::String name;
        juce::String gain;
        juce::String variant;
        std::vector<Marketplace::KnobSetting> settings;
    };

    struct Entry {
        juce::String id;
        juce::String title;
        juce::String author;
        juce::String summary;
        juce::String badge;
        juce::String coverUrl;
        Kind kind = Kind::Amp;
        int conditionProfile = 0;
        float conditionAmount = 0.0f;
        bool cipherOnDisk = false;
        bool local = false;
        // Free official content the app downloads without an account. Signing out keeps it.
        bool factory = false;
        Sound sound;
    };

    struct Listing {
        juce::String id;
        juce::String title;
        juce::String author;
        juce::String summary;
        juce::String badge;
        juce::String coverUrl;
        Kind kind = Kind::Amp;
        int conditionProfile = 0;
        float conditionAmount = 0.0f;
        Sound sound;
    };

    explicit ProfileCatalog(juce::File directory = {});

    ~ProfileCatalog() override;

    // Replaces the account list. Local captures stay. Cipher files are not deleted.
    void syncAccount(const std::vector<Listing>& listings);

    // Writes the encrypted blob only. Never writes a key, wav, or plain model.
    bool storeCipher(const juce::String& id,
                     const juce::String& title,
                     Kind kind,
                     const juce::MemoryBlock& cipher,
                     int conditionProfile,
                     float conditionAmount,
                     bool local,
                     juce::String* errorMessage = nullptr,
                     bool factory = false);

    // Keeps the opening key, in memory and sealed on disk. It is never written in clear.
    void rememberKey(const juce::String& id, Kind kind, const juce::MemoryBlock& key);

    bool readCipher(const juce::String& id, Kind kind, juce::MemoryBlock& cipher) const;
    void remove(const juce::String& id, Kind kind);
    bool copyKey(const juce::String& id, Kind kind, juce::MemoryBlock& key) const;
    // Déconnexion : efface les clés des profils du compte. Celles des captures faites ici restent.
    void forgetAccountKeys();
    const Entry* find(const juce::String& id, Kind kind) const;

    std::vector<Entry> entries(Kind kind) const;
    // Factory entries whose cipher or key is missing: the factory download fills them.
    bool needsFactoryDownload(const juce::String& id, Kind kind) const;

   private:
    juce::File _directory;
    std::vector<Entry> _entries;
    mutable std::vector<std::pair<juce::String, juce::MemoryBlock>> _keys;

    juce::File directory() const;
    juce::File indexFile() const;
    juce::File cipherFile(const juce::String& id, Kind kind) const;
    static juce::String safeId(const juce::String& id);
    static juce::String keyToken(const juce::String& id, Kind kind);
    void loadIndex();
    void saveIndex() const;
    Entry* findMutable(const juce::String& id, Kind kind);
    void wipeKeys();
    void cacheKey(const juce::String& token, const juce::MemoryBlock& key) const;
    void forgetKey(const juce::String& token);
    juce::File vaultFile() const;
    juce::var readVault() const;
    void writeVault(const juce::var& vault) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ProfileCatalog)
};
