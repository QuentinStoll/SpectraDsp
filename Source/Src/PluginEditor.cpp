#include "PluginEditor.h"

#include <algorithm>
#include <thread>
#include <tracy/Tracy.hpp>
#include <vector>

#if JUCE_WINDOWS
#include <dwmapi.h>
#include <windows.h>
#endif

#include "BinaryData.h"
#include "Fx/FxCatalog.h"
#include "Localisation.h"
#include "ProfileManager.h"
#include "ProfilerConstantValues.h"
#include "StandaloneAudio.h"
#include "Stylesheet.h"

namespace {
constexpr int kHostChromeRetryLimit = 10;

#if JUCE_WINDOWS
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1
#define DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1 19
#endif

void setImmersiveDarkMode(HWND hwnd) {
    if (hwnd == nullptr) {
        return;
    }

    BOOL enabled = TRUE;
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &enabled, sizeof(enabled));
    DwmSetWindowAttribute(hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE_BEFORE_20H1, &enabled, sizeof(enabled));
}

bool isDedicatedPluginFrame(HWND hwnd, int editorWidthPx, int editorHeightPx) {
    if (hwnd == nullptr) {
        return false;
    }

    RECT bounds{};
    if (!GetWindowRect(hwnd, &bounds)) {
        return false;
    }

    const auto width = bounds.right - bounds.left;
    const auto height = bounds.bottom - bounds.top;
    return width >= editorWidthPx - 16 && width <= editorWidthPx + 96 && height >= editorHeightPx - 16 && height <= editorHeightPx + 96;
}

