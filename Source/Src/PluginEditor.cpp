#include "PluginEditor.h"

#include <algorithm>
#include <thread>
#include <vector>

#if JUCE_WINDOWS
#include <dwmapi.h>
#include <windows.h>
#endif

#include "BinaryData.h"
#include "Fx/FxCatalog.h"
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

ProfilerAudioProcessorEditor::ProfilerAudioProcessorEditor(ProfilerAudioProcessor& p)
    : AudioProcessorEditor(&p),
      _audioProcessor(p),
      _topBar(p),
      _inputGatePanel(p._apvts),
      _ampPanel(p),
      _cabinetPanel(p),
      _eqPanel(p._apvts),
      _pedalPanel(p),
      _masterPanel(p),
      _fxPanel(p),
      _routeMixPanel(p._apvts),
      _libraryView(p),
      _settingsView(p) {
    SettingsView::applySavedBackgroundColour();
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

    addAndMakeVisible(_content);
    _content.addAndMakeVisible(_topBar);
    _content.addAndMakeVisible(_signalChain);
    _content.addAndMakeVisible(_editHost);
    _editHost.setInterceptsMouseClicks(false, true);
    _editHost.addAndMakeVisible(_inputGatePanel);
    _editHost.addAndMakeVisible(_ampPanel);
    _editHost.addAndMakeVisible(_cabinetPanel);
    _editHost.addAndMakeVisible(_eqPanel);
    _editHost.addAndMakeVisible(_pedalPanel);
    _editHost.addAndMakeVisible(_masterPanel);
    _editHost.addAndMakeVisible(_fxPanel);
    _editHost.addChildComponent(_routeMixPanel);
    _editHost.addChildComponent(_blockPicker);

    _settingsHost.addAndMakeVisible(_settingsView);
    _content.addChildComponent(_settingsHost);
    _content.addChildComponent(_libraryView);

    _exportViewport.getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, ProfilerStyle::Colors::accent);
    _exportViewport.setViewedComponent(&_exportModule, false);
    _exportViewport.setScrollBarsShown(true, false);
    _content.addChildComponent(_exportViewport);
    _content.addChildComponent(_closeOverlayButton);
    _content.addChildComponent(_notificationBanner);
    addChildComponent(_updateOffer);

    _topBar.onSettingsClicked = [this]() {
        showOverlay(_overlayMode == OverlayMode::Settings ? OverlayMode::None : OverlayMode::Settings);
    };
    _topBar.onLibraryClicked = [this]() {
        showOverlay(_overlayMode == OverlayMode::Library ? OverlayMode::None : OverlayMode::Library);
    };
    _topBar.onLogoClicked = [this]() {
        showStudio();
    };
    _topBar.onStatus = [this](const juce::String& message, bool success) { showStatus(message, success); };
    _topBar.onPresetApplied = [this]() {
        refreshAfterPresetApplied();
    };
    _libraryView.onPresetLoaded = [this](const juce::String& warning) {
        refreshAfterPresetApplied();
        showStudio();
        if (warning.isNotEmpty()) {
            showStatus(warning, false);
        }
    };
    _ampPanel.onProfileUnavailable = [this](const juce::String& id) {
        showOverlay(OverlayMode::Library);
        _libraryView.downloadAccountProfile(id);
    };
    _cabinetPanel.onProfileUnavailable = [this](const juce::String& id) {
        showOverlay(OverlayMode::Library);
        _libraryView.downloadAccountProfile(id);
    };
    _closeOverlayButton.onClick = [this]() {
        showStudio();
    };
    _ampPanel.onStatusMessage = [this](const juce::String& message, bool success) {
        showStatus(message, success);
    };
    _ampPanel.onAssetsChanged = [this]() {
        updateChainStatus();
    };
    _cabinetPanel.onStatusMessage = [this](const juce::String& message, bool success) {
        showStatus(message, success);
    };
    _cabinetPanel.onAssetsChanged = [this]() {
        updateChainStatus();
    };
    _pedalPanel.onProfileUnavailable = [this](const juce::String& id) {
        showOverlay(OverlayMode::Library);
        _libraryView.downloadAccountProfile(id);
    };
    const auto downloadFor = [this](auto& panel) {
        return [this, &panel](std::vector<juce::String> ids, const juce::String& thenLoad) {
            panel.setDownloading(true);
            showStatus("Downloading...", true);
            juce::Component::SafePointer<ProfilerAudioProcessorEditor> safe(this);
            _libraryView.downloadSounds(std::move(ids), [safe, &panel, thenLoad](bool success, const juce::String& message) {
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
    _ampPanel.onDownloadRequested = downloadFor(_ampPanel);
    _cabinetPanel.onDownloadRequested = downloadFor(_cabinetPanel);
    _pedalPanel.onDownloadRequested = downloadFor(_pedalPanel);
    _pedalPanel.onStatusMessage = [this](const juce::String& message, bool success) {
        showStatus(message, success);
    };
    _pedalPanel.onAssetsChanged = [this]() {
        updateChainStatus();
    };

    _signalChain.onBlockSelected = [this](SignalChainStrip::BlockId blockId) {
        closeBlockPicker();
        showEditPanel(blockId);
    };
    _signalChain.onBlockBypassToggled = [this](SignalChainStrip::BlockId blockId) {
        toggleBlockBypass(blockId);
    };
    _signalChain.onSlotsSwapped = [this](int fromSlot, int toSlot) {
        _audioProcessor.swapChainSlots(fromSlot, toSlot);
    };
    _signalChain.onBlockPickerRequested = [this](int slot) {
        openBlockPicker(slot);
    };
    _signalChain.onClearAllBlocks = [this]() {
        _audioProcessor.clearAllChainBlocks();
        closeBlockPicker();
        refreshChainView();
    };
    _signalChain.onBlockDraggedDown = [this](int movableIndex) {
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
            refreshChainView();
            return;
        }
        SignalChain::BlockRef from;
        from.row = row;
        from.column = column;
        if (!SignalChain::moveBlock(layout, graph, from, preview.target)) {
            return;
        }
        _audioProcessor.setChainLayout(layout);
        _audioProcessor.setForkGraph(graph);
        refreshChainView();
    };
    _signalChain.onPathBReturned = [this](int pathBIndex, int chainSlot) {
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
        if (!SignalChain::moveBlock(layout, graph, from, to)) {
            return;
        }
        _audioProcessor.setChainLayout(layout);
        _audioProcessor.setForkGraph(graph);
        refreshChainView();
    };
    _signalChain.onRouteDrop = [this](SignalChain::BlockRef from, const SignalChain::DropPreview& preview) {
        auto layout = _audioProcessor.getChainLayout();
        auto graph = _audioProcessor.getForkGraph();
        if (preview.kind == SignalChain::DropKind::NewFork) {
            int createdId = 0;
            if (!SignalChain::createBifurcation(graph, preview.target.row, preview.splitGap, preview.mergeGap, &createdId)) {
                return;
            }
            const auto stage = SignalChain::stageAt(layout, graph, from);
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
        refreshChainView();
    };
    _signalChain.onEditRouteMix = [this](int forkId) { showRouteMix(forkId); };
    _routeMixPanel.onBypassChanged = [this](int forkId, bool bypassed) {
        const auto graph = _audioProcessor.getForkGraph();
        for (const auto slot : pathBSlotsForFork(graph, forkId)) {
            _audioProcessor.setChainSlotBypassed(slot, bypassed);
        }
        updateChainStatus();
        refreshRouteMixPanel();
    };
    _routeMixPanel.onClearBlock = [this](int forkId) {
        auto graph = _audioProcessor.getForkGraph();
        if (SignalChain::removeFork(graph, forkId)) {
            _audioProcessor.setForkGraph(graph);
        }
        refreshChainView();
        showEditPanel(_signalChain.getSelectedBlock());
    };
    _routeMixPanel.onClearAll = [this]() {
        _audioProcessor.clearAllChainBlocks();
        refreshChainView();
        showEditPanel(_signalChain.getSelectedBlock());
    };
    _signalChain.onForkEdgeMoved = [this](int forkId, bool isSplit, int gap) {
        auto graph = _audioProcessor.getForkGraph();
        if (isSplit) {
            SignalChain::moveSplit(graph, forkId, gap);
        } else {
            SignalChain::moveMerge(graph, forkId, gap);
        }
        _audioProcessor.setForkGraph(graph);
        refreshChainView();
    };
    _blockPicker.onBlockChosen = [this](int slot, SignalChain::Stage stage) {
        placeChosenBlock(slot, stage);
    };
    _blockPicker.onBlockRemoved = [this](int slot) {
        _audioProcessor.clearChainSlot(slot);
        refreshChainView();
    };
    _blockPicker.onClearAll = [this]() {
        _audioProcessor.clearAllChainBlocks();
        refreshChainView();
    };
    _blockPicker.onBypassChanged = [this](int slot, bool bypassed) {
        _audioProcessor.setChainSlotBypassed(slot, bypassed);
        updateChainStatus();
    };
    _audioProcessor._apvts.state.addListener(this);
    _signalChain.setLayout(_audioProcessor.getChainLayout());

    _exportModule.onExportClicked = [this](const juce::NamedValueSet& values, const juce::File& destinationFile) {
        exportProfil(values, destinationFile);
    };
    _exportModule.onCreateProfileClicked = [this](const juce::NamedValueSet& values) {
        createProfil(values);
    };
    _exportModule.onCancelClicked = [this]() {
        showStudio();
    };

    _audioProcessor.getProfileManager().addChangeListener(this);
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

    _settingsView.onCheckForUpdates = [this]() {
        checkForAppUpdate(true);
    };
    checkForAppUpdate(false);

    if (_audioProcessor.wrapperType == juce::AudioProcessor::wrapperType_Standalone) {
        // A saved WASAPI exclusive setup would lock the output device away from every other application.
        juce::MessageManager::callAsync([]() { StandaloneAudio::moveOffExclusiveMode(); });
    }

    juce::MessageManager::callAsync([safeThis = juce::Component::SafePointer<ProfilerAudioProcessorEditor>(this)]() {
        if (safeThis != nullptr) {
            safeThis->grabKeyboardFocus();
        }
    });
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
    if (_blockPicker.isOpen() && key == juce::KeyPress::escapeKey) {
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

    return _signalChain.keyPressed(key);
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
    _content.setTransform({});
    _content.setBounds(getLocalBounds());

    auto area = _content.getLocalBounds();
    _topBar.setBounds(area.removeFromTop(75));

    if (_overlayMode == OverlayMode::None) {
        // La grille des sons respire sur un grand écran sans manger la chaîne sur un petit.
        const auto editHeight = juce::jlimit(248, 340, area.getHeight() - 300);
        _editHost.setBounds(area.removeFromBottom(juce::jmin(editHeight, juce::jmax(0, area.getHeight() - 160))));
        _signalChain.setBounds(area);

        auto panelBounds = _editHost.getLocalBounds();
        _inputGatePanel.setBounds(panelBounds);
        _ampPanel.setBounds(panelBounds);
        _cabinetPanel.setBounds(panelBounds);
        _eqPanel.setBounds(panelBounds);
        _pedalPanel.setBounds(panelBounds);
        _masterPanel.setBounds(panelBounds);
        _fxPanel.setBounds(panelBounds);
        _routeMixPanel.setBounds(panelBounds);
        _blockPicker.setBounds(panelBounds);
        _closeOverlayButton.setBounds({});
    } else {
        area = area.reduced(12, 8);
        auto header = area.removeFromTop(36);
        _closeOverlayButton.setBounds(header.removeFromRight(88));
        area.removeFromTop(8);

        _settingsHost.setBounds(area);
        _libraryView.setBounds(area);
        _exportViewport.setBounds(area);

        _settingsView.setBounds(_settingsHost.getLocalBounds().reduced(12));

        const auto exportHeight = juce::jmax(area.getHeight(), _exportModule.getRequiredHeight(area.getWidth()));
        _exportModule.setBounds(0, 0, area.getWidth(), exportHeight);
    }

    const auto bannerWidth = juce::jmin(_notificationBanner.getIdealWidth(), juce::jmax(220, _content.getWidth() - 50));
    _notificationBanner.setBounds(_content.getLocalBounds()
                                      .withSizeKeepingCentre(bannerWidth, _notificationBanner.getIdealHeight())
                                      .withRightX(_content.getWidth() - 22)
                                      .withY(18));
    _updateOffer.setBounds(getLocalBounds());
}

void ProfilerAudioProcessorEditor::showStudio() {
    closeBlockPicker();
    _overlayMode = OverlayMode::None;
    _signalChain.setVisible(true);
    _editHost.setVisible(true);
    _settingsHost.setVisible(false);
    _libraryView.setVisible(false);
    _exportViewport.setVisible(false);
    _closeOverlayButton.setVisible(false);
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
        _exportModule.setExportValues(values, getDefaultExportFile(exportName));
        _exportViewport.setViewPosition(0, 0);
    }

    _overlayMode = mode;
    closeBlockPicker();
    _signalChain.setVisible(false);
    _editHost.setVisible(false);
    _settingsHost.setVisible(mode == OverlayMode::Settings);
    _libraryView.setVisible(mode == OverlayMode::Library);
    _exportViewport.setVisible(mode == OverlayMode::Export);
    _closeOverlayButton.setVisible(true);
    resized();
    repaint();
}

void ProfilerAudioProcessorEditor::refreshChainView() {
    _signalChain.setLayout(_audioProcessor.getChainLayout());
    _signalChain.setForks(_audioProcessor.getForkGraph());
    updateChainStatus();
}

void ProfilerAudioProcessorEditor::refreshAfterPresetApplied() {
    refreshChainView();
    _ampPanel.refreshAssets();
    _cabinetPanel.refreshAssets();
    _eqPanel.refreshBypassState();
    _inputGatePanel.refreshBypassState();
    _pedalPanel.refreshBypassState();
    updateChainStatus();
}

void ProfilerAudioProcessorEditor::refreshRouteMixPanel() {
    if (!_routeMixPanel.isVisible()) {
        return;
    }
    const auto forkId = _routeMixPanel.getForkId();
    const auto graph = _audioProcessor.getForkGraph();
    const auto forkExists = std::any_of(graph.forks.begin(), graph.forks.end(), [forkId](const auto& fork) {
        return fork.id == forkId;
    });
    if (!forkExists) {
        showEditPanel(_signalChain.getSelectedBlock());
        return;
    }
    const auto slots = pathBSlotsForFork(graph, forkId);
    const auto bypassed = !slots.empty() && std::all_of(slots.begin(), slots.end(), [this](int slot) {
        return _audioProcessor.isChainSlotBypassed(slot);
    });
    _routeMixPanel.setFork(forkId, !slots.empty(), bypassed);
}

void ProfilerAudioProcessorEditor::showRouteMix(int forkId) {
    _routeMixPanel.setFork(forkId, false, false);
    _inputGatePanel.setVisible(false);
    _ampPanel.setVisible(false);
    _cabinetPanel.setVisible(false);
    _eqPanel.setVisible(false);
    _pedalPanel.setVisible(false);
    _masterPanel.setVisible(false);
    _fxPanel.setVisible(false);
    _routeMixPanel.setVisible(true);
    _routeMixPanel.toFront(false);
    closeBlockPicker();
    refreshRouteMixPanel();
}

void ProfilerAudioProcessorEditor::showEditPanel(SignalChainStrip::BlockId blockId) {
    _audioProcessor.setEditingChainSlot(_signalChain.getSelectedChainSlot());
    _routeMixPanel.setVisible(false);
    _inputGatePanel.setVisible(blockId == SignalChainStrip::BlockId::InputGate);
    _ampPanel.setVisible(blockId == SignalChainStrip::BlockId::AmpProfiler);
    _cabinetPanel.setVisible(blockId == SignalChainStrip::BlockId::CabinetIr);
    _eqPanel.setVisible(blockId == SignalChainStrip::BlockId::EqPostFx);
    _pedalPanel.setVisible(blockId == SignalChainStrip::BlockId::PedalDrive);
    _masterPanel.setVisible(blockId == SignalChainStrip::BlockId::MasterVolume);
    const bool fx = blockId == SignalChainStrip::BlockId::Fx;
    _fxPanel.setVisible(fx);
    if (fx) {
        _fxPanel.setStage(_signalChain.selectedStage(), _signalChain.getSelectedChainSlot());
    }
    if (blockId == SignalChainStrip::BlockId::AmpProfiler) {
        _ampPanel.refreshAssets();
    } else if (blockId == SignalChainStrip::BlockId::CabinetIr) {
        _cabinetPanel.refreshAssets();
    } else if (blockId == SignalChainStrip::BlockId::EqPostFx) {
        _eqPanel.refreshBypassState();
    } else if (blockId == SignalChainStrip::BlockId::PedalDrive) {
        _pedalPanel.refreshBypassState();
    }
}

void ProfilerAudioProcessorEditor::openBlockPicker(int slot) {
    if (_overlayMode != OverlayMode::None) {
        return;
    }

    _blockPicker.open(slot, _audioProcessor.getChainLayout(), _audioProcessor.isChainSlotBypassed(slot));
}

void ProfilerAudioProcessorEditor::closeBlockPicker() {
    if (_blockPicker.isVisible()) {
        _blockPicker.setVisible(false);
    }
}

void ProfilerAudioProcessorEditor::placeChosenBlock(int slot, SignalChain::Stage stage) {
    _audioProcessor.placeChainStage(stage, slot);
    refreshChainView();
    _signalChain.selectSlot(slot);
}

void ProfilerAudioProcessorEditor::updateChainStatus() {
    auto isEnabled = [this](const juce::String& parameterId, float fallback = 1.0f) {
        const auto* value = _audioProcessor._apvts.getRawParameterValue(parameterId);
        return (value != nullptr ? value->load() : fallback) > 0.5f;
    };
    const auto noise = _audioProcessor._apvts.getRawParameterValue("noise");
    const auto gateOn = isEnabled("isGateEnabled") && (noise == nullptr || noise->load() > 0.0f);

    _signalChain.setBlockLed(SignalChainStrip::BlockId::InputGate, gateOn);
    _signalChain.setBlockLed(SignalChainStrip::BlockId::MasterVolume, true);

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
        _signalChain.setSlotLed(slot, typeOn && !_audioProcessor.isChainSlotBypassed(slot));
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
            _signalChain.setSlotLed(slot, typeOn && !_audioProcessor.isChainSlotBypassed(slot));
        }
    }
    _fxPanel.refreshBypass();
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
            _inputGatePanel.refreshBypassState();
            break;
        case SignalChainStrip::BlockId::AmpProfiler:
        case SignalChainStrip::BlockId::CabinetIr:
        case SignalChainStrip::BlockId::EqPostFx:
        case SignalChainStrip::BlockId::PedalDrive:
        case SignalChainStrip::BlockId::Fx:
            _audioProcessor.toggleChainSlotBypass(_signalChain.getSelectedChainSlot());
            _fxPanel.refreshBypass();
            break;
        case SignalChainStrip::BlockId::MasterVolume:
            break;
    }

    updateChainStatus();
}

