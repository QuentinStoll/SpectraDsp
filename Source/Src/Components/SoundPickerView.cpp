#include "Components/SoundPickerView.h"

#include <algorithm>
#include <cmath>

#include "Components/ProfileLibraryView.h"
#include "Localisation.h"
#include "Stylesheet.h"

namespace {
constexpr int kListWidth = 214;
constexpr int kKnobsWidth = 216;
constexpr int kColumnGap = 10;
constexpr int kSearchHeight = 26;
constexpr int kListRowHeight = 44;
constexpr int kHeaderHeight = 16;
constexpr int kFooterHeight = 28;
constexpr int kVariantWidth = 58;
constexpr int kCellGap = 5;
constexpr int kMinCellHeight = 28;
constexpr int kMaxCellHeight = 46;
constexpr int kKnobHeight = 62;
constexpr int kKnobColumns = 3;

juce::String initials(const juce::String& title) {
    auto words = juce::StringArray::fromTokens(title, " -_", {});
    words.removeEmptyStrings();
    if (words.size() > 1) {
        const auto last = words[words.size() - 1].substring(0, 1);
        return (words[words.size() - 2].substring(0, 1) + last).toUpperCase();
    }
    return title.substring(0, 2).toUpperCase();
}

class KnobSheet : public juce::Component {
   public:
    KnobSheet(std::vector<Marketplace::KnobSetting> settings, juce::Colour accent)
        : _settings(std::move(settings)),
          _accent(accent) {}

    int heightFor() const {
        const auto rows = (static_cast<int>(_settings.size()) + kKnobColumns - 1) / kKnobColumns;
        return rows * kKnobHeight;
    }

    void paint(juce::Graphics& g) override {
        const auto width = static_cast<float>(getWidth()) / static_cast<float>(kKnobColumns);
        for (size_t index = 0; index < _settings.size(); ++index) {
            const auto& knob = _settings[index];
            auto cell = juce::Rectangle<float>(static_cast<float>(index % kKnobColumns) * width,
                                               static_cast<float>((index / kKnobColumns) * kKnobHeight),
                                               width,
                                               static_cast<float>(kKnobHeight))
                            .reduced(2.0f, 1.0f);
            const auto dial = cell.removeFromTop(34.0f).withSizeKeepingCentre(32.0f, 32.0f);
            g.setColour(juce::Colour(0xff5C5C64));
            g.drawEllipse(dial.reduced(1.0f), 2.0f);
            const auto angle = juce::degreesToRadians(knob.value * 30.0f);
            const auto centre = dial.getCentre();
            const juce::Point<float> tip{centre.x + std::sin(angle) * 13.0f, centre.y - std::cos(angle) * 13.0f};
            g.setColour(_accent);
            g.drawLine({centre, tip}, 2.5f);
            g.setColour(ProfilerStyle::Colors::text);
            g.setFont(ProfilerStyle::Fonts::regular(9.0f));
            g.drawFittedText(knob.name, cell.removeFromTop(13.0f).toNearestInt(), juce::Justification::centred, 1, 0.7f);
            g.setColour(ProfilerStyle::Colors::textMuted);
            g.drawFittedText(SoundGroups::clockLabel(knob.value), cell.removeFromTop(12.0f).toNearestInt(),
                             juce::Justification::centred, 1);
        }
    }

   private:
    std::vector<Marketplace::KnobSetting> _settings;
    juce::Colour _accent;
};
}  // namespace

// Une case de la grille ou de la liste.
class SoundPickerView::Cell : public juce::Button {
   public:
    Cell(juce::String label, juce::Colour accent)
        : juce::Button(label),
          _label(std::move(label)),
          _accent(accent) {}

    juce::String id;
    bool chosen = false;
    bool available = true;

    void paintButton(juce::Graphics& g, bool over, bool) override {
        const auto bounds = getLocalBounds().toFloat().reduced(1.0f);
        g.setColour(chosen ? _accent.withAlpha(0.18f) : juce::Colours::black);
        g.fillRoundedRectangle(bounds, 6.0f);
        if (id.isEmpty()) {
            juce::Path outline;
            outline.addRoundedRectangle(bounds, 6.0f);
            juce::Path dashed;
            const float dashes[] = {4.0f, 4.0f};
            juce::PathStrokeType(1.0f).createDashedStroke(dashed, outline, dashes, 2);
            g.setColour(juce::Colour(0xff323238));
            g.fillPath(dashed);
        } else {
            g.setColour(chosen ? _accent : (over ? juce::Colour(0xff5C5C64) : juce::Colour(0xff323238)));
            g.drawRoundedRectangle(bounds, 6.0f, chosen ? 2.0f : 1.0f);
        }
        g.setColour(id.isNotEmpty() && available ? ProfilerStyle::Colors::text : ProfilerStyle::Colors::textMuted);
        g.setFont(ProfilerStyle::Fonts::regular(11.0f));
        g.drawFittedText(_label, getLocalBounds().reduced(6, 2), juce::Justification::centred, 2, 0.75f);
    }

