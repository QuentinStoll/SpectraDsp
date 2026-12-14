#include "Views/AmpCapturePanel.h"

#include <cstdlib>

#include "MarketplaceClient.h"
#include "PluginProcessor.h"
#include "SettingsPath.h"
#include "StandaloneAudio.h"
#include "Stylesheet.h"

namespace {
juce::File capturesFolder() {
    return juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
        .getChildFile("Spectra")
        .getChildFile("Captures");
}

juce::File defaultReampFile() {
    return juce::File::getSpecialLocation(juce::File::currentExecutableFile)
        .getSiblingFile("spectra-capture.wav");
}

juce::String decibels(float gain) {
    return juce::String(juce::Decibels::gainToDecibels(gain, -120.0f), 1) + " dBFS";
}

bool isPedal(const juce::String& device) {
    return device == "pedal";
}

juce::String writeCapture(const juce::File& folder,
                          const juce::File& reampFile,
                          const std::vector<float>& recorded,
                          const AmpCapture::Analysis& analysis);

juce::String signInBeforeClone(const juce::String& device) {
    return "Sign in on the Library page before cloning a " + device + ".";
}

juce::String returnLevelKnob(const juce::String& device) {
    if (isPedal(device)) {
        return "Turn the pedal level, or the input that receives the pedal. Leave the drive alone.";
    }
    return "Turn the return level on the interface that records the amp. Leave the amp gain, volume and channel alone, "
           "and leave the send alone.";
}

const char* issueName(AmpCapture::TakeIssue issue) {
    switch (issue) {
        case AmpCapture::TakeIssue::None:
            return "none";
        case AmpCapture::TakeIssue::Latency:
            return "latency";
        case AmpCapture::TakeIssue::Level:
            return "level";
        case AmpCapture::TakeIssue::Hiss:
            return "hiss";
        case AmpCapture::TakeIssue::Changed:
            return "changed";
    }
    return "none";
}

// The file shipped beside the executable. A chosen replacement is not checked.
constexpr const char* kCaptureSignalMd5 = "36cd1af62985c2fac3e654333e36431e";

juce::String bundledSignalProblem(const juce::File& file) {
    if (!file.existsAsFile()) {
        return "The capture signal is missing from this installation.";
    }
    if (AmpCapture::md5Hex(file) != kCaptureSignalMd5) {
        return "The capture signal shipped with Spectra does not match this version. Choose the installed signal.";
    }
    return {};
}

struct SentJob {
    juce::String id;
    juce::String error;
};

SentJob sendCaptureFolder(const juce::File& folder,
                          const juce::String& name,
                          const juce::String& kind,
                          const juce::String& device) {
    SentJob sent;
    const auto inputFile = folder.getChildFile("input.wav");
    const auto outputFile = folder.getChildFile("output.wav");
    if (!inputFile.existsAsFile() || !outputFile.existsAsFile()) {
        sent.error = "The saved take is missing its audio.";
        return sent;
    }

    juce::MemoryBlock input;
    juce::MemoryBlock output;
    if (!inputFile.loadFileAsData(input) || !outputFile.loadFileAsData(output)) {
        sent.error = "Could not read the capture audio.";
        return sent;
    }

    Marketplace::Session session;
    Marketplace::Client client;
    auto library = client.loadSavedSession(session);
    if (library.status != Marketplace::Status::Success || session.accessToken.isEmpty()) {
        sent.error = signInBeforeClone(device);
        return sent;
    }

    auto job = client.createAmpJob(session.accessToken, name, kind);
    if (job.status == Marketplace::Status::Unauthorized) {
        library = client.loadSavedSession(session);
        if (library.status == Marketplace::Status::Success) {
            job = client.createAmpJob(session.accessToken, name, kind);
        }
    }
    if (job.status != Marketplace::Status::Success) {
        sent.error = job.status == Marketplace::Status::Unauthorized || job.message.contains("token")
                         ? signInBeforeClone(device)
                         : job.message;
        return sent;
    }

    juce::String uploadFailure;
    if (Marketplace::uploadSigned(job.inputUploadUrl, input.getData(), input.getSize(), &uploadFailure) !=
            Marketplace::Status::Success ||
        Marketplace::uploadSigned(job.outputUploadUrl, output.getData(), output.getSize(), &uploadFailure) !=
            Marketplace::Status::Success) {
        sent.error = uploadFailure.isNotEmpty() ? uploadFailure : "Could not upload the capture.";
        return sent;
    }

    auto train = client.startAmpTrain(session.accessToken, job.id);
    if (train.status == Marketplace::Status::Unauthorized &&
        client.loadSavedSession(session).status == Marketplace::Status::Success) {
        train = client.startAmpTrain(session.accessToken, job.id);
    }
    if (train.status != Marketplace::Status::Success) {
        sent.error = train.status == Marketplace::Status::Unauthorized
                         ? signInBeforeClone(device)
                         : (train.message.isNotEmpty() ? train.message : "Could not start training.");
        return sent;
    }

    sent.id = job.id;
    return sent;
}

juce::String describe(const AmpCapture::Analysis& analysis, const std::optional<int>& previous, const juce::String& device) {
    juce::ignoreUnused(device);
    if (analysis.returnPeak < 1.0e-4f || !analysis.detected) {
        return {};
    }

    const auto milliseconds = analysis.latency * 1000.0 / AmpCapture::kSampleRate;
    juce::StringArray lines;
    lines.add("Delay " + juce::String(analysis.latency) + " samples (" + juce::String(milliseconds, 1) +
              " ms). Clicks " + juce::String(analysis.blipLatency[0]) + " / " + juce::String(analysis.blipLatency[1]) +
              ". Peak " + decibels(analysis.returnPeak) + ", hiss " + decibels(analysis.noiseRms) + ".");
    if (previous.has_value() && analysis.latency != *previous) {
        lines.add("Previous delay: " + juce::String(*previous) + " samples.");
    }
    if (analysis.replicateChecked) {
        lines.add("Start vs end ESR " + juce::String(analysis.replicateEsr, 3) + ". Aligned " +
                  juce::String(analysis.alignedEsr, 3) + ", level-matched " + juce::String(analysis.gainMatchedEsr, 3) +
                  ".");
        if (analysis.issue == AmpCapture::TakeIssue::Latency) {
            lines.add("The interface delay walked " + juce::String(analysis.endDrift) +
                      " samples. The take is refused. The amp gain stays as it is.");
        } else if (analysis.hissWarning) {
            lines.add(
                "The leftover matches the noise floor, so the take is kept. If the clone sounds noisy, raise the "
                "return level and capture again.");
        } else if (analysis.issue == AmpCapture::TakeIssue::None && !analysis.clipped && analysis.returnPeak > 1.0e-4f) {
            lines.add("The return is set to -6 dBFS automatically. The amp gain and the pedal drive stay as they are.");
        }
    }
    return lines.joinIntoString("\n");
}

juce::String cloudRejectReason(const AmpCapture::Analysis& analysis,
                               const std::optional<int>& previous,
                               bool full,
                               const juce::String& device) {
    const auto pedal = isPedal(device);
    if (analysis.returnPeak < 1.0e-4f) {
        return "The PC received silence. In Spectra, Options > Audio/MIDI Settings, untick Mute audio input. The return "
               "(the " +
               juce::String(pedal ? "pedal" : "amp") +
               ") must be routed to the input Spectra is recording. Do not change the send.";
    }
    if (!analysis.detected) {
        return "The clicks did not come back above the hiss (" + decibels(analysis.noiseRms) +
               "). This is the recorded return, not the " + juce::String(pedal ? "drive" : "amp gain") + ". " +
               returnLevelKnob(device) + " Turn that up so the clicks are clearly louder than the hiss. Leave the " +
               juce::String(pedal ? "pedal drive" : "amp gain, volume and channel") + " exactly where you want the clone.";
    }
    const auto clickGap = std::abs(analysis.blipLatency[0] - analysis.blipLatency[1]);
    if (clickGap >= AmpCapture::kBlipDisagreement) {
        const auto milliseconds = clickGap * 1000.0 / AmpCapture::kSampleRate;
        const auto peakDb = juce::Decibels::gainToDecibels(analysis.returnPeak, -120.0f);
        const auto loud = peakDb >= -24.0f && analysis.returnPeak >= analysis.noiseRms * 8.0f;
        if (!loud) {
            return "The two clicks disagree by " + juce::String(milliseconds, 1) +
                   " ms (hiss " + decibels(analysis.noiseRms) +
                   "). The hiss is as loud as the clicks on the return. " + returnLevelKnob(device) +
                   " Turn that until the clicks are the loudest peaks. Do not change the " +
                   juce::String(pedal ? "pedal Drive" : "amp gain") + ".";
        }
        return "The two clicks disagree by " + juce::String(milliseconds, 1) +
               " ms. The return is already loud (peak " + decibels(analysis.returnPeak) + ", hiss " +
               decibels(analysis.noiseRms) + "), so the level is not the problem. Do not change the " +
               juce::String(pedal ? "pedal Drive" : "amp gain") + ". Run the test again.";
    }
    if (analysis.clipped) {
        return "The return is clipping the PC (peak " + decibels(analysis.returnPeak) +
               "). Clipping cannot be repaired afterwards. " + returnLevelKnob(device) +
               " Turn that down until the peak is under -1 dBFS. Do not change the " +
               juce::String(pedal ? "pedal Drive" : "amp gain") + ": that is the sound being cloned.";
    }
    const auto peakDb = juce::Decibels::gainToDecibels(analysis.returnPeak, -120.0f);
    if (peakDb < -36.0f || analysis.returnPeak < analysis.noiseRms * 8.0f) {
        return "The PC sees the return at " + juce::String(peakDb, 1) + " dBFS, buried near the hiss (" +
               decibels(analysis.noiseRms) + "). " + returnLevelKnob(device) +
               " Turn that up. There is no exact dB to hit: anything from -30 to -1 is corrected automatically. Do not "
               "change the " +
               juce::String(pedal ? "pedal Drive" : "amp gain") + ".";
    }
    if (previous.has_value() && std::abs(analysis.latency - *previous) > AmpCapture::kLatencyDriftLimit) {
        const auto moved = analysis.latency - *previous;
        return "The interface delay moved by " + juce::String(moved > 0 ? "+" : "") + juce::String(moved) +
               " samples between the two tests. Set the audio buffer size and leave it. This is not the " + device +
               ". Run the test again without changing the buffer.";
    }
    if (full && analysis.replicateChecked && analysis.replicateEsr >= AmpCapture::kReplicateEsrLimit &&
        analysis.issue == AmpCapture::TakeIssue::Hiss) {
        return "The test tone is buried in hiss (ESR " + juce::String(analysis.replicateEsr, 2) +
               "). This is not a reason to lower the " + juce::String(pedal ? "Drive" : "amp gain") + ". " +
               returnLevelKnob(device) + " Turn that up so the tone sits well above the hiss, then capture again.";
    }
    if (full && analysis.replicateChecked && analysis.replicateEsr >= AmpCapture::kReplicateEsrLimit &&
        analysis.issue == AmpCapture::TakeIssue::Level) {
        return "The loudness changed during the 3:10. Raw ESR " + juce::String(analysis.replicateEsr, 2) +
               ", after matching the level " + juce::String(analysis.gainMatchedEsr, 2) +
               ". NAM will not train a take that is a different volume at the end. The " +
               juce::String(pedal ? "Drive" : "amp gain") +
               " stays where it is. Leave the noise gate off and capture again.";
    }
    if (full && analysis.replicateChecked && analysis.replicateEsr >= AmpCapture::kReplicateEsrLimit &&
        analysis.issue == AmpCapture::TakeIssue::Changed) {
        return "The sound itself changed during the 3:10. Raw ESR " + juce::String(analysis.replicateEsr, 2) +
               ", after realigning the delay " + juce::String(analysis.alignedEsr, 2) + ", after matching the level " +
               juce::String(analysis.gainMatchedEsr, 2) +
               ". It is not a dB target and not a small clock slip. Leave the audio buffer fixed and let the " + device +
               " sit powered for a minute, then capture once. Do not change its gain.";
    }
    if (full && analysis.issue == AmpCapture::TakeIssue::Latency) {
        return "The start and the end of the take do not line up (the delay walked " + juce::String(analysis.endDrift) +
               " samples). The take is not repaired. Capture again without changing the audio buffer. The " + device +
               " gain stays where it is.";
    }
    return {};
}

juce::File spectraDirectory() {
    auto directory = getSettingsFolder().getChildFile("Spectra");
    directory.createDirectory();
    return directory;
}

juce::String writeCapture(const juce::File& folder,
                          const juce::File& reampFile,
                          const std::vector<float>& recorded,
                          const AmpCapture::Analysis& analysis) {
    if (!folder.createDirectory().wasOk()) {
        return "Could not create " + folder.getFullPathName() + ".";
    }
    if (!reampFile.copyFileTo(folder.getChildFile("input.wav"))) {
        return "Could not copy input.wav.";
    }
    juce::String error;
    auto aligned = AmpCapture::align(recorded, analysis.shift, AmpCapture::kStandardFrames);
    AmpCapture::finishTake(aligned, analysis);
    if (!AmpCapture::writeWav(folder.getChildFile("output.wav"), aligned, &error)) {
        return error;
    }

    auto report = std::make_unique<juce::DynamicObject>();
    report->setProperty("sample_rate", AmpCapture::kSampleRate);
    report->setProperty("latency_samples", analysis.latency);
    report->setProperty("shift_applied", analysis.shift);
    report->setProperty("blip_latency", juce::Array<juce::var>{analysis.blipLatency[0], analysis.blipLatency[1]});
    report->setProperty("return_peak_dbfs", juce::Decibels::gainToDecibels(analysis.returnPeak, -120.0f));
    report->setProperty("noise_rms_dbfs", juce::Decibels::gainToDecibels(analysis.noiseRms, -120.0f));
    report->setProperty("clipped", analysis.clipped);
    report->setProperty("replicate_esr", analysis.replicateEsr);
    report->setProperty("end_drift", analysis.endDrift);
    report->setProperty("issue", issueName(analysis.issue));
    report->setProperty("hiss_warning", analysis.hissWarning);
    folder.getChildFile("capture.json").replaceWithText(juce::JSON::toString(juce::var(report.release())));
    return {};
}
}  // namespace