void stripNativeFrame(HWND hwnd, int editorWidthPx, int editorHeightPx) {
    if (hwnd == nullptr) {
        return;
    }

    auto style = GetWindowLongPtr(hwnd, GWL_STYLE);
    auto exStyle = GetWindowLongPtr(hwnd, GWL_EXSTYLE);
    style &= ~(WS_CAPTION | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU);
    exStyle &= ~(WS_EX_CLIENTEDGE | WS_EX_WINDOWEDGE | WS_EX_DLGMODALFRAME | WS_EX_STATICEDGE);
    SetWindowLongPtr(hwnd, GWL_STYLE, style);
    SetWindowLongPtr(hwnd, GWL_EXSTYLE, exStyle);

    MARGINS margins{0, 0, 0, 0};
    DwmExtendFrameIntoClientArea(hwnd, &margins);
    setImmersiveDarkMode(hwnd);

    RECT client{0, 0, editorWidthPx, editorHeightPx};
    AdjustWindowRectEx(&client, static_cast<DWORD>(GetWindowLongPtr(hwnd, GWL_STYLE)), FALSE,
                       static_cast<DWORD>(GetWindowLongPtr(hwnd, GWL_EXSTYLE)));
    SetWindowPos(hwnd, nullptr, 0, 0, client.right - client.left, client.bottom - client.top,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void restyleWindowsHostFrame(HWND pluginHwnd, int editorWidthPx, int editorHeightPx) {
    if (pluginHwnd == nullptr) {
        return;
    }

    setImmersiveDarkMode(pluginHwnd);

    auto* parent = GetParent(pluginHwnd);
    if (parent != nullptr) {
        setImmersiveDarkMode(parent);
    }

    auto* root = GetAncestor(pluginHwnd, GA_ROOT);
    if (root == nullptr || root == GetDesktopWindow()) {
        return;
    }

    setImmersiveDarkMode(root);
    if (isDedicatedPluginFrame(root, editorWidthPx, editorHeightPx) || isDedicatedPluginFrame(parent, editorWidthPx, editorHeightPx)) {
        stripNativeFrame(isDedicatedPluginFrame(root, editorWidthPx, editorHeightPx) ? root : parent,
                         editorWidthPx, editorHeightPx);
    }
}
#endif

juce::Point<int> standaloneMaxSize() {
    juce::Rectangle<int> area;
    for (const auto& display : juce::Desktop::getInstance().getDisplays().displays) {
        area = area.getUnion(display.totalArea);
    }

    if (area.isEmpty()) {
        return {8192, 8192};
    }

    return {juce::jmax(editorWidth, area.getWidth()), juce::jmax(editorHeight, area.getHeight())};
}

std::vector<int> pathBSlotsForFork(SignalChain::ForkGraph graph, int forkId) {
    std::vector<int> slots;
    SignalChain::sortForks(graph);
    int offset = 0;
    for (const auto& fork : graph.forks) {
        if (fork.id == forkId) {
            for (int column = 0; column < fork.columnCount(); ++column) {
                const auto index = offset + column;
                if (index < SignalChain::ParallelRoute::pathBCount && fork.laneAt(column) != SignalChain::Stage::Empty) {
                    slots.push_back(SignalChain::pathBSlotForIndex(index));
                }
            }
            break;
        }
        offset += fork.columnCount();
    }
    return slots;
}
}  // namespace

ProfilerAudioProcessorEditor::Views::Views(ProfilerAudioProcessor& processor, bool restoreLastPreset)
    : topBar(processor, restoreLastPreset),
      inputGatePanel(processor._apvts),
      ampPanel(processor),
      cabinetPanel(processor),
      eqPanel(processor._apvts),
      pedalPanel(processor),
      masterPanel(processor),
      fxPanel(processor),
      routeMixPanel(processor._apvts),
      settingsView(processor),
      stageView(processor),
      libraryView(processor) {
    closeOverlayButton.setButtonText(tr("Close"));
}

ProfilerAudioProcessorEditor::ProfilerAudioProcessorEditor(ProfilerAudioProcessor& p)
    : AudioProcessorEditor(&p),
      _audioProcessor(p) {
    setLookAndFeel(&_customLookAndFeel);
    setOpaque(true);
    setColour(juce::ResizableWindow::backgroundColourId, juce::Colours::black);

    setResizable(true, true);
    if (_audioProcessor.wrapperType == juce::AudioProcessor::wrapperType_Standalone) {
        const auto maxSize = standaloneMaxSize();
        setResizeLimits(editorWidth, editorHeight, maxSize.x, maxSize.y);
        setSize(editorWidth, editorHeight);
    } else {
        setResizeLimits(editorMinWidth, editorMinHeight, editorWidth, editorHeight);
        getConstrainer()->setFixedAspectRatio(editorWidth / static_cast<double>(editorHeight));
        setSize(editorWidth, editorHeight);
    }
    setBroughtToFrontOnMouseClick(true);

    _ui = std::make_unique<Views>(_audioProcessor, true);
    buildViews();
    _audioProcessor._apvts.state.addListener(this);
    _audioProcessor.getProfileManager().addChangeListener(this);
    _audioProcessor.getStageBroadcaster().addChangeListener(this);
    _audioProcessor._apvts.addParameterListener("isEqEnabled", this);
    _audioProcessor._apvts.addParameterListener("isGateEnabled", this);
    _audioProcessor._apvts.addParameterListener("isAmpEnabled", this);
    _audioProcessor._apvts.addParameterListener("isCabEnabled", this);
    _audioProcessor._apvts.addParameterListener("isPedalEnabled", this);
    _audioProcessor._apvts.addParameterListener("noise", this);

    showEditPanel(SignalChainStrip::BlockId::AmpProfiler);
    updateChainStatus();
    setWantsKeyboardFocus(true);
    startTimerHz(30);
    resized();

#if JUCE_WINDOWS
    if (_audioProcessor.wrapperType == juce::AudioProcessor::wrapperType_Standalone) {
        CreateMutexW(nullptr, FALSE, L"SpectraStandaloneMutex");
    }
#endif

    checkForAppUpdate(false);

    if (_audioProcessor.wrapperType == juce::AudioProcessor::wrapperType_Standalone) {
        // A saved WASAPI exclusive setup would lock the output device away from every other application.
        juce::MessageManager::callAsync([]() { StandaloneAudio::moveOffExclusiveMode(); });
        // The FX loop jacks chosen last time.
        juce::MessageManager::callAsync([&processor = _audioProcessor]() {
            StandaloneAudio::applyBuses(processor, processor.layoutForRouting(processor.getOutputRouting()));
        });
    }

    juce::MessageManager::callAsync([safeThis = juce::Component::SafePointer<ProfilerAudioProcessorEditor>(this)]() {
        if (safeThis != nullptr) {
            safeThis->grabKeyboardFocus();
        }
    });
}

void ProfilerAudioProcessorEditor::buildViews() {
    addAndMakeVisible(_ui->content);
    _ui->content.addAndMakeVisible(_ui->topBar);
    _ui->content.addAndMakeVisible(_ui->signalChain);
    _ui->content.addAndMakeVisible(_ui->editHost);
    _ui->editHost.setInterceptsMouseClicks(false, true);
    _ui->editHost.addAndMakeVisible(_ui->inputGatePanel);
    _ui->editHost.addAndMakeVisible(_ui->ampPanel);
    _ui->editHost.addAndMakeVisible(_ui->cabinetPanel);
    _ui->editHost.addAndMakeVisible(_ui->eqPanel);
    _ui->editHost.addAndMakeVisible(_ui->pedalPanel);
    _ui->editHost.addAndMakeVisible(_ui->masterPanel);
    _ui->editHost.addAndMakeVisible(_ui->fxPanel);
    _ui->editHost.addChildComponent(_ui->routeMixPanel);
    _ui->editHost.addChildComponent(_ui->blockPicker);

    _ui->settingsHost.addAndMakeVisible(_ui->settingsView);
    _ui->content.addChildComponent(_ui->settingsHost);
    _ui->content.addChildComponent(_ui->libraryView);
    _ui->content.addChildComponent(_ui->stageView);

    _ui->exportViewport.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, ProfilerStyle::Colors::accent);
    _ui->exportViewport.setViewedComponent(&_ui->exportModule, false);
    _ui->exportViewport.setScrollBarsShown(true, false);
    _ui->content.addChildComponent(_ui->exportViewport);
    _ui->content.addChildComponent(_ui->closeOverlayButton);
    _ui->content.addChildComponent(_ui->notificationBanner);
    addChildComponent(_ui->updateOffer);

    _ui->topBar.onSettingsClicked = [this]() {
        showOverlay(_overlayMode == OverlayMode::Settings ? OverlayMode::None : OverlayMode::Settings);
    };
    _ui->topBar.onLiveClicked = [this]() {
        showOverlay(_overlayMode == OverlayMode::Live ? OverlayMode::None : OverlayMode::Live);
    };
    _ui->stageView.onSoundChanged = [this]() {
        refreshAfterPresetApplied();
    };
    _ui->topBar.onLibraryClicked = [this]() {
        showOverlay(_overlayMode == OverlayMode::Library ? OverlayMode::None : OverlayMode::Library);
    };
    _ui->topBar.onLogoClicked = [this]() {
        showStudio();
    };
    _ui->topBar.onStatus = [this](const juce::String& message, bool success) { showStatus(message, success); };
    _ui->topBar.onPresetApplied = [this]() {
        refreshAfterPresetApplied();
    };
    _ui->libraryView.onPresetLoaded = [this](const juce::String& warning) {
        refreshAfterPresetApplied();
        showStudio();
        if (warning.isNotEmpty()) {
            showStatus(warning, false);
        }
    };
    _ui->ampPanel.onProfileUnavailable = [this](const juce::String& id) {
        showOverlay(OverlayMode::Library);
        _ui->libraryView.downloadAccountProfile(id);
    };
    _ui->cabinetPanel.onProfileUnavailable = [this](const juce::String& id) {
        showOverlay(OverlayMode::Library);
        _ui->libraryView.downloadAccountProfile(id);
    };
    _ui->closeOverlayButton.onClick = [this]() {
        showStudio();
    };
    _ui->ampPanel.onStatusMessage = [this](const juce::String& message, bool success) {
        showStatus(message, success);
    };
    _ui->ampPanel.onAssetsChanged = [this]() {
        updateChainStatus();
    };
    _ui->cabinetPanel.onStatusMessage = [this](const juce::String& message, bool success) {
        showStatus(message, success);
    };
    _ui->cabinetPanel.onAssetsChanged = [this]() {
        updateChainStatus();
    };
    _ui->pedalPanel.onProfileUnavailable = [this](const juce::String& id) {
        showOverlay(OverlayMode::Library);
        _ui->libraryView.downloadAccountProfile(id);
    };
    const auto downloadFor = [this](auto& panel) {
        return [this, &panel](std::vector<juce::String> ids, const juce::String& thenLoad) {
            panel.setDownloading(true);
            showStatus(tr("Downloading..."), true);
            juce::Component::SafePointer<ProfilerAudioProcessorEditor> safe(this);
            _ui->libraryView.downloadSounds(std::move(ids), [safe, &panel, thenLoad](bool success, const juce::String& message) {
                if (safe == nullptr) {
                    return;
                }
                panel.setDownloading(false);
                safe->showStatus(message, success);
                if (success && thenLoad.isNotEmpty() && panel.isVisible()) {
                    panel.loadProfile(thenLoad);
                }
            });
        };
    };
    _ui->ampPanel.onDownloadRequested = downloadFor(_ui->ampPanel);
    _ui->cabinetPanel.onDownloadRequested = downloadFor(_ui->cabinetPanel);
    _ui->pedalPanel.onDownloadRequested = downloadFor(_ui->pedalPanel);
    _ui->pedalPanel.onStatusMessage = [this](const juce::String& message, bool success) {
        showStatus(message, success);
    };
    _ui->pedalPanel.onAssetsChanged = [this]() {
        updateChainStatus();
    };

    _ui->signalChain.onBlockSelected = [this](SignalChainStrip::BlockId blockId) {
        closeBlockPicker();
        showEditPanel(blockId);
    };
    _ui->signalChain.onBlockBypassToggled = [this](SignalChainStrip::BlockId blockId) {
        toggleBlockBypass(blockId);
    };
    _ui->signalChain.onSlotsSwapped = [this](int fromSlot, int toSlot) {
        _audioProcessor.swapChainSlots(fromSlot, toSlot);
    };
    _ui->signalChain.onBlockPickerRequested = [this](int slot) {
        openBlockPicker(slot);
    };
    _ui->signalChain.onClearAllBlocks = [this]() {
        _audioProcessor.clearAllChainBlocks();
        closeBlockPicker();
        refreshChainView();
    };
    _ui->signalChain.onBlockDraggedDown = [this](int movableIndex) {
        auto layout = _audioProcessor.getChainLayout();
        const auto slot = SignalChain::chainSlotForMovableIndex(movableIndex);
        const auto stage = layout.atSlot(slot);
        if (stage == SignalChain::Stage::Empty) {
            return;
        }
        auto graph = _audioProcessor.getForkGraph();
        const auto row = SignalChain::forkRowForMovable(movableIndex);
        const auto column = SignalChain::forkColumnForMovable(movableIndex);
        const auto preview = SignalChain::previewDrop(layout, graph, row, column, true);
        if (preview.kind == SignalChain::DropKind::Forbidden) {
            _audioProcessor.logAction(Log::LogLevel::Warning, Log::LogCategory::Ui, "Block move rejected: invalid route.");
            return;
        }
        if (preview.kind == SignalChain::DropKind::NewFork) {
            int createdId = 0;
            if (!SignalChain::createBifurcation(graph, row, preview.splitGap, preview.mergeGap, &createdId)) {
                return;
            }
            layout.clear(slot);
            if (auto* fork = SignalChain::findForkAt(graph, row, column)) {
                fork->laneB[0] = stage;
            }
            _audioProcessor.setChainLayout(layout);
            _audioProcessor.setForkGraph(graph);
            _audioProcessor.logBlockMove(stage, {false, row, column}, preview.target, false);
            refreshChainView();
            return;
        }
        SignalChain::BlockRef from;
        from.row = row;
        from.column = column;
        if (!SignalChain::moveBlock(layout, graph, from, preview.target)) {
            _audioProcessor.logAction(Log::LogLevel::Warning, Log::LogCategory::Ui, "Block move rejected.");
            return;
        }
        _audioProcessor.setChainLayout(layout);
        _audioProcessor.setForkGraph(graph);
        _audioProcessor.logBlockMove(stage, from, preview.target, preview.swap);
        refreshChainView();
    };
    _ui->signalChain.onPathBReturned = [this](int pathBIndex, int chainSlot) {
        auto graph = _audioProcessor.getForkGraph();
        SignalChain::sortForks(graph);
        auto layout = _audioProcessor.getChainLayout();
        if (graph.forks.empty() || !SignalChain::isMovableSlot(chainSlot)) {
            return;
        }
        int remaining = pathBIndex;
        const SignalChain::Bifurcation* owner = nullptr;
        for (const auto& fork : graph.forks) {
            if (remaining < fork.columnCount()) {
                owner = &fork;
                break;
            }
            remaining -= fork.columnCount();
        }
        if (owner == nullptr) {
            return;
        }
        SignalChain::BlockRef from;
        from.laneB = true;
        from.row = owner->row;
        from.column = owner->splitGap + remaining;
        from.forkId = owner->id;
        SignalChain::BlockRef to;
        const auto movable = SignalChain::movableIndexForSlot(chainSlot);
        to.row = SignalChain::forkRowForMovable(movable);
        to.column = SignalChain::forkColumnForMovable(movable);
        const auto stage = SignalChain::stageAt(layout, graph, from);
        const auto swapped = layout.atSlot(chainSlot) != SignalChain::Stage::Empty;
        if (!SignalChain::moveBlock(layout, graph, from, to)) {
            return;
        }
        _audioProcessor.setChainLayout(layout);
        _audioProcessor.setForkGraph(graph);
        _audioProcessor.logBlockMove(stage, from, to, swapped);
        refreshChainView();
    };
    _ui->signalChain.onRouteDrop = [this](SignalChain::BlockRef from, const SignalChain::DropPreview& preview) {
        auto layout = _audioProcessor.getChainLayout();
        auto graph = _audioProcessor.getForkGraph();
        const auto stage = SignalChain::stageAt(layout, graph, from);
        if (preview.kind == SignalChain::DropKind::NewFork) {
            int createdId = 0;
            if (!SignalChain::createBifurcation(graph, preview.target.row, preview.splitGap, preview.mergeGap, &createdId)) {
                return;
            }
            SignalChain::writeStage(layout, graph, from, SignalChain::Stage::Empty);
            if (auto* fork = SignalChain::findForkAt(graph, preview.target.row, preview.target.column)) {
                fork->laneB[0] = stage;
            }
        } else if (preview.kind == SignalChain::DropKind::Slot) {
            if (!SignalChain::moveBlock(layout, graph, from, preview.target)) {
                return;
            }
        } else {
            return;
        }
        _audioProcessor.setChainLayout(layout);
        _audioProcessor.setForkGraph(graph);
        _audioProcessor.logBlockMove(stage, from, preview.target, preview.swap);
        refreshChainView();
    };
    _ui->signalChain.onEditRouteMix = [this](int forkId) { showRouteMix(forkId); };
    _ui->routeMixPanel.onBypassChanged = [this](int forkId, bool bypassed) {
        const auto graph = _audioProcessor.getForkGraph();
        for (const auto slot : pathBSlotsForFork(graph, forkId)) {
            _audioProcessor.setChainSlotBypassed(slot, bypassed);
        }
        updateChainStatus();
        refreshRouteMixPanel();
    };
    _ui->routeMixPanel.onClearBlock = [this](int forkId) {
        auto graph = _audioProcessor.getForkGraph();
        if (SignalChain::removeFork(graph, forkId)) {
            _audioProcessor.setForkGraph(graph);
            _audioProcessor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Parallel route removed.");
        }
        refreshChainView();
        showEditPanel(_ui->signalChain.getSelectedBlock());
    };
    _ui->routeMixPanel.onClearAll = [this]() {
        _audioProcessor.clearAllChainBlocks();
        refreshChainView();
        showEditPanel(_ui->signalChain.getSelectedBlock());
    };
    _ui->signalChain.onForkEdgeMoved = [this](int forkId, bool isSplit, int gap) {
        auto graph = _audioProcessor.getForkGraph();
        const auto moved = isSplit ? SignalChain::moveSplit(graph, forkId, gap) : SignalChain::moveMerge(graph, forkId, gap);
        if (moved)
            _audioProcessor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui,
                                      juce::String(isSplit ? "Split" : "Merge") + " moved to gap " + juce::String(gap));
        else
            _audioProcessor.logAction(Log::LogLevel::Warning, Log::LogCategory::Ui, "Route boundary move rejected.");
        _audioProcessor.setForkGraph(graph);
        refreshChainView();
    };
    _ui->blockPicker.onBlockChosen = [this](int slot, SignalChain::Stage stage) {
        placeChosenBlock(slot, stage);
    };
    _ui->blockPicker.onBlockRemoved = [this](int slot) {
        _audioProcessor.clearChainSlot(slot);
        refreshChainView();
    };
    _ui->blockPicker.onClearAll = [this]() {
        _audioProcessor.clearAllChainBlocks();
        refreshChainView();
    };
    _ui->blockPicker.onBypassChanged = [this](int slot, bool bypassed) {
        _audioProcessor.setChainSlotBypassed(slot, bypassed);
        updateChainStatus();
    };
    _ui->signalChain.setLayout(_audioProcessor.getChainLayout());

    _ui->exportModule.onExportClicked = [this](const juce::NamedValueSet& values, const juce::File& destinationFile) {
        exportProfil(values, destinationFile);
    };
    _ui->exportModule.onCreateProfileClicked = [this](const juce::NamedValueSet& values) {
        createProfil(values);
    };
    _ui->exportModule.onCancelClicked = [this]() {
        showStudio();
    };

    _ui->settingsView.onCheckForUpdates = [this]() {
        checkForAppUpdate(true);
    };
    _ui->settingsView.onLanguageChanged = [this]() {
        // Ne pas détruire le menu pendant son propre rappel.
        juce::MessageManager::callAsync([safeThis = juce::Component::SafePointer<ProfilerAudioProcessorEditor>(this)]() {
            if (safeThis != nullptr) {
                safeThis->rebuildViews();
            }
        });
    };
}

