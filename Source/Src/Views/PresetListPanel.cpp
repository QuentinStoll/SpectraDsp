#include "Views/PresetListPanel.h"

#include "Localisation.h"
#include "MarketplaceClient.h"
#include "PluginProcessor.h"
#include "Stylesheet.h"

namespace {
constexpr int kRowHeight = 32;
constexpr int kRowGap = 8;
constexpr int kHeaderHeight = 22;
constexpr int kSharedMenuBase = 1000;
const juce::String presetsPage{"https://spectradsp.com/presets"};

#if JUCE_WINDOWS
constexpr int kContextMenuKeyCode = 0x5D;
#endif

enum MenuItem {
    renameItem = 1,
    saveItem,
    duplicateItem,
    resetItem,
    newPresetItem,
    deleteItem,
    exportItem,
    shareItem,
    importItem,
    browseItem,
    copyFactoryItem,
    viewOnSiteItem,
    openPageItem
};
}  // namespace

class PresetListPanel::Row : public juce::Component {
   public:
    Row(PresetListPanel& owner, juce::String presetId, juce::String name, bool active)
        : _owner(owner),
          _presetId(std::move(presetId)),
          _name(std::move(name)),
          _active(active) {
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        setWantsKeyboardFocus(false);
    }

    const juce::String& presetId() const noexcept { return _presetId; }

    void setFocused(bool focused) {
        if (_focused != focused) {
            _focused = focused;
            repaint();
        }
    }

    juce::Rectangle<int> textBounds() const {
        return getLocalBounds().withTrimmedLeft(24).withTrimmedRight(8);
    }

    void paint(juce::Graphics& g) override {
        const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
        const auto corner = ProfilerStyle::Surfaces::controlCorner;
        g.setColour(_active ? ProfilerStyle::Colors::accent.withAlpha(0.08f)
                            : (isMouseOver() ? ProfilerStyle::Colors::text.withAlpha(0.04f) : juce::Colours::black));
        g.fillRoundedRectangle(bounds, corner);

        auto border = ProfilerStyle::Colors::border;
        if (_active) {
            border = ProfilerStyle::Colors::accent;
        } else if (_focused) {
            border = ProfilerStyle::Colors::textMuted;
        } else if (isMouseOver()) {
            border = ProfilerStyle::Colors::lighterGrey;
        }
        g.setColour(border);
        g.drawRoundedRectangle(bounds, corner, _active || _focused ? 1.4f : 1.0f);

        const auto dot = juce::Rectangle<float>(6.0f, 6.0f).withCentre({12.0f, bounds.getCentreY()});
        g.setColour(_active ? ProfilerStyle::Colors::accent : ProfilerStyle::Colors::lighterGrey);
        g.fillEllipse(dot);

        g.setColour(ProfilerStyle::Colors::text);
        g.setFont(ProfilerStyle::Fonts::medium(12.0f));
        g.drawFittedText(_name, textBounds(), juce::Justification::centredLeft, 1, 0.8f);
    }

    void mouseEnter(const juce::MouseEvent&) override { repaint(); }
    void mouseExit(const juce::MouseEvent&) override { repaint(); }

    void mouseDown(const juce::MouseEvent& event) override {
        _owner.grabKeyboardFocus();
        _owner.setFocusedId(_presetId);
        if (event.mods.isPopupMenu()) {
            _owner.showContextMenu(_presetId, juce::Rectangle<int>(1, 1).withPosition(event.getScreenPosition()));
        }
    }

    void mouseUp(const juce::MouseEvent& event) override {
        if (event.mouseWasClicked() && !event.mods.isPopupMenu() && event.mods.isLeftButtonDown()) {
            const auto presetId = _presetId;
            const juce::Component::SafePointer<PresetListPanel> owner(&_owner);
            juce::MessageManager::callAsync([owner, presetId]() {
                if (owner != nullptr) {
                    owner->loadPreset(presetId);
                }
            });
        }
    }

   private:
    PresetListPanel& _owner;
    juce::String _presetId;
    juce::String _name;
    bool _active = false;
    bool _focused = false;
};

class PresetListPanel::SectionHeader : public juce::Component {
   public:
    explicit SectionHeader(juce::String text)
        : _text(std::move(text)) {
        setInterceptsMouseClicks(false, false);
    }