AmpCapturePanel::AmpCapturePanel(ProfilerAudioProcessor& processor, Target target)
    : _processor(processor),
      _target(target),
      _device(target == Target::Pedal ? "pedal" : "amp"),
      _reampFile(defaultReampFile()) {
    _title.setText(_target == Target::Pedal ? "Clone pedal" : "Clone amp", juce::dontSendNotification);
    if (_target == Target::Pedal) {
        _captureButton.setButtonText("Capture pedal");
    }
    _title.setFont(ProfilerStyle::Fonts::bold(20.0f));
    _title.setColour(juce::Label::textColourId, ProfilerStyle::Colors::text);
    addAndMakeVisible(_title);

    _body.setFont(ProfilerStyle::Fonts::regular(13.0f));
    _body.setColour(juce::Label::textColourId, ProfilerStyle::Colors::textMuted);
    _body.setJustificationType(juce::Justification::topLeft);
    addAndMakeVisible(_body);

    _nameLabel.setFont(ProfilerStyle::Fonts::regular(13.0f));
    _nameLabel.setColour(juce::Label::textColourId, ProfilerStyle::Colors::textMuted);
    _nameLabel.setText("Name", juce::dontSendNotification);
    addAndMakeVisible(_nameLabel);

    _nameEditor.setInputRestrictions(80);
    addAndMakeVisible(_nameEditor);

    _roundTripButton.onClick = [this]() {
        _auto = false;
        start(Mode::RoundTrip);
    };
    _captureButton.onClick = [this]() { cloneAmp(); };
    _stopButton.onClick = [this]() {
        _auto = false;
        _stopRequested = true;
        _processor.stopAmpCapture();
    };
    _folderButton.onClick = [this]() {
        const auto folder = _lastFolder.isDirectory() ? _lastFolder : capturesFolder();
        folder.createDirectory();
        folder.startAsProcess();
    };
    _resendButton.onClick = [this]() { sendSavedTake(); };
    _chooseButton.onClick = [this]() {
        _chooser = std::make_unique<juce::FileChooser>("Choose the capture signal", juce::File{}, "*.wav");
        juce::Component::SafePointer<AmpCapturePanel> safeThis(this);
        _chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safeThis](const juce::FileChooser& chosen) {
                                  if (safeThis == nullptr) {
                                      return;
                                  }
                                  const auto file = chosen.getResult();
                                  if (!file.existsAsFile()) {
                                      return;
                                  }
                                  safeThis->_reampFile = file;
                                  safeThis->_signalOverride = true;
                                  safeThis->setStatus("Using " + file.getFileName() + ".");
                              });
    };
    for (auto* button : {&_roundTripButton, &_captureButton, &_stopButton, &_folderButton}) {
        addAndMakeVisible(button);
    }
    addChildComponent(_resendButton);
    addChildComponent(_chooseButton);

    _status.setMultiLine(true, true);
    _status.setReadOnly(true);
    _status.setCaretVisible(false);
    _status.setScrollbarsShown(false);
    _status.setFont(ProfilerStyle::Fonts::regular(13.0f));
    _status.setColour(juce::TextEditor::textColourId, ProfilerStyle::Colors::accent);
    _status.setColour(juce::TextEditor::backgroundColourId, juce::Colours::transparentBlack);
    _status.setColour(juce::TextEditor::outlineColourId, juce::Colours::transparentBlack);
    _status.setColour(juce::TextEditor::focusedOutlineColourId, juce::Colours::transparentBlack);
    _status.setBorder({});
    addAndMakeVisible(_status);

    if (_processor.wrapperType == juce::AudioProcessor::wrapperType_Standalone) {
        _body.setText(
            "One click checks the round trip twice, records the " + _device +
                " and sends it to training. "
                "Sign in on the Library page first. The sealed profile appears there when it is ready.",
            juce::dontSendNotification);
    } else {
        _body.setText(
            "Capture plays the reamp signal and records the return. Use the standalone, which owns the audio device.",
            juce::dontSendNotification);
    }
    refreshButtons();
}

