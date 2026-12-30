#include "AppUpdate.h"
#include "CrashReporter.h"
#include "Diagnostics.h"
#include "SettingsPath.h"
#include "TestRunner.h"
#include "UiSettings.h"

namespace profiler_tests {
namespace {

class DiagnosticsUnitTests : public juce::UnitTest {
   public:
    DiagnosticsUnitTests() : juce::UnitTest("Diagnostics", "Profiler") {}

    void runTest() override {
        runCase("diagnostics log follows the settings", [this] { testLogFollowsSettings(); });
        runCase("diagnostics keeps the newest files", [this] { testPrune(); });
        runCase("crash report opens only our own files", [this] { testCommandLine(); });
        runCase("crash issue is filled in and fits an address", [this] { testIssue(); });
    }

   private:
    template <typename Fn>
    void runCase(const juce::String& name, Fn&& fn) {
        if (requestedTestCase.isNotEmpty() && requestedTestCase != name) {
            return;
        }
        beginTest(name);
        fn();
    }

    void testLogFollowsSettings() {
        const auto settings = getFileInSettingsFolder("ui_settings.json");
        const auto existed = settings.existsAsFile();
        const auto before = settings.loadFileAsString();
        const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory).getFullPathName();
        juce::Array<juce::File> written;

        const auto logOnce = [&](int allowLogs, int allowIdentifiable) {
            UiSettings::saveTroubleshootingSetting(allowLogs);
            UiSettings::saveHardwareInfoSetting(allowIdentifiable);
            const Diagnostics::Session session("Test");
            Diagnostics::error(Log::LogCategory::Io, "Refused: " + home + "/amp.nam");
            const auto file = Diagnostics::currentLogFile();
            if (file != juce::File()) {
                written.add(file);
            }
            return file.loadFileAsString();
        };

        expect(logOnce(1, 2).isEmpty(), "No file without permission.");
        expect(written.isEmpty(), "No file without permission.");

        const auto anonymous = logOnce(2, 1);
        expect(anonymous.contains("Refused: ~/amp.nam"), "The message should be in the log, without the home folder.");
        expect(!anonymous.contains(home), "No home folder, which holds the user's name.");
        expect(!anonymous.contains("CPU:"), "No hardware details.");

        const auto identifiable = logOnce(2, 2);
        expect(identifiable.contains("CPU:"), "Hardware details when allowed.");
        expect(identifiable.contains(home), "Full paths when allowed.");

        // Changing the setting during a session starts a new file.
        {
            UiSettings::saveHardwareInfoSetting(2);
            const Diagnostics::Session session("Test");
            const auto first = Diagnostics::currentLogFile();
            UiSettings::saveHardwareInfoSetting(1);
            Diagnostics::applySettings();
            const auto second = Diagnostics::currentLogFile();
            written.add(first);
            written.add(second);
            expect(first != second, "A new file after the change.");
            expect(!second.loadFileAsString().contains("CPU:"), "The new file has no hardware details.");
            UiSettings::saveTroubleshootingSetting(1);
            Diagnostics::applySettings();
            expect(Diagnostics::currentLogFile() == juce::File(), "Refusing logs closes the file.");
        }

        for (const auto& file : written) {
            file.deleteFile();
        }
        if (existed) {
            settings.replaceWithText(before);
        } else {
            settings.deleteFile();
        }
    }

    void testPrune() {
        const auto folder = juce::File(PROFILER_TEST_TEMP_ROOT).getChildFile(juce::Uuid().toDashedString());
        expect(folder.createDirectory().wasOk());
        for (int day = 1; day <= 5; ++day) {
            folder.getChildFile("spectra-2026120" + juce::String(day) + "-120000.log").replaceWithText("x");
        }
        folder.getChildFile("notes.txt").replaceWithText("x");
        Diagnostics::pruneFiles(folder, "spectra-*.log", 2);
        expectEquals(folder.getNumberOfChildFiles(juce::File::findFiles, "spectra-*.log"), 2);
        expect(folder.getChildFile("spectra-20261205-120000.log").existsAsFile(), "The newest stays.");
        expect(folder.getChildFile("spectra-20261204-120000.log").existsAsFile(), "The second newest stays.");
        expect(folder.getChildFile("notes.txt").existsAsFile(), "Other files stay.");
        folder.deleteRecursively();
    }

    void testCommandLine() {
        const auto report = Diagnostics::logDirectory().getChildFile("crash-20261230-120000.txt");
        const auto argument = [](const juce::File& file) { return "\"--crash-report=" + file.getFullPathName() + "\""; };
        expect(CrashReporter::reportFromCommandLine(argument(report)) == report);
        expect(CrashReporter::reportFromCommandLine("--crash-report=\"" + report.getFullPathName() + "\"") == report);
        expect(CrashReporter::reportFromCommandLine({}) == juce::File());
        expect(CrashReporter::reportFromCommandLine("song.wav") == juce::File());
        expect(CrashReporter::reportFromCommandLine("--crash-report=crash-1.txt") == juce::File(), "Relative paths are refused.");
        const auto elsewhere = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("crash-1.txt");
        expect(CrashReporter::reportFromCommandLine(argument(elsewhere)) == juce::File(), "Other folders are refused.");
        expect(CrashReporter::reportFromCommandLine(argument(report.getSiblingFile("settings.json"))) == juce::File());
    }

    void testIssue() {
        auto report = CrashReporter::reportHeader() + "Reason: exception 0xc0000005 at Spectra.exe+0x1234\r\nStack:\r\n";
        const auto home = juce::File::getSpecialLocation(juce::File::userHomeDirectory).getFullPathName();
        expect(!report.contains(home), "The report names no folder of the user.");
        for (int frame = 0; frame < 200; ++frame) {
            report << "Spectra.exe+0x" << juce::String::toHexString(4096 + frame) << "\r\n";
        }

        const auto url = CrashReporter::issueUrl(report);
        const auto address = url.toString(true);
        expect(address.startsWith("https://github.com/QuentinStoll/SpectraDsp/issues/new?"), address);
        expect(address.length() <= 1900, "Windows cuts longer addresses: " + juce::String(address.length()));
        const auto value = [&url](const juce::String& name) {
            return url.getParameterValues()[url.getParameterNames().indexOf(name)];
        };
        expectEquals(value("template"), juce::String("bug.yml"));
        expect(value("environment").contains(AppUpdate::currentTag()));
        expect(value("actual").contains("0xc0000005"));
        expect(value("evidence").startsWith("Spectra.exe+0x1000\n"));
        expect(CrashReporter::issueUrl({}).toString(true).contains("template=bug.yml"), "Works without a report.");
    }
};

DiagnosticsUnitTests diagnosticsUnitTests;

}  // namespace
}  // namespace profiler_tests