void ProfilerAudioProcessorEditor::showStatus(const juce::String& message, bool success) {
    _notificationBanner.onDismissed = nullptr;
    _notificationBanner.clearAction();
    _notificationBanner.showMessage(message,
                                    success ? NotificationBanner::Type::Success : NotificationBanner::Type::Error,
                                    5000);
    resized();
}

void ProfilerAudioProcessorEditor::checkForAppUpdate(bool userRequested) {
    if (_updateInProgress) {
        if (userRequested) {
            showStatus("An update is already in progress.", true);
        }
        return;
    }
    if (!userRequested && !AppUpdate::isInstalledRelease()) {
        return;
    }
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
            showStatus(offer.message, offer.message.containsIgnoreCase("up to date"));
        }
        return;
    }
    if (!userRequested && AppUpdate::skippedTag() == offer.latestTag) {
        return;
    }

    _updateOffer.onInstall = [this, offer]() {
        if (_updateInProgress) {
            return;
        }
        _updateOffer.dismiss();
        applyAppUpdate(offer);
    };
    _updateOffer.onLater = [this, offer]() {
        AppUpdate::rememberSkippedTag(offer.latestTag);
        _updateOffer.dismiss();
    };
    resized();
    _updateOffer.showOffer(offer.latestTag, offer.changes);
}