   private:
    juce::String _label;
    juce::Colour _accent;
};

SoundPickerView::SoundPickerView(juce::Colour accent)
    : _accent(accent) {
    _search.setTextToShowWhenEmpty(tr("Search a pack"), ProfilerStyle::Colors::textMuted);
    _search.setFont(ProfilerStyle::Fonts::regular(11.0f));
    _search.setColour(juce::TextEditor::backgroundColourId, juce::Colours::black);
    _search.setColour(juce::TextEditor::textColourId, ProfilerStyle::Colors::text);
    _search.setColour(juce::TextEditor::outlineColourId, juce::Colour(0xff323238));
    _search.setColour(juce::TextEditor::focusedOutlineColourId, accent);
    _search.onTextChange = [this]() { applySearch(); };
    addAndMakeVisible(_search);

    _list.setModel(this);
    _list.setRowHeight(kListRowHeight);
    _list.setColour(juce::ListBox::backgroundColourId, juce::Colours::black);
    _list.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, accent);
    addAndMakeVisible(_list);

    _viewport.setViewedComponent(&_cellHost, false);
    _viewport.setScrollBarsShown(true, false);
    _viewport.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, accent);
    addAndMakeVisible(_viewport);

    _knobViewport.setScrollBarsShown(true, false);
    addChildComponent(_knobViewport);

    for (auto* button : {&_previous, &_next}) {
        button->setColour(juce::TextButton::buttonColourId, juce::Colours::black);
        addChildComponent(*button);
    }
    _previous.setTooltip(tr("Previous sound"));
    _next.setTooltip(tr("Next sound"));
    _previous.onClick = [this]() { step(-1); };
    _next.onClick = [this]() { step(1); };

    _download.setColour(juce::TextButton::textColourOffId, juce::Colours::black);
    _download.onClick = [this]() {
        const auto* sound = shownSound();
        requestDownload(sound != nullptr ? sound->id : juce::String{});
    };
    addChildComponent(_download);
}

SoundPickerView::~SoundPickerView() {
    _list.setModel(nullptr);
    _cellHost.removeAllChildren();
}

void SoundPickerView::setContent(const std::vector<ProfileCatalog::Entry>& entries,
                                 const juce::String& activeId,
                                 std::vector<Extra> extras) {
    const auto activeChanged = activeId != _activeId;
    _activeId = activeId;
    _extras = std::move(extras);
    _groups = SoundGroups::group(entries);

    // Le son chargé impose son pack ; sinon le pack regardé reste affiché.
    auto wanted = _shownKey;
    const auto holdsActive = std::find_if(_groups.begin(), _groups.end(), [&](const SoundGroups::Group& item) {
        return item.contains(activeId);
    });
    const auto stillThere = std::any_of(_groups.begin(), _groups.end(),
                                        [&](const SoundGroups::Group& item) { return item.key == _shownKey; });
    if (holdsActive != _groups.end() && (activeChanged || !stillThere)) {
        wanted = holdsActive->key;
    } else if (!stillThere) {
        wanted = _groups.empty() ? juce::String{} : _groups.front().key;
    }
    loadCovers();
    applySearch();
    showGroup(wanted);
}

// La pochette du pack est celle publiée sur le marketplace.
juce::String SoundPickerView::coverUrlOf(const SoundGroups::Group& group) {
    for (const auto& sound : group.sounds) {
        if (sound.coverUrl.isNotEmpty()) {
            return sound.coverUrl;
        }
    }
    return {};
}