    void paint(juce::Graphics& g) override {
        auto area = getLocalBounds();
        g.setColour(ProfilerStyle::Colors::caption);
        g.setFont(ProfilerStyle::Fonts::medium(10.0f));
        const auto width = juce::GlyphArrangement::getStringWidthInt(g.getCurrentFont(), _text);
        g.drawText(_text, area, juce::Justification::centredLeft, false);
        g.setColour(ProfilerStyle::Colors::border);
        const auto lineX = static_cast<float>(width + 10);
        g.drawLine(lineX, area.getCentreY() + 0.5f, static_cast<float>(area.getRight()), area.getCentreY() + 0.5f, 1.0f);
    }

   private:
    juce::String _text;
};

PresetListPanel::PresetListPanel(ProfilerAudioProcessor& processor)
    : _processor(processor) {
    setWantsKeyboardFocus(true);

    _title.setText(tr("PRESETS"), juce::dontSendNotification);
    _title.setFont(ProfilerStyle::Fonts::moduleTitle());
    _title.setColour(juce::Label::textColourId, ProfilerStyle::Colors::caption);
    _title.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(_title);

    _countLabel.setFont(ProfilerStyle::Fonts::moduleTitle());
    _countLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::caption);
    _countLabel.setJustificationType(juce::Justification::centredRight);
    _countLabel.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(_countLabel);

    _helpLabel.setText(tr("Click: load preset and return to the rig.\nRight-click: save, share, import, get presets from the site."),
                       juce::dontSendNotification);
    _helpLabel.setFont(ProfilerStyle::Fonts::regular(10.0f));
    _helpLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::textMuted);
    _helpLabel.setJustificationType(juce::Justification::bottomLeft);
    _helpLabel.setMinimumHorizontalScale(0.7f);
    _helpLabel.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(_helpLabel);

    _viewport.setViewedComponent(&_rowHost, false);
    _viewport.setScrollBarsShown(true, false);
    _viewport.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, ProfilerStyle::Colors::accent);
    _viewport.setWantsKeyboardFocus(false);
    addAndMakeVisible(_viewport);
    _rowHost.addMouseListener(this, false);

    _renameEditor.setSelectAllWhenFocused(true);
    _renameEditor.setFont(ProfilerStyle::Fonts::medium(12.0f));
    _renameEditor.onReturnKey = [this]() { commitRename(); };
    _renameEditor.onEscapeKey = [this]() { cancelRename(); };
    _renameEditor.onFocusLost = [this]() { cancelRename(false); };
    _rowHost.addChildComponent(_renameEditor);

    _processor.getPresetManager().addChangeListener(this);
    _focusedId = _processor.getPresetManager().getCurrentId();
    rebuildRows();
}

PresetListPanel::~PresetListPanel() {
    _jobs.removeAllJobs(true, 10000);
    _processor.getPresetManager().removeChangeListener(this);
    _rowHost.removeMouseListener(this);
}

void PresetListPanel::paint(juce::Graphics& g) {
    if (!_rows.empty()) {
        return;
    }
    g.setColour(ProfilerStyle::Colors::textMuted);
    g.setFont(ProfilerStyle::Fonts::regular(12.0f));
    g.drawFittedText(tr("No saved presets yet.\nRight-click here to save the current chain or get presets from the site."),
                     _viewport.getBounds().removeFromTop(64).reduced(4),
                     juce::Justification::centredLeft,
                     3);
}

void PresetListPanel::resized() {
    auto area = getLocalBounds().reduced(16);
    auto header = area.removeFromTop(22);
    _countLabel.setBounds(header.removeFromRight(40));
    _title.setBounds(header);
    area.removeFromTop(10);
    _helpLabel.setBounds(area.removeFromBottom(32));
    area.removeFromBottom(10);
    _viewport.setBounds(area);
    layoutRows();
}

void PresetListPanel::mouseDown(const juce::MouseEvent& event) {
    if (event.eventComponent != this && event.eventComponent != &_rowHost) {
        return;
    }
    grabKeyboardFocus();
    if (event.mods.isPopupMenu()) {
        showEmptyAreaMenu(juce::Rectangle<int>(1, 1).withPosition(event.getScreenPosition()));
    }
}

bool PresetListPanel::keyPressed(const juce::KeyPress& key) {
    if (key == juce::KeyPress::upKey) {
        moveFocus(-1);
        return true;
    }
    if (key == juce::KeyPress::downKey) {
        moveFocus(1);
        return true;
    }
    if (key == juce::KeyPress::returnKey) {
        if (_focusedId.isNotEmpty()) {
            loadPreset(_focusedId);
        }
        return true;
    }
    if (key.getKeyCode() == juce::KeyPress::F10Key && key.getModifiers().isShiftDown()) {
        if (auto* row = findRow(_focusedId)) {
            showContextMenu(_focusedId, row->getScreenBounds());
        } else {
            showEmptyAreaMenu(_viewport.getScreenBounds().withHeight(kRowHeight));
        }
        return true;
    }
    return false;
}