void ProfilerAudioProcessorEditor::applyAppUpdate(const AppUpdate::Offer& offer) {
    if (_updateInProgress) {
        return;
    }
    _updateInProgress = true;

    _notificationBanner.onDismissed = nullptr;
    _notificationBanner.clearAction();
    _notificationBanner.showMessage("Downloading Spectra...", NotificationBanner::Type::Info, 0);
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
                safeThis->_notificationBanner.showMessage("Downloading Spectra... " + juce::String(percent) + "%",
                                                          NotificationBanner::Type::Info, 0);
            });
        });
        juce::MessageManager::callAsync([safeThis, live, dest, downloaded, error, standalone]() {
            if (!live->load() || safeThis == nullptr) {
                return;
            }
            if (!downloaded) {
                safeThis->_updateInProgress = false;
                safeThis->showStatus(error, false);
                return;
            }
            juce::String launchError;
            if (!AppUpdate::launchInstaller(dest, &launchError)) {
                safeThis->_updateInProgress = false;
                safeThis->showStatus(launchError, false);
                return;
            }
            if (standalone) {
                juce::JUCEApplicationBase::quit();
                return;
            }
            safeThis->_updateInProgress = false;
            safeThis->showStatus("Installer opened. Quit the DAW, then finish the installation.", true);
        });
    }).detach();
}