void ProfilerAudioProcessorEditor::rebuildViews() {
    if (_updateInProgress || _ui->settingsView.isBusy() || _ui->libraryView.isBusy()) {
        showStatus(tr("The language will be fully applied the next time Spectra is opened."), true);
        return;
    }

    const auto overlay = _overlayMode;
    const auto selectedSlot = _ui->signalChain.getSelectedChainSlot();
    _ui = std::make_unique<Views>(_audioProcessor, false);
    buildViews();
    _ui->signalChain.setForks(_audioProcessor.getForkGraph());
    _ui->signalChain.selectSlot(selectedSlot);
    showEditPanel(_ui->signalChain.getSelectedBlock());
    updateChainStatus();
    if (overlay == OverlayMode::None) {
        showStudio();
    } else {
        showOverlay(overlay);
    }
    translateHostChrome();
}

// La fenêtre autonome de JUCE écrit son bandeau en dur, hors de l'éditeur.
void ProfilerAudioProcessorEditor::translateHostChrome() {
    if (_audioProcessor.wrapperType != juce::AudioProcessor::wrapperType_Standalone) {
        return;
    }
    const std::function<void(juce::Component&)> visit = [this, &visit](juce::Component& component) {
        for (auto* child : component.getChildren()) {
            if (child == this) {
                continue;
            }
            for (const auto* english : {"Audio input is muted to avoid feedback loop", "Settings..."}) {
                const auto translated = tr(english);
                const juce::String original(english);
                const auto french = juce::String::fromUTF8(Localisation::frenchText(english));
                if (auto* label = dynamic_cast<juce::Label*>(child)) {
                    if (label->getText() == original || label->getText() == french) {
                        label->setText(translated, juce::dontSendNotification);
                    }
                } else if (auto* button = dynamic_cast<juce::Button*>(child)) {
                    if (button->getButtonText() == original || button->getButtonText() == french) {
                        button->setButtonText(translated);
                    }
                }
            }
            visit(*child);
        }
    };
    visit(*getTopLevelComponent());
}