bool PresetListPanel::keyStateChanged(bool isKeyDown) {
#if JUCE_WINDOWS
    // Windows reports the context-menu key as a modifier, so it never reaches keyPressed().
    const auto down = isKeyDown && juce::KeyPress::isKeyCurrentlyDown(kContextMenuKeyCode);
    if (down && !_contextKeyDown) {
        _contextKeyDown = true;
        if (auto* row = findRow(_focusedId)) {
            showContextMenu(_focusedId, row->getScreenBounds());
        } else {
            showEmptyAreaMenu(_viewport.getScreenBounds().withHeight(kRowHeight));
        }
        return true;
    }
    _contextKeyDown = down;
#else
    juce::ignoreUnused(isKeyDown);
#endif
    return false;
}

void PresetListPanel::rebuildRows() {
    auto& presets = _processor.getPresetManager();
    const auto activeId = presets.getCurrentId();

    for (auto& row : _rows) {
        _rowHost.removeChildComponent(row.get());
    }
    _rows.clear();
    for (auto& header : _headers) {
        _rowHost.removeChildComponent(header.get());
    }
    _headers.clear();

    const auto hasFactory = presets.getUserCount() < presets.getCount();
    bool userHeader = false;
    bool factoryHeader = false;
    for (int index = 0; index < presets.getCount(); ++index) {
        const auto* preset = presets.getPreset(index);
        // Headers only when both kinds are there: a list of the user's own presets stays as before.
        if (hasFactory && !preset->readOnly && !userHeader) {
            userHeader = true;
            _headers.push_back(std::make_unique<SectionHeader>(tr("MY PRESETS")));
            _headers.back()->getProperties().set("before", static_cast<int>(_rows.size()));
            _rowHost.addAndMakeVisible(*_headers.back());
        }
        if (preset->readOnly && !factoryHeader) {
            factoryHeader = true;
            _headers.push_back(std::make_unique<SectionHeader>(tr("FACTORY")));
            _headers.back()->getProperties().set("before", static_cast<int>(_rows.size()));
            _rowHost.addAndMakeVisible(*_headers.back());
        }
        auto row = std::make_unique<Row>(*this, preset->id, preset->name, preset->id == activeId);
        _rowHost.addAndMakeVisible(*row);
        _rows.push_back(std::move(row));
    }

    if (findRow(_focusedId) == nullptr) {
        _focusedId = findRow(activeId) != nullptr ? activeId : (_rows.empty() ? juce::String{} : _rows.front()->presetId());
    }
    for (auto& row : _rows) {
        row->setFocused(row->presetId() == _focusedId);
    }
    if (_renamingId.isNotEmpty() && findRow(_renamingId) == nullptr) {
        cancelRename(false);
    }

    _countLabel.setText(juce::String(presets.getCount()), juce::dontSendNotification);
    _renameEditor.toFront(false);
    layoutRows();
    repaint();
    if (onPresetsChanged) {
        onPresetsChanged();
    }
}

void PresetListPanel::layoutRows() {
    const auto scrollbar = _viewport.getScrollBarThickness() + 2;
    const auto width = juce::jmax(0, _viewport.getWidth() - scrollbar);
    int y = 0;
    for (size_t index = 0; index < _rows.size(); ++index) {
        for (auto& header : _headers) {
            if (static_cast<int>(header->getProperties()["before"]) == static_cast<int>(index)) {
                if (y > 0) {
                    y += 4;
                }
                header->setBounds(2, y, width - 2, kHeaderHeight);
                y += kHeaderHeight + 4;
            }
        }
        _rows[index]->setBounds(0, y, width, kRowHeight);
        y += kRowHeight + kRowGap;
    }
    _rowHost.setSize(width, juce::jmax(_viewport.getHeight(), y));

    if (auto* row = findRow(_renamingId)) {
        _renameEditor.setBounds(row->getBounds().withTrimmedLeft(18).reduced(2, 3));
    }
}

PresetListPanel::Row* PresetListPanel::findRow(const juce::String& presetId) const {
    if (presetId.isEmpty()) {
        return nullptr;
    }
    for (const auto& row : _rows) {
        if (row->presetId() == presetId) {
            return row.get();
        }
    }
    return nullptr;
}

int PresetListPanel::focusedRowIndex() const {
    for (int index = 0; index < static_cast<int>(_rows.size()); ++index) {
        if (_rows[static_cast<size_t>(index)]->presetId() == _focusedId) {
            return index;
        }
    }
    return -1;
}

