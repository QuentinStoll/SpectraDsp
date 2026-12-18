#include "SoundGroups.h"

#include <algorithm>

#include "Localisation.h"

namespace {
const juce::StringArray& gainOrder() {
    static const juce::StringArray order{"clean", "low", "mid", "high", "ultra"};
    return order;
}

int gainRank(const juce::String& gain) {
    const auto index = gainOrder().indexOf(gain);
    return index < 0 ? gainOrder().size() : index;
}
}  // namespace

namespace SoundGroups {

int Group::downloaded() const noexcept {
    return static_cast<int>(std::count_if(sounds.begin(), sounds.end(), [](const ProfileCatalog::Entry& entry) {
        return entry.cipherOnDisk;
    }));
}

bool Group::contains(const juce::String& id) const noexcept {
    return std::any_of(sounds.begin(), sounds.end(), [&](const ProfileCatalog::Entry& entry) { return entry.id == id; });
}

std::vector<Group> group(const std::vector<ProfileCatalog::Entry>& entries) {
    std::vector<Group> groups;
    for (const auto& entry : entries) {
        const auto& pack = entry.sound.packId;
        const auto key = pack.isNotEmpty() ? pack : entry.id;
        auto found = std::find_if(groups.begin(), groups.end(), [&](const Group& item) { return item.key == key; });
        if (found == groups.end()) {
            Group created;
            created.key = key;
            created.title = pack.isNotEmpty() && entry.sound.packTitle.isNotEmpty() ? entry.sound.packTitle : entry.title;
            created.author = entry.author;
            groups.push_back(std::move(created));
            found = std::prev(groups.end());
        }
        found->sounds.push_back(entry);
    }

    for (auto& item : groups) {
        std::stable_sort(item.sounds.begin(), item.sounds.end(),
                         [](const ProfileCatalog::Entry& a, const ProfileCatalog::Entry& b) {
                             const auto variant = a.sound.variant.compareNatural(b.sound.variant);
                             if (variant != 0) {
                                 return variant < 0;
                             }
                             return gainRank(a.sound.gain) < gainRank(b.sound.gain);
                         });
    }
    return groups;
}

Grid grid(const Group& group) {
    Grid result;
    if (!group.isPack()) {
        return result;
    }

    bool clean = false;
    for (const auto& entry : group.sounds) {
        if (!gainOrder().contains(entry.sound.gain)) {
            return result;
        }
        clean = clean || entry.sound.gain == "clean";
    }
    for (const auto& gain : gainOrder()) {
        if (gain != "clean" || clean) {
            result.gains.add(gain);
        }
    }

    for (int index = 0; index < static_cast<int>(group.sounds.size()); ++index) {
        const auto& sound = group.sounds[static_cast<size_t>(index)].sound;
        if (result.rows.empty() || result.rows.back().variant != sound.variant) {
            result.rows.push_back({sound.variant, std::vector<int>(static_cast<size_t>(result.gains.size()), -1)});
        }
        auto& cell = result.rows.back().cells[static_cast<size_t>(result.gains.indexOf(sound.gain))];
        if (cell >= 0) {
            return {};
        }
        cell = index;
    }
    return result;
}

juce::String gainLabel(const juce::String& gain) {
    return gain.substring(0, 1).toUpperCase() + gain.substring(1);
}

juce::String soundName(const ProfileCatalog::Entry& entry) {
    const auto& sound = entry.sound;
    if (gainOrder().contains(sound.gain)) {
        const auto gain = gainLabel(sound.gain);
        return sound.variant.isEmpty() ? gain : gain + juce::String::fromUTF8(" \xc2\xb7 ") + sound.variant;
    }
    return sound.name.isNotEmpty() ? sound.name : entry.title;
}

bool matches(const Group& group, const juce::String& search) {
    const auto wanted = search.trim();
    return wanted.isEmpty() || group.title.containsIgnoreCase(wanted) || group.author.containsIgnoreCase(wanted);
}

juce::String clockLabel(float value) {
    const auto total = ((24 + juce::roundToInt(value * 2.0f)) % 24 + 24) % 24;
    const auto hour = total / 2 == 0 ? 12 : total / 2;
    return tr(total % 2 == 0 ? "{0}:00" : "{0}:30", {juce::String(hour)});
}

}  // namespace SoundGroups