ProfilerAudioProcessorEditor::~ProfilerAudioProcessorEditor() {
    if (_updateAlive != nullptr) {
        _updateAlive->store(false);
    }
    stopTimer();
    if (auto* window = findParentComponentOfClass<juce::DocumentWindow>()) {
        window->setLookAndFeel(nullptr);
    }
    _audioProcessor.getProfileManager().removeChangeListener(this);
    _audioProcessor.getStageBroadcaster().removeChangeListener(this);
    _audioProcessor._apvts.removeParameterListener("isEqEnabled", this);
    _audioProcessor._apvts.removeParameterListener("isGateEnabled", this);
    _audioProcessor._apvts.removeParameterListener("isAmpEnabled", this);
    _audioProcessor._apvts.removeParameterListener("isCabEnabled", this);
    _audioProcessor._apvts.removeParameterListener("isPedalEnabled", this);
    _audioProcessor._apvts.removeParameterListener("noise", this);
    _audioProcessor._apvts.state.removeListener(this);
    setLookAndFeel(nullptr);
}

void ProfilerAudioProcessorEditor::paint(juce::Graphics& g) {
    g.fillAll(juce::Colours::black);
}

bool ProfilerAudioProcessorEditor::keyPressed(const juce::KeyPress& key) {
    if (_ui->blockPicker.isOpen() && key == juce::KeyPress::escapeKey) {
        closeBlockPicker();
        return true;
    }

    if (_overlayMode != OverlayMode::None) {
        return false;
    }

    if (auto* focused = juce::Component::getCurrentlyFocusedComponent()) {
        if (dynamic_cast<juce::TextEditor*>(focused) != nullptr || dynamic_cast<juce::ComboBox*>(focused) != nullptr) {
            return false;
        }
    }

    return _ui->signalChain.keyPressed(key);
}

void ProfilerAudioProcessorEditor::parentHierarchyChanged() {
    applyHostWindowChrome();
}

void ProfilerAudioProcessorEditor::visibilityChanged() {
    if (isVisible()) {
        applyHostWindowChrome();
    }
}

void ProfilerAudioProcessorEditor::broughtToFront() {
    applyHostWindowChrome();
}

void ProfilerAudioProcessorEditor::mouseDown(const juce::MouseEvent& event) {
    applyHostWindowChrome();
    AudioProcessorEditor::mouseDown(event);
}

void ProfilerAudioProcessorEditor::applyHostWindowChrome() {
    applyStandaloneWindowChrome();

#if JUCE_WINDOWS
    if (_audioProcessor.wrapperType != juce::AudioProcessor::wrapperType_Standalone) {
        if (auto* peer = getPeer()) {
            restyleWindowsHostFrame(static_cast<HWND>(peer->getNativeHandle()), getWidth(), getHeight());
        }
    }
#else
    juce::ignoreUnused(juce::Desktop::getInstance().getDisplays());
#endif
}