void PresetListPanel::setFocusedId(const juce::String& presetId) {
    _focusedId = presetId;
    for (auto& row : _rows) {
        row->setFocused(row->presetId() == _focusedId);
    }
    if (auto* row = findRow(_focusedId)) {
        const auto bounds = row->getBounds();
        auto view = _viewport.getViewPosition();
        if (bounds.getY() < view.y) {
            view.y = bounds.getY();
        } else if (bounds.getBottom() > view.y + _viewport.getViewHeight()) {
            view.y = bounds.getBottom() - _viewport.getViewHeight();
        }
        _viewport.setViewPosition(view);
    }
}

void PresetListPanel::moveFocus(int delta) {
    if (_rows.empty()) {
        return;
    }
    const auto current = focusedRowIndex();
    const auto next = current < 0 ? 0 : juce::jlimit(0, static_cast<int>(_rows.size()) - 1, current + delta);
    setFocusedId(_rows[static_cast<size_t>(next)]->presetId());
}

void PresetListPanel::loadPreset(const juce::String& presetId) {
    const auto index = _processor.getPresetManager().indexOfId(presetId);
    if (index < 0) {
        report(tr("Preset not found."), false);
        return;
    }

    juce::String warning;
    if (!_processor.applyPreset(index, &warning)) {
        report(warning.isNotEmpty() ? warning : tr("Could not load the preset."), false);
        return;
    }
    if (onPresetLoaded) {
        onPresetLoaded(warning);
    }
}

void PresetListPanel::showContextMenu(const juce::String& presetId, juce::Rectangle<int> screenTarget) {
    cancelRename();
    const auto& presets = _processor.getPresetManager();
    const auto* preset = presets.getPreset(presets.indexOfId(presetId));
    if (preset == nullptr) {
        return;
    }
    const auto readOnly = preset->readOnly;
    const auto fromSite = preset->sourceKind == "marketplace" && preset->sourceId.isNotEmpty();

    juce::PopupMenu menu;
    if (readOnly) {
        menu.addItem(copyFactoryItem, tr("Save as my preset"));
        menu.addItem(exportItem, tr("Export to a file..."));
    } else {
        menu.addItem(renameItem, tr("Rename"));
        menu.addItem(saveItem, tr("Save current preset"));
        menu.addItem(duplicateItem, tr("Duplicate"));
        menu.addSeparator();
        menu.addItem(exportItem, tr("Export to a file..."));
        menu.addItem(shareItem, tr("Share on spectradsp.com..."));
        if (fromSite) {
            menu.addItem(viewOnSiteItem, tr("View on spectradsp.com"));
        }
        menu.addSeparator();
        menu.addItem(juce::PopupMenu::Item(tr("Reset to empty")).setID(resetItem).setColour(ProfilerStyle::Colors::accent));
        menu.addItem(juce::PopupMenu::Item(tr("Delete")).setID(deleteItem).setColour(ProfilerStyle::Colors::accent));
    }

    const juce::Component::SafePointer<PresetListPanel> safeThis(this);
    const auto sourceId = preset->sourceId;
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(screenTarget),
                       [safeThis, presetId, sourceId](int result) {
                           if (safeThis == nullptr) {
                               return;
                           }
                           switch (result) {
                               case renameItem:
                                   safeThis->beginRename(presetId);
                                   break;
                               case saveItem:
                                   safeThis->saveCurrentChainInto(presetId);
                                   break;
                               case duplicateItem:
                               case copyFactoryItem:
                                   safeThis->duplicatePreset(presetId);
                                   break;
                               case resetItem:
                                   safeThis->resetPresetToEmpty(presetId);
                                   break;
                               case deleteItem:
                                   safeThis->deletePreset(presetId);
                                   break;
                               case exportItem:
                                   safeThis->exportPreset(presetId);
                                   break;
                               case shareItem:
                                   safeThis->sharePreset(presetId);
                                   break;
                               case viewOnSiteItem:
                                   juce::URL(presetsPage + "/" + juce::URL::addEscapeChars(sourceId, true)).launchInDefaultBrowser();
                                   break;
                               default:
                                   safeThis->grabKeyboardFocus();
                                   break;
                           }
                       });
}