AmpCapturePanel::~AmpCapturePanel() {
    stopTimer();
    _processor.stopAmpCapture();
}

void AmpCapturePanel::paint(juce::Graphics& g) {
    g.setColour(ProfilerStyle::Colors::border.withAlpha(0.35f));
    g.drawHorizontalLine(0, 0.0f, (float)getWidth());
}

void AmpCapturePanel::resized() {
    auto area = getLocalBounds().reduced(0, 8);
    _title.setBounds(area.removeFromTop(24));
    area.removeFromTop(4);
    _body.setBounds(area.removeFromTop(36));
    area.removeFromTop(10);

    auto nameRow = area.removeFromTop(32);
    _nameLabel.setBounds(nameRow.removeFromLeft(80));
    _nameEditor.setBounds(nameRow.removeFromLeft(juce::jmin(280, nameRow.getWidth())));
    area.removeFromTop(10);

    auto buttons = area.removeFromTop(34);
    _roundTripButton.setBounds(buttons.removeFromLeft(150));
    buttons.removeFromLeft(8);
    _captureButton.setBounds(buttons.removeFromLeft(150));
    buttons.removeFromLeft(8);
    _stopButton.setBounds(buttons.removeFromLeft(90));
    buttons.removeFromLeft(8);
    _folderButton.setBounds(buttons.removeFromLeft(120));
    area.removeFromTop(8);
    if (_resendButton.isVisible() || _chooseButton.isVisible()) {
        auto extra = area.removeFromTop(34);
        if (_resendButton.isVisible()) {
            _resendButton.setBounds(extra.removeFromLeft(120));
            extra.removeFromLeft(8);
        }
        if (_chooseButton.isVisible()) {
            _chooseButton.setBounds(extra.removeFromLeft(140));
        }
        area.removeFromTop(8);
    }
    _status.setBounds(area);
}