void ProfilerAudioProcessorEditor::applyStandaloneWindowChrome() {
    auto* window = findParentComponentOfClass<juce::DocumentWindow>();
    if (window == nullptr) {
        return;
    }

    window->setLookAndFeel(&_customLookAndFeel);
    if (window->isUsingNativeTitleBar()) {
        window->setUsingNativeTitleBar(false);
    }
    window->setBackgroundColour(juce::Colours::black);
    window->setColour(juce::ResizableWindow::backgroundColourId, juce::Colours::black);
    window->setColour(juce::DocumentWindow::backgroundColourId, juce::Colours::black);
    window->setTitleBarHeight(32);
    const auto buttons = _audioProcessor.wrapperType == juce::AudioProcessor::wrapperType_Standalone
                             ? juce::DocumentWindow::minimiseButton | juce::DocumentWindow::maximiseButton | juce::DocumentWindow::closeButton
                             : juce::DocumentWindow::minimiseButton | juce::DocumentWindow::closeButton;
    window->setTitleBarButtonsRequired(buttons, false);
    window->repaint();
    translateHostChrome();
    applyWindowIcon();

    if (_audioProcessor.wrapperType == juce::AudioProcessor::wrapperType_Standalone) {
        requestStandaloneFullscreen();
    }
}

void ProfilerAudioProcessorEditor::applyWindowIcon() {
    if (_windowIconApplied || _audioProcessor.wrapperType != juce::AudioProcessor::wrapperType_Standalone) {
        return;
    }

    auto* window = findParentComponentOfClass<juce::DocumentWindow>();
    if (window == nullptr) {
        return;
    }

    const auto icon = juce::ImageFileFormat::loadFrom(BinaryData::SpectraIcon_png, BinaryData::SpectraIcon_pngSize);
    if (!icon.isValid()) {
        return;
    }

    window->setIcon(icon);
    _windowIconApplied = true;
}

void ProfilerAudioProcessorEditor::requestStandaloneFullscreen() {
    if (_standaloneFullscreenRequested) {
        return;
    }

    _standaloneFullscreenRequested = true;
    juce::MessageManager::callAsync([safeThis = juce::Component::SafePointer<ProfilerAudioProcessorEditor>(this)]() {
        if (safeThis != nullptr) {
            safeThis->openStandaloneFullscreen();
        }
    });
}

void ProfilerAudioProcessorEditor::openStandaloneFullscreen() {
    auto* window = findParentComponentOfClass<juce::DocumentWindow>();
    if (window == nullptr || window->getPeer() == nullptr || !window->isShowing()) {
        _standaloneFullscreenRequested = false;
        return;
    }

    const auto maxSize = standaloneMaxSize();
    setResizeLimits(editorWidth, editorHeight, maxSize.x, maxSize.y);
    window->setResizable(true, false);
    window->setFullScreen(true);
}

void ProfilerAudioProcessorEditor::resized() {
    // setSize() est appelé avant la construction des écrans.
    if (_ui == nullptr) {
        return;
    }

    _ui->content.setTransform({});
    _ui->content.setBounds(getLocalBounds());

    auto area = _ui->content.getLocalBounds();
    _ui->topBar.setBounds(area.removeFromTop(75));

    if (_overlayMode == OverlayMode::None) {
        // La grille des sons respire sur un grand écran sans manger la chaîne sur un petit.
        const auto editHeight = juce::jlimit(248, 340, area.getHeight() - 300);
        _ui->editHost.setBounds(area.removeFromBottom(juce::jmin(editHeight, juce::jmax(0, area.getHeight() - 160))));
        _ui->signalChain.setBounds(area);

        auto panelBounds = _ui->editHost.getLocalBounds();
        _ui->inputGatePanel.setBounds(panelBounds);
        _ui->ampPanel.setBounds(panelBounds);
        _ui->cabinetPanel.setBounds(panelBounds);
        _ui->eqPanel.setBounds(panelBounds);
        _ui->pedalPanel.setBounds(panelBounds);
        _ui->masterPanel.setBounds(panelBounds);
        _ui->fxPanel.setBounds(panelBounds);
        _ui->routeMixPanel.setBounds(panelBounds);
        _ui->blockPicker.setBounds(panelBounds);
        _ui->closeOverlayButton.setBounds({});
    } else {
        area = area.reduced(12, 8);
        auto header = area.removeFromTop(36);
        _ui->closeOverlayButton.setBounds(header.removeFromRight(88));
        area.removeFromTop(8);

        _ui->settingsHost.setBounds(area);
        _ui->libraryView.setBounds(area);
        _ui->stageView.setBounds(area);
        _ui->exportViewport.setBounds(area);

        _ui->settingsView.setBounds(_ui->settingsHost.getLocalBounds().reduced(12));

        const auto exportHeight = juce::jmax(area.getHeight(), _ui->exportModule.getRequiredHeight(area.getWidth()));
        _ui->exportModule.setBounds(0, 0, area.getWidth(), exportHeight);
    }

    const auto bannerWidth = juce::jmin(_ui->notificationBanner.getIdealWidth(), juce::jmax(220, _ui->content.getWidth() - 50));
    _ui->notificationBanner.setBounds(_ui->content.getLocalBounds()
                                          .withSizeKeepingCentre(bannerWidth, _ui->notificationBanner.getIdealHeight())
                                          .withRightX(_ui->content.getWidth() - 22)
                                          .withY(18));
    _ui->updateOffer.setBounds(getLocalBounds());
}

void ProfilerAudioProcessorEditor::showStudio() {
    closeBlockPicker();
    _overlayMode = OverlayMode::None;
    _ui->signalChain.setVisible(true);
    _ui->editHost.setVisible(true);
    _ui->settingsHost.setVisible(false);
    _ui->libraryView.setVisible(false);
    _ui->stageView.setVisible(false);
    _ui->exportViewport.setVisible(false);
    _ui->closeOverlayButton.setVisible(false);
    grabKeyboardFocus();
    resized();
    repaint();
}