void PresetListPanel::showEmptyAreaMenu(juce::Rectangle<int> screenTarget) {
    cancelRename();
    juce::PopupMenu menu;
    menu.addItem(newPresetItem, tr("Save current chain as new preset"));
    menu.addSeparator();
    menu.addItem(browseItem, tr("Get presets from spectradsp.com..."));
    menu.addItem(importItem, tr("Import a preset file..."));
    menu.addItem(openPageItem, tr("Open the presets page"));
    const juce::Component::SafePointer<PresetListPanel> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(screenTarget), [safeThis](int result) {
        if (safeThis == nullptr) {
            return;
        }
        switch (result) {
            case newPresetItem:
                safeThis->saveCurrentChainAsNewPreset();
                break;
            case browseItem:
                safeThis->browseSharedPresets();
                break;
            case importItem:
                safeThis->importPresetFile();
                break;
            case openPageItem:
                juce::URL(presetsPage).launchInDefaultBrowser();
                break;
            default:
                break;
        }
    });
}

void PresetListPanel::deletePreset(const juce::String& presetId) {
    const auto* preset = _processor.getPresetManager().getPreset(_processor.getPresetManager().indexOfId(presetId));
    if (preset == nullptr) {
        report(tr("Preset not found."), false);
        return;
    }
    confirm(tr("Delete"),
            tr("Delete \"{0}\"? This cannot be undone.", {preset->name}),
            tr("Delete"),
            [safeThis = juce::Component::SafePointer<PresetListPanel>(this), presetId]() {
                if (safeThis == nullptr) {
                    return;
                }
                auto& presets = safeThis->_processor.getPresetManager();
                juce::String error;
                if (presets.deletePreset(presets.indexOfId(presetId), &error)) {
                    safeThis->_processor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Preset deleted.");
                    safeThis->report(tr("Preset deleted"), true);
                } else {
                    safeThis->_processor.logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Preset deletion failed.");
                    safeThis->report(error.isNotEmpty() ? error : tr("Could not delete the preset."), false);
                }
            });
}

void PresetListPanel::exportPreset(const juce::String& presetId) {
    const auto& presets = _processor.getPresetManager();
    const auto* preset = presets.getPreset(presets.indexOfId(presetId));
    if (preset == nullptr) {
        report(tr("Preset not found."), false);
        return;
    }
    auto safeName = juce::File::createLegalFileName(preset->name);
    if (safeName.isEmpty()) {
        safeName = "Preset";
    }
    const auto start = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                           .getChildFile(safeName + PresetManager::fileExtension);
    _chooser = std::make_unique<juce::FileChooser>(tr("Export to a file..."), start, "*" + juce::String(PresetManager::fileExtension));
    const juce::Component::SafePointer<PresetListPanel> safeThis(this);
    _chooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles |
                              juce::FileBrowserComponent::warnAboutOverwriting,
                          [safeThis, presetId](const juce::FileChooser& chooser) {
                              if (safeThis == nullptr) {
                                  return;
                              }
                              auto target = chooser.getResult();
                              if (target == juce::File{}) {
                                  return;
                              }
                              target = target.withFileExtension(PresetManager::fileExtension);
                              auto& manager = safeThis->_processor.getPresetManager();
                              const auto* stored = manager.getPreset(manager.indexOfId(presetId));
                              if (stored == nullptr) {
                                  safeThis->report(tr("Preset not found."), false);
                                  return;
                              }
                              const auto annotated = safeThis->_processor.annotatePreset(*stored);
                              if (target.replaceWithText(manager.toSharedText(annotated))) {
                                  safeThis->_processor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Preset exported.");
                                  safeThis->report(tr("Preset exported"), true);
                              } else {
                                  safeThis->report(tr("Could not write the preset."), false);
                                  safeThis->_processor.logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Preset export failed.");
                              }
                          });
}

void PresetListPanel::importPresetFile() {
    _chooser = std::make_unique<juce::FileChooser>(tr("Import a preset file..."),
                                                   juce::File::getSpecialLocation(juce::File::userDocumentsDirectory),
                                                   "*" + juce::String(PresetManager::fileExtension));
    const juce::Component::SafePointer<PresetListPanel> safeThis(this);
    _chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safeThis](const juce::FileChooser& chooser) {
                              if (safeThis == nullptr || chooser.getResult() == juce::File{}) {
                                  return;
                              }
                              juce::String newId;
                              juce::String error;
                              if (!safeThis->_processor.getPresetManager().importPresetFile(chooser.getResult(), &newId, &error)) {
                                  safeThis->_processor.logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Preset import failed.");
                                  safeThis->report(error.isNotEmpty() ? error : tr("Could not import the preset."), false);
                                  return;
                              }
                              safeThis->_focusedId = newId;
                              safeThis->report(tr("Preset imported"), true);
                              safeThis->_processor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Preset imported.");
                              safeThis->loadPreset(newId);
                          });
}