void AmpCapturePanel::refreshButtons() {
    const auto standalone = _processor.wrapperType == juce::AudioProcessor::wrapperType_Standalone;
    _roundTripButton.setEnabled(standalone && !_busy);
    _captureButton.setEnabled(standalone && !_busy);
    _stopButton.setEnabled(_busy && _mode != Mode::None && _processor.isAmpCaptureRunning());
    const auto canResend = !_busy && _lastFolder.getChildFile("input.wav").existsAsFile() &&
                           _lastFolder.getChildFile("output.wav").existsAsFile();
    if (_resendButton.isVisible() != canResend) {
        _resendButton.setVisible(canResend);
        resized();
    } else {
        _resendButton.setEnabled(canResend);
    }
}

void AmpCapturePanel::cloneAmp() {
    if (_busy) {
        return;
    }
    if (_nameEditor.getText().trim().isEmpty()) {
        setStatus("Name the " + _device + " before capturing it.");
        return;
    }
    _slipRetried = false;
    _hissNote = false;
    _busy = true;
    refreshButtons();
    setStatus("Checking the sign-in...");
    const auto device = _device;
    juce::Component::SafePointer<AmpCapturePanel> safeThis(this);
    _jobs.addJob([safeThis, device]() {
        Marketplace::Session session;
        Marketplace::Client client;
        const auto library = client.loadSavedSession(session);
        const auto signedIn = library.status == Marketplace::Status::Success && session.accessToken.isNotEmpty();
        juce::MessageManager::callAsync([safeThis, signedIn, device]() {
            if (safeThis == nullptr) {
                return;
            }
            safeThis->_busy = false;
            safeThis->refreshButtons();
            if (!signedIn) {
                safeThis->setStatus(signInBeforeClone(device));
                return;
            }
            safeThis->_auto = true;
            safeThis->_roundTrips = 0;
            safeThis->_lastRoundTrip.reset();
            safeThis->_cloudTitle = safeThis->_nameEditor.getText().trim();
            safeThis->setStatus("Checking the round trip...");
            safeThis->start(Mode::RoundTrip);
        });
    });
}