void ProfilerAudioProcessorEditor::showOverlay(OverlayMode mode) {
    if (mode == OverlayMode::None) {
        showStudio();
        return;
    }

    if (mode == OverlayMode::Export) {
        const auto exportName = getDefaultExportName();
        auto values = _audioProcessor.getProfileManager().getCurrentProfileValues(exportName);
        values.set("irPath", _audioProcessor.isIRLoaded()
                                 ? _audioProcessor.getCurrentIRFile().getFullPathName()
                                 : juce::String{});
        values.set("ampPath", _audioProcessor.isAmpFileLoaded()
                                  ? _audioProcessor.getCurrentAmpFile().getFullPathName()
                                  : juce::String{});
        _ui->exportModule.setExportValues(values, getDefaultExportFile(exportName));
        _ui->exportViewport.setViewPosition(0, 0);
    }

    _overlayMode = mode;
    closeBlockPicker();
    _ui->signalChain.setVisible(false);
    _ui->editHost.setVisible(false);
    _ui->settingsHost.setVisible(mode == OverlayMode::Settings);
    _ui->libraryView.setVisible(mode == OverlayMode::Library);
    _ui->stageView.setVisible(mode == OverlayMode::Live);
    _ui->exportViewport.setVisible(mode == OverlayMode::Export);
    _ui->closeOverlayButton.setVisible(true);
    resized();
    repaint();
}

void ProfilerAudioProcessorEditor::refreshChainView() {
    _ui->signalChain.setLayout(_audioProcessor.getChainLayout());
    _ui->signalChain.setForks(_audioProcessor.getForkGraph());
    updateChainStatus();
}

void ProfilerAudioProcessorEditor::refreshAfterPresetApplied() {
    refreshChainView();
    _ui->ampPanel.refreshAssets();
    _ui->cabinetPanel.refreshAssets();
    _ui->eqPanel.refreshBypassState();
    _ui->inputGatePanel.refreshBypassState();
    _ui->pedalPanel.refreshBypassState();
    updateChainStatus();
}

void ProfilerAudioProcessorEditor::refreshRouteMixPanel() {
    if (!_ui->routeMixPanel.isVisible()) {
        return;
    }
    const auto forkId = _ui->routeMixPanel.getForkId();
    const auto graph = _audioProcessor.getForkGraph();
    const auto forkExists = std::any_of(graph.forks.begin(), graph.forks.end(), [forkId](const auto& fork) {
        return fork.id == forkId;
    });
    if (!forkExists) {
        showEditPanel(_ui->signalChain.getSelectedBlock());
        return;
    }
    const auto slots = pathBSlotsForFork(graph, forkId);
    const auto bypassed = !slots.empty() && std::all_of(slots.begin(), slots.end(), [this](int slot) {
        return _audioProcessor.isChainSlotBypassed(slot);
    });
    _ui->routeMixPanel.setFork(forkId, !slots.empty(), bypassed);
}

void ProfilerAudioProcessorEditor::showRouteMix(int forkId) {
    _ui->routeMixPanel.setFork(forkId, false, false);
    _ui->inputGatePanel.setVisible(false);
    _ui->ampPanel.setVisible(false);
    _ui->cabinetPanel.setVisible(false);
    _ui->eqPanel.setVisible(false);
    _ui->pedalPanel.setVisible(false);
    _ui->masterPanel.setVisible(false);
    _ui->fxPanel.setVisible(false);
    _ui->routeMixPanel.setVisible(true);
    _ui->routeMixPanel.toFront(false);
    closeBlockPicker();
    refreshRouteMixPanel();
}

void ProfilerAudioProcessorEditor::showEditPanel(SignalChainStrip::BlockId blockId) {
    _audioProcessor.setEditingChainSlot(_ui->signalChain.getSelectedChainSlot());
    _ui->routeMixPanel.setVisible(false);
    _ui->inputGatePanel.setVisible(blockId == SignalChainStrip::BlockId::InputGate);
    _ui->ampPanel.setVisible(blockId == SignalChainStrip::BlockId::AmpProfiler);
    _ui->cabinetPanel.setVisible(blockId == SignalChainStrip::BlockId::CabinetIr);
    _ui->eqPanel.setVisible(blockId == SignalChainStrip::BlockId::EqPostFx);
    _ui->pedalPanel.setVisible(blockId == SignalChainStrip::BlockId::PedalDrive);
    _ui->masterPanel.setVisible(blockId == SignalChainStrip::BlockId::MasterVolume);
    const bool fx = blockId == SignalChainStrip::BlockId::Fx;
    _ui->fxPanel.setVisible(fx);
    if (fx) {
        _ui->fxPanel.setStage(_ui->signalChain.selectedStage(), _ui->signalChain.getSelectedChainSlot());
    }
    if (blockId == SignalChainStrip::BlockId::AmpProfiler) {
        _ui->ampPanel.refreshAssets();
    } else if (blockId == SignalChainStrip::BlockId::CabinetIr) {
        _ui->cabinetPanel.refreshAssets();
    } else if (blockId == SignalChainStrip::BlockId::EqPostFx) {
        _ui->eqPanel.refreshBypassState();
    } else if (blockId == SignalChainStrip::BlockId::PedalDrive) {
        _ui->pedalPanel.refreshBypassState();
    }
}

void ProfilerAudioProcessorEditor::openBlockPicker(int slot) {
    if (_overlayMode != OverlayMode::None) {
        return;
    }

    _ui->blockPicker.open(slot, _audioProcessor.getChainLayout(), _audioProcessor.isChainSlotBypassed(slot));
}

void ProfilerAudioProcessorEditor::closeBlockPicker() {
    if (_ui->blockPicker.isVisible()) {
        _ui->blockPicker.setVisible(false);
    }
}

void ProfilerAudioProcessorEditor::placeChosenBlock(int slot, SignalChain::Stage stage) {
    _audioProcessor.placeChainStage(stage, slot);
    refreshChainView();
    _ui->signalChain.selectSlot(slot);
}