void PresetListPanel::sharePreset(const juce::String& presetId) {
    const auto& presets = _processor.getPresetManager();
    const auto* preset = presets.getPreset(presets.indexOfId(presetId));
    if (preset == nullptr) {
        report(tr("Preset not found."), false);
        return;
    }

    // Une capture faite sur cet ordinateur n'est pas en ligne : les autres ne l'auraient pas.
    const auto annotated = _processor.annotatePreset(*preset);
    for (const auto& capture : annotated.captures) {
        const auto* entry = _processor.getProfileCatalog().find(capture.id, ProfileCatalog::kindFromName(capture.kind));
        if (entry != nullptr && entry->local) {
            report(tr("\"{0}\" is your own capture. Others cannot get it, so this preset cannot be shared yet.",
                      {entry->title}),
                   false);
            return;
        }
    }

    Marketplace::Session session;
    if (!Marketplace::loadSession(Marketplace::defaultSessionFile(), session)) {
        report(tr("Sign in to share a preset."), false);
        return;
    }

    auto* window = new juce::AlertWindow(tr("Share on spectradsp.com..."),
                                         tr("Everyone will be able to download it for free. It stays yours: you can remove it on the site."),
                                         juce::MessageBoxIconType::NoIcon,
                                         this);
    window->addTextEditor("title", preset->name, tr("Name"));
    window->addTextEditor("description", preset->description, tr("What it is for (style, guitar, pickups)"));
    window->addTextEditor("tags", preset->tags.joinIntoString(", "), tr("Tags, separated by commas"));
    window->addButton(tr("Share"), 1, juce::KeyPress(juce::KeyPress::returnKey));
    window->addButton(tr("Cancel"), 0, juce::KeyPress(juce::KeyPress::escapeKey));

    const juce::Component::SafePointer<PresetListPanel> safeThis(this);
    window->enterModalState(true,
                            juce::ModalCallbackFunction::create([safeThis, window, annotated](int result) {
                                if (safeThis == nullptr || result != 1) {
                                    return;
                                }
                                const auto title = window->getTextEditorContents("title").trim();
                                const auto description = window->getTextEditorContents("description").trim();
                                juce::StringArray tags;
                                tags.addTokens(window->getTextEditorContents("tags"), ",", "");
                                tags.trim();
                                tags.removeEmptyStrings();
                                tags.removeDuplicates(true);
                                while (tags.size() > 8) {
                                    tags.remove(tags.size() - 1);
                                }
                                auto document = annotated;
                                document.name = title;
                                document.description = description;
                                document.tags = tags;
                                const auto text = safeThis->_processor.getPresetManager().toSharedText(document);
                                safeThis->report(tr("Sharing the preset..."), true);
                                safeThis->_jobs.addJob([safeThis, title, description, tags, text]() {
                                    Marketplace::Client client;
                                    Marketplace::Session working;
                                    auto library = client.loadSavedSession(working);
                                    Marketplace::CaptureResult published;
                                    if (library.status != Marketplace::Status::Success) {
                                        published.status = library.status;
                                        published.message = library.message.isNotEmpty() ? library.message
                                                                                         : tr("Sign in to share a preset.");
                                    } else {
                                        published = client.publishPreset(working.accessToken, title, description, tags, text);
                                    }
                                    juce::MessageManager::callAsync([safeThis, published]() {
                                        if (safeThis == nullptr) {
                                            return;
                                        }
                                        if (published.status == Marketplace::Status::Success) {
                                            safeThis->_processor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Preset shared.");
                                            safeThis->report(tr("Preset shared. It is on spectradsp.com/presets."), true);
                                            if (published.id.isNotEmpty()) {
                                                juce::URL(presetsPage + "/" + published.id).launchInDefaultBrowser();
                                            }
                                        } else {
                                            safeThis->_processor.logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Preset sharing failed.");
                                            safeThis->report(published.message.isNotEmpty() ? published.message
                                                                                            : tr("Could not share the preset."),
                                                             false);
                                        }
                                    });
                                });
                            }),
                            true);
}

void PresetListPanel::browseSharedPresets() {
    report(tr("Loading the presets..."), true);
    const auto target = _viewport.getScreenBounds().withHeight(kRowHeight);
    const juce::Component::SafePointer<PresetListPanel> safeThis(this);
    _jobs.addJob([safeThis, target]() {
        Marketplace::Client client;
        auto listing = std::make_shared<Marketplace::PresetListResult>(client.listPresets("all", {}));
        juce::MessageManager::callAsync([safeThis, listing, target]() {
            if (safeThis == nullptr) {
                return;
            }
            if (listing->status != Marketplace::Status::Success) {
                safeThis->report(listing->message.isNotEmpty() ? listing->message : tr("Could not load the presets."), false);
                return;
            }
            safeThis->_shared = std::move(listing->presets);
            safeThis->showSharedPresets(target);
        });
    });
}