void SoundPickerView::loadCovers() {
    for (const auto& group : _groups) {
        const auto url = coverUrlOf(group);
        if (url.isEmpty() || !_requestedCovers.insert(url).second) {
            continue;
        }
        juce::Component::SafePointer<SoundPickerView> safe(this);
        ProfileLibraryView::loadCover(url, [safe, url](juce::Image image) {
            if (safe == nullptr) {
                return;
            }
            if (!image.isValid()) {
                safe->_requestedCovers.erase(url);
                return;
            }
            safe->_covers[url] = image;
            safe->_list.repaint();
        });
    }
}

void SoundPickerView::setDownloading(bool downloading) {
    _downloading = downloading;
    _download.setEnabled(!downloading);
    _download.setButtonText(downloading ? tr("Downloading...") : tr("Download the pack"));
}

const SoundGroups::Group* SoundPickerView::shownGroup() const {
    const auto found = std::find_if(_groups.begin(), _groups.end(),
                                    [&](const SoundGroups::Group& item) { return item.key == _shownKey; });
    return found == _groups.end() ? nullptr : &*found;
}

// Le son chargé s'il est dans le pack affiché, sinon son premier son.
const ProfileCatalog::Entry* SoundPickerView::shownSound() const {
    const auto* group = shownGroup();
    if (group == nullptr) {
        return nullptr;
    }
    for (const auto& sound : group->sounds) {
        if (sound.id == _activeId) {
            return &sound;
        }
    }
    return &group->sounds.front();
}

bool SoundPickerView::waitingForDownload() const {
    const auto* group = shownGroup();
    return group != nullptr && group->downloaded() == 0;
}

void SoundPickerView::applySearch() {
    _visible.clear();
    for (int index = 0; index < static_cast<int>(_groups.size()); ++index) {
        if (SoundGroups::matches(_groups[static_cast<size_t>(index)], _search.getText())) {
            _visible.push_back(index);
        }
    }
    _list.updateContent();
    _list.repaint();
}

void SoundPickerView::showGroup(const juce::String& key) {
    _shownKey = key;
    rebuildCells();
    resized();
    _list.repaint();
    repaint();
}

void SoundPickerView::rebuildCells() {
    _cellHost.removeAllChildren();
    _cells.clear();
    _knobs.reset();
    _grid = {};

    const auto* group = shownGroup();
    if (group == nullptr) {
        return;
    }
    _grid = SoundGroups::grid(*group);

    const auto add = [this](const juce::String& label, const ProfileCatalog::Entry* entry) {
        auto cell = std::make_unique<Cell>(label, _accent);
        if (entry != nullptr) {
            const auto id = entry->id;
            cell->id = id;
            cell->chosen = id == _activeId;
            cell->available = entry->cipherOnDisk;
            cell->setTooltip(SoundGroups::soundName(*entry) +
                             (entry->cipherOnDisk ? juce::String{} : " " + tr("(not downloaded)")));
            cell->onClick = [this, id]() { choose(id); };
        } else {
            cell->setEnabled(false);
        }
        _cellHost.addAndMakeVisible(*cell);
        _cells.push_back(std::move(cell));
    };

    if (_grid.isValid()) {
        for (const auto& row : _grid.rows) {
            for (int column = 0; column < _grid.gains.size(); ++column) {
                const auto index = row.cells[static_cast<size_t>(column)];
                if (index < 0) {
                    add("-", nullptr);
                    continue;
                }
                const auto& entry = group->sounds[static_cast<size_t>(index)];
                const auto gain = SoundGroups::gainLabel(_grid.gains[column]);
                add(entry.id == _activeId ? juce::String::fromUTF8("\xe2\x97\x8f ") + gain : gain, &entry);
            }
        }
    } else {
        for (const auto& entry : group->sounds) {
            const auto name = group->isPack() ? SoundGroups::soundName(entry)
                                              : (entry.id == _activeId ? tr("Loaded")
                                                 : entry.cipherOnDisk  ? tr("Load")
                                                                       : tr("Download"));
            add(name, &entry);
        }
    }

    const auto* sound = shownSound();
    if (sound != nullptr && (sound->id == _activeId || !group->isPack()) && !sound->sound.settings.empty()) {
        _knobs = std::make_unique<KnobSheet>(sound->sound.settings, _accent);
        _knobViewport.setViewedComponent(_knobs.get(), false);
    }
}