void ProfilerAudioProcessorEditor::updateChainStatus() {
    auto isEnabled = [this](const juce::String& parameterId, float fallback = 1.0f) {
        const auto* value = _audioProcessor._apvts.getRawParameterValue(parameterId);
        return (value != nullptr ? value->load() : fallback) > 0.5f;
    };
    const auto noise = _audioProcessor._apvts.getRawParameterValue("noise");
    const auto gateOn = isEnabled("isGateEnabled") && (noise == nullptr || noise->load() > 0.0f);

    _ui->signalChain.setBlockLed(SignalChainStrip::BlockId::InputGate, gateOn);
    _ui->signalChain.setBlockLed(SignalChainStrip::BlockId::MasterVolume, true);

    const auto layout = _audioProcessor.getChainLayout();
    for (int index = 0; index < SignalChain::movableSlotCount; ++index) {
        const auto slot = SignalChain::chainSlotForMovableIndex(index);
        const auto stage = layout.atSlot(slot);
        if (stage == SignalChain::Stage::Empty) {
            continue;
        }
        bool typeOn = true;
        switch (stage) {
            case SignalChain::Stage::Amp:
                typeOn = _audioProcessor.isAmpLoadedAt(slot) &&
                         _audioProcessor.isStageEnabledAt(slot, SignalChain::Stage::Amp);
                break;
            case SignalChain::Stage::Cab:
                typeOn = _audioProcessor.isIrLoadedAt(slot) &&
                         _audioProcessor.isStageEnabledAt(slot, SignalChain::Stage::Cab);
                break;
            case SignalChain::Stage::Eq:
                typeOn = _audioProcessor.isStageEnabledAt(slot, SignalChain::Stage::Eq);
                break;
            case SignalChain::Stage::Pedal:
                typeOn = _audioProcessor.isStageEnabledAt(slot, SignalChain::Stage::Pedal);
                break;
            default:
                break;
        }
        _ui->signalChain.setSlotLed(slot, typeOn && !_audioProcessor.isChainSlotBypassed(slot));
    }
    const auto forks = _audioProcessor.getForkGraph();
    int pathBVisual = 0;
    for (const auto& fork : forks.forks) {
        for (int lane = 0; lane < fork.columnCount() && pathBVisual < SignalChain::ParallelRoute::pathBCount; ++lane, ++pathBVisual) {
            const auto stage = fork.laneAt(lane);
            if (stage == SignalChain::Stage::Empty) {
                continue;
            }
            const auto slot = SignalChain::pathBSlotForIndex(pathBVisual);
            bool typeOn = true;
            switch (stage) {
                case SignalChain::Stage::Amp:
                    typeOn = _audioProcessor.isAmpLoadedAt(slot) &&
                             _audioProcessor.isStageEnabledAt(slot, SignalChain::Stage::Amp);
                    break;
                case SignalChain::Stage::Cab:
                    typeOn = _audioProcessor.isIrLoadedAt(slot) &&
                             _audioProcessor.isStageEnabledAt(slot, SignalChain::Stage::Cab);
                    break;
                case SignalChain::Stage::Eq:
                    typeOn = _audioProcessor.isStageEnabledAt(slot, SignalChain::Stage::Eq);
                    break;
                case SignalChain::Stage::Pedal:
                    typeOn = _audioProcessor.isStageEnabledAt(slot, SignalChain::Stage::Pedal);
                    break;
                default:
                    break;
            }
            _ui->signalChain.setSlotLed(slot, typeOn && !_audioProcessor.isChainSlotBypassed(slot));
        }
    }
    _ui->fxPanel.refreshBypass();
}

void ProfilerAudioProcessorEditor::toggleBlockBypass(SignalChainStrip::BlockId blockId) {
    auto toggle = [this](const juce::String& parameterId) {
        auto* parameter = _audioProcessor._apvts.getParameter(parameterId);
        if (parameter == nullptr) {
            return;
        }

        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->getValue() < 0.5f ? 1.0f : 0.0f);
        parameter->endChangeGesture();
    };

    switch (blockId) {
        case SignalChainStrip::BlockId::InputGate:
            toggle("isGateEnabled");
            _ui->inputGatePanel.refreshBypassState();
            break;
        case SignalChainStrip::BlockId::AmpProfiler:
        case SignalChainStrip::BlockId::CabinetIr:
        case SignalChainStrip::BlockId::EqPostFx:
        case SignalChainStrip::BlockId::PedalDrive:
        case SignalChainStrip::BlockId::Fx:
            _audioProcessor.toggleChainSlotBypass(_ui->signalChain.getSelectedChainSlot());
            _ui->fxPanel.refreshBypass();
            break;
        case SignalChainStrip::BlockId::MasterVolume:
            break;
    }

    updateChainStatus();
}

void ProfilerAudioProcessorEditor::showStatus(const juce::String& message, bool success) {
    _ui->notificationBanner.onDismissed = nullptr;
    _ui->notificationBanner.clearAction();
    _ui->notificationBanner.showMessage(message,
                                        success ? NotificationBanner::Type::Success : NotificationBanner::Type::Error,
                                        5000);
    resized();
}

void ProfilerAudioProcessorEditor::checkForAppUpdate(bool userRequested) {
    if (_updateInProgress) {
        if (userRequested) {
            showStatus(tr("An update is already in progress."), true);
        }
        return;
    }
    if (!userRequested && !AppUpdate::isInstalledRelease()) {
        return;
    }
    if (userRequested)
        _audioProcessor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Checking for updates.");
    if (_updateAlive == nullptr) {
        _updateAlive = std::make_shared<std::atomic<bool>>(true);
    }
    const auto live = _updateAlive;
    std::thread([safeThis = juce::Component::SafePointer<ProfilerAudioProcessorEditor>(this), live, userRequested]() {
        const auto offer = AppUpdate::checkLatest();
        if (!live->load()) {
            return;
        }
        juce::MessageManager::callAsync([safeThis, live, offer, userRequested]() {
            if (!live->load() || safeThis == nullptr) {
                return;
            }
            safeThis->presentAppUpdate(offer, userRequested);
        });
    }).detach();
}

void ProfilerAudioProcessorEditor::presentAppUpdate(const AppUpdate::Offer& offer, bool userRequested) {
    if (!offer.available) {
        if (userRequested) {
            const bool current = offer.message == tr("Spectra is up to date.");
            _audioProcessor.logAction(current ? Log::LogLevel::Info : Log::LogLevel::Warning, Log::LogCategory::Io,
                                      current ? "Spectra is up to date." : "Update check failed.");
            showStatus(offer.message, offer.message == tr("Spectra is up to date."));
        }
        return;
    }
    if (!userRequested && AppUpdate::skippedTag() == offer.latestTag) {
        return;
    }

    _ui->updateOffer.onInstall = [this, offer]() {
        if (_updateInProgress) {
            return;
        }
        _ui->updateOffer.dismiss();
        applyAppUpdate(offer);
    };
    _ui->updateOffer.onLater = [this, offer]() {
        _audioProcessor.logAction(Log::LogLevel::Info, Log::LogCategory::Ui, "Update postponed.");
        AppUpdate::rememberSkippedTag(offer.latestTag);
        _ui->updateOffer.dismiss();
    };
    resized();
    _ui->updateOffer.showOffer(offer.latestTag, offer.changes);
    _audioProcessor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Update available.");
}