void ProfilerAudioProcessorEditor::exportProfil(const juce::NamedValueSet& values, const juce::File& destinationFile) {
    juce::String errorMessage;
    if (_audioProcessor.getProfileManager().exportProfile(values, destinationFile, &errorMessage)) {
        showStudio();
        showStatus("Profile exported successfully", true);
    } else {
        showStatus(errorMessage, false);
    }
}

void ProfilerAudioProcessorEditor::createProfil(const juce::NamedValueSet& values) {
    juce::String errorMessage;
    if (_audioProcessor.getProfileManager().createProfile(values, &errorMessage)) {
        showStudio();
        showStatus("Profile created successfully", true);
    } else {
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
    if (source == &_audioProcessor.getProfileManager()) {
        _ampPanel.refreshAssets();
        _cabinetPanel.refreshAssets();
        _eqPanel.refreshBypassState();
        _inputGatePanel.refreshBypassState();
        _pedalPanel.refreshBypassState();
        updateChainStatus();
    }
}

void ProfilerAudioProcessorEditor::parameterChanged(const juce::String& parameterID, float /*newValue*/) {
    if (parameterID == "isEqEnabled" || parameterID == "isGateEnabled" || parameterID == "isAmpEnabled" || parameterID == "isCabEnabled" || parameterID == "isPedalEnabled" || parameterID == "noise") {
        auto refresh = [safeThis = juce::Component::SafePointer<ProfilerAudioProcessorEditor>(this)]() {
            if (safeThis == nullptr) {
                return;
            }

            safeThis->_eqPanel.refreshBypassState();
            safeThis->_inputGatePanel.refreshBypassState();
            safeThis->_ampPanel.refreshAssets();
            safeThis->_cabinetPanel.refreshAssets();
            safeThis->_pedalPanel.refreshBypassState();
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
    _signalChain.setIoMeterLevels(_audioProcessor.getRmsLevelInput(), _audioProcessor.getRmsLevelOutput());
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
        _signalChain.setLayout(_audioProcessor.getChainLayout());
    }
    if (routeChanged) {
        _signalChain.setForks(_audioProcessor.getForkGraph());
        refreshRouteMixPanel();
    }
}

void ProfilerAudioProcessorEditor::valueTreeRedirected(juce::ValueTree&) {
    _signalChain.setLayout(_audioProcessor.getChainLayout());
    _signalChain.setForks(_audioProcessor.getForkGraph());
}
