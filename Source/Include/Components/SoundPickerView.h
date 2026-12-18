#pragma once

#include <JuceHeader.h>

#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

#include "Components/CustomTextButton.h"
#include "Localisation.h"
#include "SoundGroups.h"

// Choix d'un son dans un bloc : les packs à gauche, la grille au centre,
// les réglages faits à la capture à droite.
class SoundPickerView : public juce::Component,
                        private juce::ListBoxModel {
   public:
    // Ligne fixe en tête de liste : circuit de pédale, import WAV.
    struct Extra {
        juce::String id;
        juce::String title;
        juce::String detail;
        bool selected = false;
    };

    explicit SoundPickerView(juce::Colour accent);
    ~SoundPickerView() override;

    void setContent(const std::vector<ProfileCatalog::Entry>& entries,
                    const juce::String& activeId,
                    std::vector<Extra> extras);
    void setDownloading(bool downloading);

    std::function<void(const juce::String& id)> onSoundChosen;
    std::function<void(const juce::String& id)> onExtraChosen;
    // Les sons manquants du pack, et celui à charger ensuite.
    std::function<void(std::vector<juce::String> ids, const juce::String& thenLoad)> onDownloadRequested;

    void resized() override;
    void paint(juce::Graphics& g) override;

   private:
    class Cell;

    juce::Colour _accent;
    juce::TextEditor _search;
    juce::ListBox _list;
    juce::Viewport _viewport;
    juce::Component _cellHost;
    juce::Rectangle<int> _knobArea;
    juce::Viewport _knobViewport;
    std::unique_ptr<juce::Component> _knobs;
    std::vector<std::unique_ptr<Cell>> _cells;
    juce::TextButton _previous{juce::String::fromUTF8("\xe2\x97\x80")};
    juce::TextButton _next{juce::String::fromUTF8("\xe2\x96\xb6")};
    CustomTextButton _download{tr("Download the pack"), ProfilerStyle::Theme::Orange};

    std::vector<SoundGroups::Group> _groups;
    std::vector<int> _visible;  // index des groupes retenus par la recherche
    std::vector<Extra> _extras;
    SoundGroups::Grid _grid;
    juce::String _activeId;
    juce::String _shownKey;
    juce::Rectangle<int> _centre;
    bool _downloading = false;
    std::map<juce::String, juce::Image> _covers;
    std::set<juce::String> _requestedCovers;

    const SoundGroups::Group* shownGroup() const;
    const ProfileCatalog::Entry* shownSound() const;
    bool waitingForDownload() const;
    static juce::String coverUrlOf(const SoundGroups::Group& group);
    void loadCovers();
    void applySearch();
    void showGroup(const juce::String& key);
    void rebuildCells();
    void layoutCells();
    void choose(const juce::String& id);
    void step(int delta);
    void requestDownload(const juce::String& thenLoad);

    int getNumRows() override;
    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool rowIsSelected) override;
    void listBoxItemClicked(int row, const juce::MouseEvent& event) override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SoundPickerView)
};