void AmpCapturePanel::start(Mode mode) {
    if (_busy) {
        return;
    }
    if (mode == Mode::Full && _nameEditor.getText().trim().isEmpty()) {
        setStatus("Name the " + _device + " before capturing it.");
        return;
    }

    if (!_signalOverride) {
        _reampFile = defaultReampFile();
        const auto problem = bundledSignalProblem(_reampFile);
        if (problem.isNotEmpty()) {
            if (!_chooseButton.isVisible()) {
                _chooseButton.setVisible(true);
                resized();
            }
            setStatus(problem);
            return;
        }
        if (_chooseButton.isVisible()) {
            _chooseButton.setVisible(false);
            resized();
        }
    }
    if (!_reampFile.existsAsFile()) {
        setStatus("The capture signal is missing from this installation.");
        return;
    }

    std::vector<float> send;
    juce::String error;
    if (!AmpCapture::loadReamp(_reampFile, send, &error)) {
        setStatus(error);
        return;
    }
    if (mode == Mode::RoundTrip) {
        send.resize(AmpCapture::kRoundTripFrames);
    } else if (send.size() != static_cast<std::size_t>(AmpCapture::kStandardFrames)) {
        setStatus("The capture signal shipped with Spectra is not the right length.");
        return;
    }
    if (!_processor.beginAmpCapture(std::move(send), &error)) {
        setStatus(error);
        return;
    }

    _mode = mode;
    _busy = true;
    _stopRequested = false;
    _xrunsAtStart = StandaloneAudio::xRunCount();
    setStatus("Playing the reamp signal...");
    refreshButtons();
    startTimerHz(10);
}

