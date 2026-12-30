#include <JuceHeader.h>

#if JucePlugin_Build_Standalone

#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

#include <memory>

#include "Components/CustomLookAndFeel.h"
#include "Components/CustomTextButton.h"
#include "CrashReporter.h"
#include "Diagnostics.h"
#include "Localisation.h"
#include "Stylesheet.h"

namespace {

class CrashView final : public juce::Component {
   public:
    explicit CrashView(juce::File report) : _report(std::move(report)) {
        const auto addLabel = [this](juce::Label& label, const juce::String& text, const juce::Font& font, juce::Colour colour) {
            label.setText(text, juce::dontSendNotification);
            label.setFont(font);
            label.setColour(juce::Label::textColourId, colour);
            label.setJustificationType(juce::Justification::topLeft);
            label.setMinimumHorizontalScale(1.0f);
            addAndMakeVisible(label);
        };
        addLabel(_title, tr("Spectra closed unexpectedly"), ProfilerStyle::Fonts::bold(20.0f), ProfilerStyle::Colors::text);
        addLabel(_saved, tr("A crash report was saved on this computer. Nothing was sent."),
                 ProfilerStyle::Fonts::regular(14.0f), ProfilerStyle::Colors::text);
        addLabel(_advice, tr("If the problem comes back, please create a GitHub issue. The report is already filled in, and you can read it before you submit it."),
                 ProfilerStyle::Fonts::regular(14.0f), ProfilerStyle::Colors::textMuted);

        _issueButton.setButtonText(tr("Create a GitHub issue"));
        _issueButton.onClick = [this] { CrashReporter::issueUrl(_report.loadFileAsString()).launchInDefaultBrowser(); };
        _logsButton.setButtonText(tr("Open log directory"));
        _logsButton.onClick = [] { Diagnostics::openLogDirectory(); };
        _restartButton.setButtonText(tr("Restart Spectra"));
        _restartButton.onClick = [] {
            juce::File::getSpecialLocation(juce::File::currentApplicationFile).startAsProcess();
            juce::JUCEApplicationBase::quit();
        };
        _closeButton.setButtonText(tr("Close"));
        _closeButton.onClick = [] { juce::JUCEApplicationBase::quit(); };
        for (auto* button : {&_issueButton, &_logsButton, &_restartButton, &_closeButton}) {
            addAndMakeVisible(button);
        }
        setSize(600, 300);
    }

    void paint(juce::Graphics& g) override { g.fillAll(ProfilerStyle::Colors::background); }

    void resized() override {
        auto area = getLocalBounds().reduced(28, 22);
        _title.setBounds(area.removeFromTop(34));
        area.removeFromTop(8);
        _saved.setBounds(area.removeFromTop(42));
        _advice.setBounds(area.removeFromTop(64));

        const auto place = [&area](juce::Component& left, juce::Component& right) {
            auto line = area.removeFromBottom(38);
            left.setBounds(line.removeFromLeft((line.getWidth() - 12) / 2));
            line.removeFromLeft(12);
            right.setBounds(line);
            area.removeFromBottom(10);
        };
        place(_restartButton, _closeButton);
        place(_issueButton, _logsButton);
    }

   private:
    juce::File _report;
    juce::Label _title;
    juce::Label _saved;
    juce::Label _advice;
    CustomTextButton _issueButton{"issue"};
    CustomTextButton _logsButton{"logs"};
    CustomTextButton _restartButton{"restart"};
    CustomTextButton _closeButton{"close"};
};

class CrashWindow final : public juce::DocumentWindow {
   public:
    explicit CrashWindow(const juce::File& report)
        : juce::DocumentWindow("Spectra", ProfilerStyle::Colors::background, juce::DocumentWindow::closeButton) {
        setUsingNativeTitleBar(true);
        setLookAndFeel(&_lookAndFeel);
        setContentOwned(new CrashView(report), true);
        setResizable(false, false);
        centreWithSize(getWidth(), getHeight());
        setVisible(true);
        toFront(true);
    }

    ~CrashWindow() override {
        clearContentComponent();
        setLookAndFeel(nullptr);
    }

    void closeButtonPressed() override { juce::JUCEApplicationBase::quit(); }

   private:
    CustomLookAndFeel _lookAndFeel;
};

// JUCE's own standalone application (juce_audio_plugin_client_Standalone.cpp), plus
// the crash handler and the window it opens. The settings file stays the same one.
class SpectraStandaloneApp final : public juce::JUCEApplication {
   public:
    SpectraStandaloneApp() {
        juce::PropertiesFile::Options options;
        options.applicationName = juce::CharPointer_UTF8(JucePlugin_Name);
        options.filenameSuffix = ".settings";
        options.osxLibrarySubFolder = "Application Support";
#if JUCE_LINUX || JUCE_BSD
        options.folderName = "~/.config";
#endif
        _properties.setStorageParameters(options);
    }

    const juce::String getApplicationName() override { return juce::CharPointer_UTF8(JucePlugin_Name); }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override { return true; }
    void anotherInstanceStarted(const juce::String&) override {}

    void initialise(const juce::String& commandLine) override {
        const auto report = CrashReporter::reportFromCommandLine(commandLine);
        if (report != juce::File()) {
            // No audio, no plugin, and no handler: whatever crashed must not run again here.
            Localisation::apply(Localisation::saved());
            _crashWindow = std::make_unique<CrashWindow>(report);
            return;
        }

        CrashReporter::install();
        if (juce::Desktop::getInstance().getDisplays().displays.isEmpty()) {
            _holder = createHolder();
            return;
        }
        _window = std::make_unique<juce::StandaloneFilterWindow>(
            getApplicationName(),
            juce::LookAndFeel::getDefaultLookAndFeel().findColour(juce::ResizableWindow::backgroundColourId),
            createHolder());
        _window->setVisible(true);
    }

    void shutdown() override {
        _crashWindow = nullptr;
        _holder = nullptr;
        _window = nullptr;
        _properties.saveIfNeeded();
    }

    void systemRequestedQuit() override {
        if (_holder != nullptr) {
            _holder->savePluginState();
        }
        if (_window != nullptr) {
            _window->pluginHolder->savePluginState();
        }

        if (juce::ModalComponentManager::getInstance()->cancelAllModalComponents()) {
            juce::Timer::callAfterDelay(100, [] {
                if (auto* app = juce::JUCEApplicationBase::getInstance()) {
                    app->systemRequestedQuit();
                }
            });
        } else {
            quit();
        }
    }

   private:
    std::unique_ptr<juce::StandalonePluginHolder> createHolder() {
        return std::make_unique<juce::StandalonePluginHolder>(_properties.getUserSettings(), false);
    }

    juce::ApplicationProperties _properties;
    std::unique_ptr<juce::StandaloneFilterWindow> _window;
    std::unique_ptr<juce::StandalonePluginHolder> _holder;
    std::unique_ptr<CrashWindow> _crashWindow;
};

}  // namespace

JUCE_CREATE_APPLICATION_DEFINE(SpectraStandaloneApp)

#endif
