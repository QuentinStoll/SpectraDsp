#pragma once

#include <JuceHeader.h>

#include <cstdint>
#include <optional>
#include <vector>

// A capture a preset plays through. The title is kept so a missing one can be named.
struct PresetCapture {
    juce::String id;
    juce::String kind;  // "amp", "pedal" or "ir"
    juce::String title;
};

// A preset is a local signal-chain setup: block order, block choice, and values.
// Amp and IR content is referenced by catalog id, not embedded.
struct Preset {
    juce::String id;
    juce::String name;
    juce::File file;
    juce::String createdAt;
    juce::String updatedAt;
    juce::NamedValueSet parameters;
    std::uint64_t chainLayout = 0;
    std::uint16_t chainLayoutExtra = 0;
    std::uint16_t chainBypass = 0;
    std::uint32_t routeHeader = 0;
    std::uint32_t routePathB = 0;
    std::uint8_t routeBypass = 0;
    juce::String ampProfileId;
    juce::String irProfileId;
    juce::String pedalProfileId;
    juce::String blockPrograms;
    // The preset's scenes (snapshots of values and on/off states), as XML; empty when none.
    juce::String scenes;

    // Shared presets carry who made them and what they are for. All optional.
    juce::String author;
    juce::String description;
    juce::StringArray tags;
    // The captures the preset needs, with their titles (written on save).
    std::vector<PresetCapture> captures;
    // The block names in order, for people reading the file or the marketplace page.
    juce::StringArray chain;
    // Where the preset came from: "" (made here), "factory" or "marketplace", and its id there.
    juce::String sourceKind;
    juce::String sourceId;
    // Factory presets cannot be renamed, overwritten or deleted. Not stored in the file.
    bool readOnly = false;
};

class PresetManager : public juce::ChangeBroadcaster {
   public:
    static constexpr const char* fileExtension = ".spectrapreset";

    explicit PresetManager(juce::File directory = {});

    void refresh();
    // Every preset: the user's first (by name), then the factory ones (in their order).
    int getCount() const noexcept;
    // The user's own presets only.
    int getUserCount() const noexcept;
    juce::StringArray getNames() const;
    const Preset* getPreset(int index) const;
    int getCurrentIndex() const;
    juce::String getCurrentId() const;
    int indexOfId(const juce::String& presetId) const;
    bool isNameTaken(const juce::String& name, const juce::String& ignoredId = {}) const;
    juce::String makeCopyName(const juce::String& sourceName) const;

    // Every write goes through a temporary file that replaces the target, so a failed
    // save never leaves a half-written preset behind.
    bool savePreset(Preset& preset, juce::String* errorMessage = nullptr);
    bool renamePreset(int index, const juce::String& newName, juce::String* errorMessage = nullptr);
    bool duplicatePreset(int index, juce::String* newPresetId = nullptr, juce::String* errorMessage = nullptr);
    bool deletePreset(int index, juce::String* errorMessage = nullptr);
    void setCurrentPresetId(const juce::String& presetId);
    void clearCurrentPreset();

    // A preset as one file anyone can open: its id, file path and read-only mark are not shared.
    juce::String toSharedText(const Preset& preset) const;
    bool exportPreset(int index, const juce::File& target, juce::String* errorMessage = nullptr) const;
    // Adds a shared preset as the user's own. A preset already taken from the same marketplace
    // entry is updated instead of copied. The name gets a suffix if it is taken.
    bool importPresetText(const juce::String& text,
                          const juce::String& sourceKind,
                          const juce::String& sourceId,
                          juce::String* newPresetId = nullptr,
                          juce::String* errorMessage = nullptr);
    bool importPresetFile(const juce::File& source, juce::String* newPresetId = nullptr, juce::String* errorMessage = nullptr);
    // Replaces the factory set with these shared documents (id from the marketplace, text).
    // Returns how many were installed.
    int installFactoryPresets(const std::vector<std::pair<juce::String, juce::String>>& documents);
    juce::StringArray factoryIds() const;

    // The captures a preset plays through, read from its profile ids and block programs.
    static std::vector<PresetCapture> referencedCaptures(const Preset& preset);

    // The gig's running order: preset ids, saved next to the presets.
    juce::StringArray getSetlist() const;
    void setSetlist(const juce::StringArray& presetIds);
    // Where rig settings that are not presets live (the MIDI map).
    juce::File storageDirectory() const { return directory(); }

   private:
    juce::File _directory;
    juce::String _currentPresetId;
    std::vector<Preset> _presets;
    juce::StringArray _setlist;
    void loadSetlist();

    juce::File directory() const;
    juce::File factoryDirectory() const;
    juce::File settingsFile() const;
    juce::File fileForId(const juce::String& presetId) const;
    bool writePreset(const Preset& preset, juce::String* errorMessage) const;
    std::optional<Preset> readPreset(const juce::File& file, juce::String* errorMessage) const;
    std::optional<Preset> parsePreset(const juce::String& text, const juce::String& label, juce::String* errorMessage) const;
    juce::var toJson(const Preset& preset, bool shared) const;
    void loadCurrentId();
    void saveCurrentId() const;
    static juce::String timestamp();
    static void setError(juce::String* errorMessage, const juce::String& message);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PresetManager)
};