void AmpCapturePanel::timerCallback() {
    if (_polling && !_busy) {
        if (++_pollTick >= 5) {
            _pollTick = 0;
            pollCloud();
        }
        return;
    }
    if (_processor.releaseStoppedAmpCapture()) {
        stopTimer();
        setStatus(_stopRequested ? "Capture stopped." : "Capture stopped: the audio device restarted.");
        _busy = false;
        _mode = Mode::None;
        refreshButtons();
        return;
    }
    if (_processor.ampCaptureFinished()) {
        stopTimer();
        finish();
        return;
    }

    const auto progress = _processor.getAmpCaptureProgress();
    const auto totalSeconds = (_mode == Mode::Full ? AmpCapture::kStandardFrames : AmpCapture::kRoundTripFrames) /
                              AmpCapture::kSampleRate;
    const auto left = static_cast<int>(totalSeconds * (1.0 - progress));
    setStatus((_mode == Mode::Full ? "Capturing the " + _device + ": " : "Testing the round trip: ") +
              juce::String(juce::roundToInt(progress * 100.0f)) + "% (" + juce::String(left / 60) + ":" +
              juce::String(left % 60).paddedLeft('0', 2) + " left). Keep the room quiet.");
    refreshButtons();
}

void AmpCapturePanel::finish() {
    const auto xruns = StandaloneAudio::xRunCount();
    const auto dropped = _xrunsAtStart >= 0 && xruns > _xrunsAtStart;
    auto sent = std::make_shared<std::vector<float>>();
    auto recorded = std::make_shared<std::vector<float>>();
    if (!_processor.takeAmpCapture(*sent, *recorded)) {
        showResult("The capture did not finish.");
        return;
    }
    if (dropped) {
        _auto = false;
        showResult("The audio device dropped samples during the capture. Capture again.");
        return;
    }

    setStatus("Analysing the return...");
    const auto mode = _mode;
    const auto previous = _lastRoundTrip;
    const auto reampFile = _reampFile;
    auto stem = _nameEditor.getText().retainCharacters(
                                         "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_ ")
                    .trim();
    const auto folder = capturesFolder().getChildFile(
        (stem.isEmpty() ? (_target == Target::Pedal ? juce::String("Pedal") : juce::String("Amp")) : stem) + " " +
        juce::Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S"));

    const auto automatic = _auto;
    const auto device = _device;
    juce::Component::SafePointer<AmpCapturePanel> safeThis(this);
    _jobs.addJob([safeThis, sent, recorded, mode, previous, reampFile, folder, automatic, device]() {
        const auto analysis = AmpCapture::analyse(*sent, *recorded);
        auto text = describe(analysis, previous, device);
        juce::String saved;
        if (mode == Mode::Full && analysis.detected && !automatic) {
            const auto error = writeCapture(folder, reampFile, *recorded, analysis);
            text << "\n"
                 << (error.isEmpty() ? "Saved input.wav and output.wav in " + folder.getFullPathName() : error);
            if (error.isEmpty()) {
                saved = folder.getFullPathName();
            }
        }
        juce::MessageManager::callAsync([safeThis, text, analysis, saved, recorded, mode, previous]() {
            if (safeThis == nullptr) {
                return;
            }
            if (analysis.detected) {
                safeThis->_lastRoundTrip = analysis.latency;
            }
            if (saved.isNotEmpty()) {
                safeThis->_lastFolder = juce::File(saved);
            }
            if (!safeThis->_auto) {
                safeThis->showResult(text);
                return;
            }

            const auto reason = cloudRejectReason(analysis,
                                                  mode == Mode::RoundTrip && safeThis->_roundTrips == 0 ? std::optional<int>{}
                                                                                                        : previous,
                                                  mode == Mode::Full,
                                                  safeThis->_device);
            if (reason.isNotEmpty()) {
                if (mode == Mode::Full && analysis.issue == AmpCapture::TakeIssue::Latency && !safeThis->_slipRetried) {
                    safeThis->_slipRetried = true;
                    safeThis->_busy = false;
                    safeThis->setStatus("The start and the end of the take do not line up. Capturing once more.");
                    safeThis->start(Mode::Full);
                    return;
                }
                safeThis->_auto = false;
                safeThis->showResult(text + "\n" + reason);
                return;
            }

            safeThis->_busy = false;
            if (mode == Mode::RoundTrip) {
                safeThis->_roundTrips++;
                if (safeThis->_roundTrips < 2) {
                    safeThis->setStatus(text + "\nLatency looks stable. Running the second test.");
                    safeThis->start(Mode::RoundTrip);
                    return;
                }
                safeThis->setStatus(text + "\nLatency is stable. Capturing the " + safeThis->_device + ".");
                safeThis->start(Mode::Full);
                return;
            }

            safeThis->uploadClone(recorded, analysis, safeThis->_cloudTitle);
        });
    });
}

void AmpCapturePanel::trainingStarted(const juce::String& jobId, const juce::String& name) {
    _cloudJobId = jobId;
    _cloudTitle = name;
    _polling = true;
    _pollTick = 0;
    _busy = false;
    _mode = Mode::None;
    refreshButtons();
    juce::String hiss;
    if (_hissNote) {
        hiss =
            " The leftover matches the noise floor, so this take was kept. If the clone sounds noisy, raise the "
            "return level and capture again.";
    }
    setStatus("Training on the GPU. You can leave this page. The " + _device +
              " appears in the library when it is ready." + hiss);
    startTimerHz(1);
}

void AmpCapturePanel::uploadClone(std::shared_ptr<std::vector<float>> recorded,
                                  AmpCapture::Analysis analysis,
                                  juce::String name) {
    _auto = false;
    _hissNote = analysis.hissWarning;
    _busy = true;
    _mode = Mode::None;
    refreshButtons();
    setStatus("Saving the take, then uploading it...");

    auto stem = name.retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_ ").trim();
    const auto folder = capturesFolder().getChildFile(
        (stem.isEmpty() ? (_target == Target::Pedal ? juce::String("Pedal") : juce::String("Amp")) : stem) + " " +
        juce::Time::getCurrentTime().formatted("%Y-%m-%d %H-%M-%S"));
    const auto reampFile = _reampFile;
    const auto device = _device;
    const auto kind = _target == Target::Pedal ? juce::String("pedal") : juce::String("amp");
    juce::Component::SafePointer<AmpCapturePanel> safeThis(this);
    _jobs.addJob([safeThis, recorded, analysis, name, reampFile, folder, device, kind]() {
        auto fail = [safeThis](juce::String message) {
            juce::MessageManager::callAsync([safeThis, message]() {
                if (safeThis != nullptr) {
                    safeThis->showResult(message);
                }
            });
        };

        const auto saved = writeCapture(folder, reampFile, *recorded, analysis);
        if (saved.isNotEmpty()) {
            fail(saved);
            return;
        }
        juce::MessageManager::callAsync([safeThis, folder]() {
            if (safeThis != nullptr) {
                safeThis->_lastFolder = folder;
                safeThis->refreshButtons();
            }
        });

        const auto sent = sendCaptureFolder(folder, name, kind, device);
        if (sent.id.isEmpty()) {
            fail(sent.error + " The take is saved in " + folder.getFullPathName() + ".");
            return;
        }

        juce::MessageManager::callAsync([safeThis, jobId = sent.id, name]() {
            if (safeThis != nullptr) {
                safeThis->trainingStarted(jobId, name);
            }
        });
    });
}

void AmpCapturePanel::sendSavedTake() {
    if (_busy || !_lastFolder.getChildFile("input.wav").existsAsFile() ||
        !_lastFolder.getChildFile("output.wav").existsAsFile()) {
        return;
    }

    auto name = _nameEditor.getText().trim();
    if (name.isEmpty()) {
        name = _cloudTitle;
    }
    if (name.isEmpty()) {
        name = _lastFolder.getFileName();
    }

    _busy = true;
    _mode = Mode::None;
    refreshButtons();
    setStatus("Sending the saved take...");

    const auto folder = _lastFolder;
    const auto device = _device;
    const auto kind = _target == Target::Pedal ? juce::String("pedal") : juce::String("amp");
    juce::Component::SafePointer<AmpCapturePanel> safeThis(this);
    _jobs.addJob([safeThis, folder, name, device, kind]() {
        const auto sent = sendCaptureFolder(folder, name, kind, device);
        juce::MessageManager::callAsync([safeThis, sent, name, folder]() {
            if (safeThis == nullptr) {
                return;
            }
            if (sent.id.isEmpty()) {
                safeThis->showResult(sent.error + " The take is still in " + folder.getFullPathName() + ".");
                return;
            }
            safeThis->trainingStarted(sent.id, name);
        });
    });
}

void AmpCapturePanel::pollCloud() {
    if (_pollBusy || _cloudJobId.isEmpty()) {
        return;
    }
    _pollBusy = true;
    const auto jobId = _cloudJobId;
    const auto title = _cloudTitle;
    const auto device = _device;
    const auto pedal = _target == Target::Pedal;
    juce::Component::SafePointer<AmpCapturePanel> safeThis(this);
    _jobs.addJob([safeThis, jobId, title, device, pedal]() {
        Marketplace::Session session;
        Marketplace::Client client;
        juce::String state;
        juce::String message;
        juce::MemoryBlock cipher;
        juce::MemoryBlock key;
        bool ready = false;
        if (client.loadSavedSession(session).status == Marketplace::Status::Success && session.accessToken.isNotEmpty()) {
            const auto status = client.ampStatus(session.accessToken, jobId);
            state = status.state;
            message = status.message;
            if (status.status == Marketplace::Status::Success && status.state == "ready" && status.fileUrl.isNotEmpty()) {
                const auto downloaded = client.download(status.fileUrl, session.accessToken);
                const auto keyResult = client.ampKey(session.accessToken, jobId);
                juce::MemoryOutputStream decodedStream;
                if (downloaded.status == Marketplace::Status::Success && keyResult.status == Marketplace::Status::Success &&
                    juce::Base64::convertFromBase64(decodedStream, keyResult.message)) {
                    const auto decoded = decodedStream.getMemoryBlock();
                    if (decoded.getSize() == 32) {
                        cipher = downloaded.body;
                        key = decoded;
                        ready = true;
                        if (!pedal) {
                            auto directory = spectraDirectory();
                            directory.getChildFile(jobId + ".spectra").replaceWithData(cipher.getData(), cipher.getSize());
                            directory.getChildFile(jobId + ".key").replaceWithData(key.getData(), key.getSize());
                        }
                    } else {
                        state = "error";
                        message = "The " + device + " key was invalid.";
                    }
                } else {
                    state = "error";
                    message = downloaded.message.isNotEmpty() ? downloaded.message
                                                              : "Could not download the sealed " + device + ".";
                }
            }
        }

        juce::MessageManager::callAsync([safeThis, jobId, title, state, message, cipher, key, ready, session, pedal]() {
            if (safeThis == nullptr) {
                return;
            }
            safeThis->_pollBusy = false;
            if (ready) {
                safeThis->_polling = false;
                safeThis->stopTimer();
                if (pedal) {
                    juce::String error;
                    const auto loaded = safeThis->_processor.unlockSpectraSession(session.accessToken) &&
                                        safeThis->_processor.importEncryptedProfile(ProfileCatalog::Kind::Pedal,
                                                                                    jobId,
                                                                                    title,
                                                                                    cipher,
                                                                                    key,
                                                                                    0,
                                                                                    0.0f,
                                                                                    false,
                                                                                    &error);
                    if (loaded) {
                        safeThis->_processor.ensurePedalInChain();
                        const auto note = safeThis->_processor.pedalFidelityNote();
                        safeThis->setStatus(title + " is ready and loaded." +
                                            (note.isNotEmpty() ? " " + note : juce::String()));
                    } else {
                        safeThis->setStatus(error.isNotEmpty() ? error : title + " is in the library. Open it from the pedal block.");
                    }
                } else if (safeThis->_processor.unlockSpectraSession(session.accessToken) &&
                           safeThis->_processor.loadSpectraModel(cipher.getData(), cipher.getSize(),
                                                                 static_cast<const uint8_t*>(key.getData()), key.getSize())) {
                    safeThis->_processor.setAmpCondition(AmpCondition::kOff, 0.0f);
                    const auto note = safeThis->_processor.ampFidelityNote();
                    safeThis->setStatus(title + " is ready and loaded." + (note.isNotEmpty() ? " " + note : juce::String()));
                } else {
                    safeThis->setStatus(title + " is in the library. Open it from there to play.");
                }
                return;
            }
            if (state == "failed" || state == "error") {
                safeThis->_polling = false;
                safeThis->stopTimer();
                safeThis->setStatus(message.isNotEmpty() ? message : "Training failed.");
            }
        });
    });
}

void AmpCapturePanel::setStatus(const juce::String& text) {
    _status.setText(text, false);
}

void AmpCapturePanel::showResult(const juce::String& text) {
    setStatus(text);
    _busy = false;
    _mode = Mode::None;
    refreshButtons();
}