void ProfilerAudioProcessorEditor::applyAppUpdate(const AppUpdate::Offer& offer) {
    if (_updateInProgress) {
        return;
    }
    _updateInProgress = true;

    _ui->notificationBanner.onDismissed = nullptr;
    _ui->notificationBanner.clearAction();
    _ui->notificationBanner.showMessage(tr("Downloading Spectra..."), NotificationBanner::Type::Info, 0);
    _audioProcessor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Downloading update installer.");
    resized();

    const auto standalone = _audioProcessor.wrapperType == juce::AudioProcessor::wrapperType_Standalone;
    const auto live = _updateAlive;
    std::thread([safeThis = juce::Component::SafePointer<ProfilerAudioProcessorEditor>(this), live, offer, standalone]() {
        const auto dest = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile(offer.installerName);
        juce::String error;
        int lastPercent = -1;
        const auto downloaded = AppUpdate::downloadInstaller(offer.installerUrl, dest, &error, [&](float fraction) {
            const auto percent = juce::roundToInt(juce::jlimit(0.0f, 1.0f, fraction) * 100.0f);
            if (percent < lastPercent + 5 && percent < 100) {
                return;
            }
            lastPercent = percent;
            juce::MessageManager::callAsync([safeThis, live, percent]() {
                if (!live->load() || safeThis == nullptr) {
                    return;
                }
                safeThis->_ui->notificationBanner.showMessage(tr("Downloading Spectra...") + " " + juce::String(percent) + "%",
                                                              NotificationBanner::Type::Info, 0);
            });
        });
        juce::MessageManager::callAsync([safeThis, live, dest, downloaded, error, standalone]() {
            if (!live->load() || safeThis == nullptr) {
                return;
            }
            if (!downloaded) {
                safeThis->_audioProcessor.logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Update download failed.");
                safeThis->_updateInProgress = false;
                safeThis->showStatus(error, false);
                return;
            }
            juce::String launchError;
            if (!AppUpdate::launchInstaller(dest, &launchError)) {
                safeThis->_audioProcessor.logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Installer launch failed.");
                safeThis->_updateInProgress = false;
                safeThis->showStatus(launchError, false);
                return;
            }
            safeThis->_audioProcessor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Update installer launched.");
            if (standalone) {
                juce::JUCEApplicationBase::quit();
                return;
            }
            safeThis->_updateInProgress = false;
            safeThis->showStatus(tr("Installer opened. Quit the DAW, then finish the installation."), true);
        });
    }).detach();
}

void ProfilerAudioProcessorEditor::exportProfil(const juce::NamedValueSet& values, const juce::File& destinationFile) {
    juce::String errorMessage;
    if (_audioProcessor.getProfileManager().exportProfile(values, destinationFile, &errorMessage)) {
        _audioProcessor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Profile exported.");
        showStudio();
        showStatus(tr("Profile exported successfully"), true);
    } else {
        _audioProcessor.logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Profile export failed.");
        showStatus(errorMessage, false);
    }
}

void ProfilerAudioProcessorEditor::createProfil(const juce::NamedValueSet& values) {
    juce::String errorMessage;
    if (_audioProcessor.getProfileManager().createProfile(values, &errorMessage)) {
        _audioProcessor.logAction(Log::LogLevel::Info, Log::LogCategory::Io, "Profile created.");
        showStudio();
        showStatus(tr("Profile created successfully"), true);
    } else {
        _audioProcessor.logAction(Log::LogLevel::Error, Log::LogCategory::Io, "Profile creation failed.");
        showStatus(errorMessage, false);
    }
}

juce::String ProfilerAudioProcessorEditor::getDefaultExportName() const {
    const auto& profileManager = _audioProcessor.getProfileManager();
    if (const auto* profile = profileManager.getProfile(profileManager.getCurrentProfileIndex())) {
        if (profile->name.trim().isNotEmpty()) {
            return profile->name;
        }
    }

    return "Exported Profile";
}

juce::File ProfilerAudioProcessorEditor::getDefaultExportFile(const juce::String& profileName) const {
    auto fileName = juce::File::createLegalFileName(profileName.trim());
    if (fileName.isEmpty()) {
        fileName = "Exported Profile";
    }

    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        .getChildFile(fileName + ProfileManager::profileFileExtension);
}

void ProfilerAudioProcessorEditor::changeListenerCallback(juce::ChangeBroadcaster* source) {
    if (source == &_audioProcessor.getStageBroadcaster()) {
        // A footswitch changed the scene or the preset: the chain and the panels follow.
        refreshAfterPresetApplied();
        return;
    }
    if (source == &_audioProcessor.getProfileManager()) {
        _ui->ampPanel.refreshAssets();
        _ui->cabinetPanel.refreshAssets();
        _ui->eqPanel.refreshBypassState();
        _ui->inputGatePanel.refreshBypassState();
        _ui->pedalPanel.refreshBypassState();
        updateChainStatus();
    }
}

void ProfilerAudioProcessorEditor::parameterChanged(const juce::String& parameterID, float /*newValue*/) {
    if (parameterID == "isEqEnabled" || parameterID == "isGateEnabled" || parameterID == "isAmpEnabled" || parameterID == "isCabEnabled" || parameterID == "isPedalEnabled" || parameterID == "noise") {
        auto refresh = [safeThis = juce::Component::SafePointer<ProfilerAudioProcessorEditor>(this)]() {
            if (safeThis == nullptr) {
                return;
            }

            safeThis->_ui->eqPanel.refreshBypassState();
            safeThis->_ui->inputGatePanel.refreshBypassState();
            safeThis->_ui->ampPanel.refreshAssets();
            safeThis->_ui->cabinetPanel.refreshAssets();
            safeThis->_ui->pedalPanel.refreshBypassState();
            safeThis->updateChainStatus();
        };

        if (juce::MessageManager::existsAndIsCurrentThread()) {
            refresh();
        } else {
            juce::MessageManager::callAsync(std::move(refresh));
        }
    }
}

void ProfilerAudioProcessorEditor::timerCallback() {
    FrameMarkNamed("Interface");
    ZoneScopedN("Interface update");
    _ui->settingsView.refreshLoggingSettings();
    _ui->signalChain.setIoMeterLevels(_audioProcessor.getRmsLevelInput(), _audioProcessor.getRmsLevelOutput());
    updateChainStatus();
    if (_hostChromePasses < kHostChromeRetryLimit) {
        applyHostWindowChrome();
        ++_hostChromePasses;
    }
}

void ProfilerAudioProcessorEditor::valueTreePropertyChanged(juce::ValueTree&,
                                                            const juce::Identifier& property) {
    const bool layoutChanged = property == juce::Identifier("chainLayout") || property == juce::Identifier("chainLayoutHigh");
    const bool routeChanged = property == juce::Identifier("routeHeader") || property == juce::Identifier("routePathB") ||
                              property == juce::Identifier("routeBypass");
    if (!layoutChanged && !routeChanged) {
        return;
    }

    if (layoutChanged) {
        _ui->signalChain.setLayout(_audioProcessor.getChainLayout());
    }
    if (routeChanged) {
        _ui->signalChain.setForks(_audioProcessor.getForkGraph());
        refreshRouteMixPanel();
    }
}

void ProfilerAudioProcessorEditor::valueTreeRedirected(juce::ValueTree&) {
    _ui->signalChain.setLayout(_audioProcessor.getChainLayout());
    _ui->signalChain.setForks(_audioProcessor.getForkGraph());
}