void PresetListPanel::showSharedPresets(juce::Rectangle<int> screenTarget) {
    if (_shared.empty()) {
        report(tr("No shared presets yet. Be the first: right-click a preset, then Share."), true);
        return;
    }
    juce::PopupMenu official;
    juce::PopupMenu community;
    for (size_t index = 0; index < _shared.size() && index < 400; ++index) {
        const auto& shared = _shared[index];
        auto label = shared.title;
        if (!shared.official && shared.authorName.isNotEmpty()) {
            label += "  -  " + shared.authorName;
        }
        if (!shared.captureTitles.isEmpty()) {
            label += "  (" + shared.captureTitles.joinIntoString(", ") + ")";
        }
        auto& menu = shared.official ? official : community;
        menu.addItem(kSharedMenuBase + static_cast<int>(index), label);
    }
    juce::PopupMenu menu;
    menu.addSectionHeader(tr("Presets on spectradsp.com"));
    if (official.getNumItems() > 0) {
        menu.addSubMenu("SpectraDSP", official);
    }
    if (community.getNumItems() > 0) {
        menu.addSubMenu(tr("Community"), community);
    }
    menu.addSeparator();
    menu.addItem(openPageItem, tr("Open the presets page"));

    const juce::Component::SafePointer<PresetListPanel> safeThis(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(screenTarget), [safeThis](int result) {
        if (safeThis == nullptr) {
            return;
        }
        if (result == openPageItem) {
            juce::URL(presetsPage).launchInDefaultBrowser();
            return;
        }
        const auto index = result - kSharedMenuBase;
        if (index >= 0 && index < static_cast<int>(safeThis->_shared.size())) {
            safeThis->takeSharedPreset(safeThis->_shared[static_cast<size_t>(index)]);
        }
    });
}

void PresetListPanel::takeSharedPreset(const Marketplace::SharedPreset& shared) {
    report(tr("Downloading \"{0}\"...", {shared.title}), true);
    const juce::Component::SafePointer<PresetListPanel> safeThis(this);
    const auto presetId = shared.id;
    _jobs.addJob([safeThis, presetId]() {
        Marketplace::Client client;
        auto download = std::make_shared<Marketplace::DownloadResult>(client.downloadPreset(presetId));
        juce::MessageManager::callAsync([safeThis, download, presetId]() {
            if (safeThis == nullptr) {
                return;
            }
            if (download->status != Marketplace::Status::Success) {
                safeThis->_processor.logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Preset download failed.");
                safeThis->report(download->message.isNotEmpty() ? download->message : tr("Could not download this preset."), false);
                return;
            }
            juce::String newId;
            juce::String error;
            if (!safeThis->_processor.getPresetManager().importPresetText(download->body.toString(), "marketplace", presetId,
                                                                          &newId, &error)) {
                safeThis->report(error.isNotEmpty() ? error : tr("Could not import the preset."), false);
                return;
            }
            safeThis->_focusedId = newId;
            safeThis->_processor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Preset downloaded and imported.");
            safeThis->loadPreset(newId);
        });
    });
}

void PresetListPanel::beginRename(const juce::String& presetId) {
    const auto* preset = _processor.getPresetManager().getPreset(_processor.getPresetManager().indexOfId(presetId));
    if (preset == nullptr) {
        return;
    }
    _renamingId = presetId;
    _renameEditor.setText(preset->name, juce::dontSendNotification);
    layoutRows();
    _renameEditor.setVisible(true);
    _renameEditor.toFront(false);
    _renameEditor.grabKeyboardFocus();
    _renameEditor.selectAll();
}

void PresetListPanel::commitRename() {
    if (_renamingId.isEmpty()) {
        return;
    }
    auto& presets = _processor.getPresetManager();
    const auto index = presets.indexOfId(_renamingId);
    const auto* preset = presets.getPreset(index);
    const auto newName = _renameEditor.getText().trim();
    if (preset != nullptr && newName == preset->name) {
        cancelRename();
        return;
    }

    juce::String error;
    if (!presets.renamePreset(index, newName, &error)) {
        _processor.logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Preset rename failed.");
        report(error.isNotEmpty() ? error : tr("Could not rename the preset."), false);
        _renameEditor.grabKeyboardFocus();
        return;
    }
    cancelRename();
    report(tr("Preset renamed"), true);
    _processor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Preset renamed.");
}