void SoundPickerView::choose(const juce::String& id) {
    const auto* group = shownGroup();
    if (group == nullptr) {
        return;
    }
    for (const auto& sound : group->sounds) {
        if (sound.id == id && !sound.cipherOnDisk && group->isPack()) {
            requestDownload(id);
            return;
        }
    }
    if (onSoundChosen) {
        // La grille est reconstruite pendant l'appel : sortir du clic d'abord.
        juce::Component::SafePointer<SoundPickerView> safe(this);
        juce::MessageManager::callAsync([safe, id]() {
            if (safe != nullptr && safe->onSoundChosen) {
                safe->onSoundChosen(id);
            }
        });
    }
}

void SoundPickerView::step(int delta) {
    const auto* group = shownGroup();
    const auto* current = shownSound();
    if (group == nullptr || current == nullptr) {
        return;
    }
    const auto count = static_cast<int>(group->sounds.size());
    const auto at = static_cast<int>(current - group->sounds.data());
    // Un premier pas charge le son affiché s'il ne l'est pas encore.
    const auto next = current->id == _activeId ? (at + delta + count) % count : at;
    choose(group->sounds[static_cast<size_t>(next)].id);
}

void SoundPickerView::requestDownload(const juce::String& thenLoad) {
    const auto* group = shownGroup();
    if (group == nullptr || _downloading || !onDownloadRequested) {
        return;
    }
    std::vector<juce::String> missing;
    for (const auto& sound : group->sounds) {
        if (!sound.cipherOnDisk) {
            missing.push_back(sound.id);
        }
    }
    if (!missing.empty()) {
        onDownloadRequested(std::move(missing), thenLoad);
    }
}

void SoundPickerView::resized() {
    auto area = getLocalBounds();
    auto left = area.removeFromLeft(juce::jmin(kListWidth, area.getWidth() / 3));
    _search.setBounds(left.removeFromTop(kSearchHeight));
    left.removeFromTop(4);
    _list.setBounds(left);
    area.removeFromLeft(kColumnGap);

    _knobArea = {};
    _knobViewport.setVisible(_knobs != nullptr);
    if (_knobs != nullptr) {
        auto right = area.removeFromRight(juce::jmin(kKnobsWidth, area.getWidth() / 3));
        area.removeFromRight(kColumnGap);
        _knobArea = right;
        right.removeFromTop(kHeaderHeight);
        _knobViewport.setBounds(right);
        auto* sheet = static_cast<KnobSheet*>(_knobs.get());
        const auto scroll = sheet->heightFor() > right.getHeight() ? _knobViewport.getScrollBarThickness() : 0;
        sheet->setSize(right.getWidth() - scroll, sheet->heightFor());
    }

    _centre = area;
    layoutCells();
}

void SoundPickerView::layoutCells() {
    auto area = _centre;
    const auto* group = shownGroup();
    const auto waiting = waitingForDownload();
    const auto pack = group != nullptr && group->isPack();

    _download.setVisible(waiting && pack);
    _viewport.setVisible(group != nullptr && !(waiting && pack));
    _previous.setVisible(pack && !waiting);
    _next.setVisible(pack && !waiting);
    if (group == nullptr) {
        return;
    }
    if (waiting && pack) {
        _download.setBounds(area.withSizeKeepingCentre(juce::jmin(220, area.getWidth()), 34));
        return;
    }

    if (pack) {
        auto footer = area.removeFromBottom(kFooterHeight);
        const auto middle = footer.withSizeKeepingCentre(juce::jmin(300, footer.getWidth()), footer.getHeight());
        _previous.setBounds(middle.withWidth(34));
        _next.setBounds(middle.withX(middle.getRight() - 34).withWidth(34));
        area.removeFromBottom(4);
    } else {
        area.removeFromTop(46);
    }
    if (_grid.isValid()) {
        area.removeFromTop(kHeaderHeight);
    }
    _viewport.setBounds(area);

    if (_grid.isValid()) {
        const auto rows = static_cast<int>(_grid.rows.size());
        const auto columns = _grid.gains.size();
        const auto height = juce::jlimit(kMinCellHeight, kMaxCellHeight,
                                         (area.getHeight() - (rows - 1) * kCellGap) / juce::jmax(1, rows));
        const auto total = rows * height + (rows - 1) * kCellGap;
        const auto width = area.getWidth() - (total > area.getHeight() ? _viewport.getScrollBarThickness() + 2 : 0);
        const auto cellWidth = (width - kVariantWidth - (columns - 1) * kCellGap) / juce::jmax(1, columns);
        for (int index = 0; index < static_cast<int>(_cells.size()); ++index) {
            _cells[static_cast<size_t>(index)]->setBounds(kVariantWidth + (index % columns) * (cellWidth + kCellGap),
                                                          (index / columns) * (height + kCellGap),
                                                          cellWidth,
                                                          height);
        }
        _cellHost.setSize(width, total);
        // Les noms de variante sont peints par l'hôte des cases.
        for (auto* child : _cellHost.getChildren()) {
            child->repaint();
        }
        return;
    }

    if (!pack) {
        _cellHost.setSize(area.getWidth(), 34);
        if (!_cells.empty()) {
            _cells.front()->setBounds(_cellHost.getLocalBounds().withSizeKeepingCentre(150, 32));
        }
        return;
    }

    constexpr int height = 32;
    const auto columns = juce::jlimit(1, 4, area.getWidth() / 130);
    const auto rows = (static_cast<int>(_cells.size()) + columns - 1) / columns;
    const auto total = rows * height + juce::jmax(0, rows - 1) * kCellGap;
    const auto width = area.getWidth() - (total > area.getHeight() ? _viewport.getScrollBarThickness() + 2 : 0);
    const auto cellWidth = (width - (columns - 1) * kCellGap) / columns;
    for (int index = 0; index < static_cast<int>(_cells.size()); ++index) {
        _cells[static_cast<size_t>(index)]->setBounds((index % columns) * (cellWidth + kCellGap),
                                                      (index / columns) * (height + kCellGap),
                                                      cellWidth,
                                                      height);
    }
    _cellHost.setSize(width, total);
}

