#pragma once

#include <JuceHeader.h>

#include <vector>

#include "ProfileCatalog.h"

// Range les profils d'un bloc par pack, et les sons d'un pack en grille gain x variante.
namespace SoundGroups {

struct Group {
    juce::String key;  // packId, ou identifiant du profil seul
    juce::String title;
    juce::String author;
    std::vector<ProfileCatalog::Entry> sounds;

    bool isPack() const noexcept { return sounds.size() > 1; }
    int downloaded() const noexcept;
    bool contains(const juce::String& id) const noexcept;
};

struct Grid {
    struct Row {
        juce::String variant;
        std::vector<int> cells;  // index dans Group::sounds, -1 si la case est vide
    };

    juce::StringArray gains;
    std::vector<Row> rows;

    bool isValid() const noexcept { return !rows.empty(); }
};

// Les packs gardent l'ordre du compte ; leurs sons sont rangés par variante puis par gain.
std::vector<Group> group(const std::vector<ProfileCatalog::Entry>& entries);

// Invalide dès qu'un son n'a pas de gain ou que deux sons tombent dans la même case.
Grid grid(const Group& group);

// « High · Chug », sinon le nom du profil.
juce::String soundName(const ProfileCatalog::Entry& entry);

juce::String gainLabel(const juce::String& gain);

bool matches(const Group& group, const juce::String& search);

// Position d'un potard en heures, 0 = midi : « 9h », « 12h », « 2h30 ».
juce::String clockLabel(float value);

}  // namespace SoundGroups