void PresetListPanel::cancelRename(bool refocusList) {
    if (_renamingId.isEmpty()) {
        return;
    }
    _renamingId.clear();
    _renameEditor.setVisible(false);
    if (refocusList && isShowing()) {
        grabKeyboardFocus();
    }
}

void PresetListPanel::saveCurrentChainInto(const juce::String& presetId) {
    const auto index = _processor.getPresetManager().indexOfId(presetId);
    const auto* preset = _processor.getPresetManager().getPreset(index);
    if (preset == nullptr) {
        report(tr("Preset not found."), false);
        return;
    }

    auto save = [safeThis = juce::Component::SafePointer<PresetListPanel>(this), presetId]() {
        if (safeThis == nullptr) {
            return;
        }
        juce::String error;
        const auto target = safeThis->_processor.getPresetManager().indexOfId(presetId);
        if (safeThis->_processor.overwritePresetWithCurrentChain(target, &error)) {
            safeThis->report(tr("Preset saved"), true);
        } else {
            safeThis->report(error.isNotEmpty() ? error : tr("Could not save the preset."), false);
        }
    };

    if (_processor.presetMatchesCurrentChain(index)) {
        save();
        return;
    }
    confirm(tr("Save current preset"),
            tr("Replace \"{0}\" with the current chain? Its saved settings will be overwritten.", {preset->name}),
            tr("Save"),
            std::move(save));
}

void PresetListPanel::duplicatePreset(const juce::String& presetId) {
    auto& presets = _processor.getPresetManager();
    juce::String newId;
    juce::String error;
    if (!presets.duplicatePreset(presets.indexOfId(presetId), &newId, &error)) {
        report(error.isNotEmpty() ? error : tr("Could not duplicate the preset."), false);
        return;
    }
    _focusedId = newId;
    report(tr("Preset duplicated"), true);
}

void PresetListPanel::resetPresetToEmpty(const juce::String& presetId) {
    const auto* preset = _processor.getPresetManager().getPreset(_processor.getPresetManager().indexOfId(presetId));
    if (preset == nullptr) {
        report(tr("Preset not found."), false);
        return;
    }

    confirm(tr("Reset to empty"),
            tr("Reset \"{0}\" to an empty chain? Its blocks and settings will be lost.", {preset->name}),
            tr("Reset"),
            [safeThis = juce::Component::SafePointer<PresetListPanel>(this), presetId]() {
                if (safeThis == nullptr) {
                    return;
                }
                juce::String error;
                const auto target = safeThis->_processor.getPresetManager().indexOfId(presetId);
                if (safeThis->_processor.resetPresetToEmpty(target, &error)) {
                    safeThis->report(tr("Preset reset to an empty chain"), true);
                } else {
                    safeThis->report(error.isNotEmpty() ? error : tr("Could not reset the preset."), false);
                }
            });
}

void PresetListPanel::saveCurrentChainAsNewPreset() {
    auto& presets = _processor.getPresetManager();
    auto number = presets.getUserCount() + 1;
    while (presets.isNameTaken("Preset " + juce::String(number))) {
        ++number;
    }

    juce::String error;
    if (_processor.saveCurrentPreset("Preset " + juce::String(number), &error)) {
        _focusedId = presets.getCurrentId();
        report(tr("Preset saved"), true);
    } else {
        report(error.isNotEmpty() ? error : tr("Could not save the preset."), false);
    }
}

void PresetListPanel::confirm(const juce::String& title,
                              const juce::String& message,
                              const juce::String& confirmLabel,
                              std::function<void()> onConfirmed) {
    juce::AlertWindow::showAsync(juce::MessageBoxOptions()
                                     .withIconType(juce::MessageBoxIconType::WarningIcon)
                                     .withTitle(title)
                                     .withMessage(message)
                                     .withButton(confirmLabel)
                                     .withButton(tr("Cancel"))
                                     .withParentComponent(getTopLevelComponent()),
                                 [safeThis = juce::Component::SafePointer<PresetListPanel>(this),
                                  onConfirmed = std::move(onConfirmed)](int result) {
                                     if (result == 1 && onConfirmed) {
                                         onConfirmed();
                                     }
                                     if (safeThis != nullptr && safeThis->isShowing()) {
                                         safeThis->grabKeyboardFocus();
                                     }
                                 });
}

void PresetListPanel::report(const juce::String& message, bool success) {
    if (onStatus) {
        onStatus(message, success);
    }
}

void PresetListPanel::changeListenerCallback(juce::ChangeBroadcaster* source) {
    if (source == &_processor.getPresetManager()) {
        rebuildRows();
    }
}