void SoundPickerView::paint(juce::Graphics& g) {
    const auto* group = shownGroup();
    if (group == nullptr) {
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.setFont(ProfilerStyle::Fonts::regular(11.0f));
        g.drawFittedText(tr("No profile on this account yet."), _centre, juce::Justification::centred, 2);
        return;
    }

    if (_knobs != nullptr) {
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.setFont(ProfilerStyle::Fonts::regular(9.0f));
        g.drawText(tr("SETTINGS AT CAPTURE"), _knobArea.withHeight(kHeaderHeight), juce::Justification::centred, false);
    }

    const auto pack = group->isPack();
    if (pack && waitingForDownload()) {
        g.setColour(ProfilerStyle::Colors::text);
        g.setFont(ProfilerStyle::Fonts::regular(11.0f));
        g.drawFittedText(tr("Bought, not downloaded yet"), _centre.withBottom(_download.getY() - 6).removeFromBottom(20),
                         juce::Justification::centred, 1);
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawFittedText(tr("All {0} sounds arrive at once", {juce::String(static_cast<int>(group->sounds.size()))}),
                         _centre.withTop(_download.getBottom() + 6).removeFromTop(20), juce::Justification::centred, 1);
        return;
    }

    if (!pack) {
        auto header = _centre.withHeight(46);
        g.setColour(ProfilerStyle::Colors::text);
        g.setFont(ProfilerStyle::Fonts::bold(14.0f));
        g.drawFittedText(group->title, header.removeFromTop(26), juce::Justification::centred, 1);
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.setFont(ProfilerStyle::Fonts::regular(10.0f));
        if (group->author.isNotEmpty()) {
            g.drawFittedText(tr("By {0}", {group->author}), header, juce::Justification::centred, 1);
        }
        return;
    }

    const auto* sound = shownSound();
    g.setColour(ProfilerStyle::Colors::text);
    g.setFont(ProfilerStyle::Fonts::bold(13.0f));
    g.drawFittedText(sound->id == _activeId ? SoundGroups::soundName(*sound) : tr("Pick a sound"),
                     _centre.withTop(_centre.getBottom() - kFooterHeight).reduced(40, 0), juce::Justification::centred, 1);

    if (!_grid.isValid()) {
        return;
    }
    const auto columns = _grid.gains.size();
    const auto cellWidth = (_cellHost.getWidth() - kVariantWidth - (columns - 1) * kCellGap) / juce::jmax(1, columns);
    g.setColour(ProfilerStyle::Colors::textMuted);
    g.setFont(ProfilerStyle::Fonts::regular(9.0f));
    for (int column = 0; column < columns; ++column) {
        g.drawText(_grid.gains[column].toUpperCase(),
                   _centre.getX() + kVariantWidth + column * (cellWidth + kCellGap), _centre.getY(), cellWidth,
                   kHeaderHeight, juce::Justification::centred, false);
    }

    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(_viewport.getBounds());
    g.setColour(ProfilerStyle::Colors::text);
    for (size_t row = 0; row < _grid.rows.size(); ++row) {
        const auto first = row * static_cast<size_t>(columns);
        if (first >= _cells.size()) {
            break;
        }
        const auto cell = _cells[first]->getBounds();
        g.drawFittedText(_grid.rows[row].variant, _viewport.getX(),
                         _viewport.getY() + cell.getY() - _viewport.getViewPositionY(), kVariantWidth - 6, cell.getHeight(),
                         juce::Justification::centredLeft, 1, 0.7f);
    }
}

int SoundPickerView::getNumRows() {
    return static_cast<int>(_extras.size() + _visible.size());
}

void SoundPickerView::paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool) {
    if (row < 0 || row >= getNumRows()) {
        return;
    }

    juce::String title;
    juce::String detail;
    juce::String badgeText;
    juce::Image cover;
    auto selected = false;
    if (row < static_cast<int>(_extras.size())) {
        const auto& extra = _extras[static_cast<size_t>(row)];
        // La source qui joue est marquée d'un point ; le cadre reste au pack regardé.
        title = extra.selected ? juce::String::fromUTF8("\xe2\x97\x8f ") + extra.title : extra.title;
        detail = extra.detail;
        badgeText = initials(extra.title);
    } else {
        const auto& group = _groups[static_cast<size_t>(_visible[static_cast<size_t>(row) - _extras.size()])];
        title = group.title;
        detail = group.isPack() ? tr("{0} sounds", {juce::String(static_cast<int>(group.sounds.size()))}) : group.author;
        if (group.downloaded() == 0) {
            detail << (detail.isEmpty() ? "" : juce::String::fromUTF8(" \xc2\xb7 ")) << tr("to download");
        }
        badgeText = initials(title);
        selected = group.key == _shownKey;
        const auto found = _covers.find(coverUrlOf(group));
        if (found != _covers.end()) {
            cover = found->second;
        }
    }

    auto area = juce::Rectangle<int>(0, 0, width, height).reduced(1, 2);
    if (selected) {
        g.setColour(_accent.withAlpha(0.10f));
        g.fillRoundedRectangle(area.toFloat(), 6.0f);
        g.setColour(_accent);
        g.drawRoundedRectangle(area.toFloat().reduced(0.5f), 6.0f, 1.0f);
    }
    area.reduce(5, 3);
    const auto badge = area.removeFromLeft(area.getHeight() * 4 / 3);
    if (cover.isValid()) {
        juce::Graphics::ScopedSaveState state(g);
        juce::Path frame;
        frame.addRoundedRectangle(badge.toFloat(), 5.0f);
        g.reduceClipRegion(frame);
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImage(cover, badge.toFloat(), juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
    } else {
        g.setColour(_accent);
        g.drawRoundedRectangle(badge.toFloat(), 5.0f, 1.0f);
        g.setFont(ProfilerStyle::Fonts::bold(10.0f));
        g.drawFittedText(badgeText, badge, juce::Justification::centred, 1);
    }
    area.removeFromLeft(8);
    g.setColour(ProfilerStyle::Colors::text);
    g.setFont(ProfilerStyle::Fonts::bold(11.0f));
    g.drawFittedText(title, area.removeFromTop(area.getHeight() / 2 + 1), juce::Justification::centredLeft, 1, 0.8f);
    g.setColour(ProfilerStyle::Colors::textMuted);
    g.setFont(ProfilerStyle::Fonts::regular(9.0f));
    g.drawFittedText(detail, area, juce::Justification::centredLeft, 1, 0.8f);
}

void SoundPickerView::listBoxItemClicked(int row, const juce::MouseEvent&) {
    if (row < 0 || row >= getNumRows()) {
        return;
    }
    if (row < static_cast<int>(_extras.size())) {
        const auto id = _extras[static_cast<size_t>(row)].id;
        if (onExtraChosen) {
            onExtraChosen(id);
        }
        return;
    }

    const auto& group = _groups[static_cast<size_t>(_visible[static_cast<size_t>(row) - _extras.size()])];
    const auto single = !group.isPack() ? group.sounds.front().id : juce::String{};
    showGroup(group.key);
    // Un profil seul se charge au clic, comme avant.
    if (single.isNotEmpty() && single != _activeId) {
        choose(single);
    }
}
