#include "AppUpdate.h"
#include "TestRunner.h"

namespace profiler_tests {
namespace {

class AppUpdateTests : public juce::UnitTest {
   public:
    AppUpdateTests() : juce::UnitTest("AppUpdate", "Profiler") {}

    void runTest() override {
        runCase("app update tag order", [this] { testTagOrder(); });
        runCase("app update parse latest", [this] { testParseLatest(); });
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

    void testTagOrder() {
        expectEquals(AppUpdate::runNumberFromTag("v2026.11.06-178"), 178);
        expectEquals(AppUpdate::runNumberFromTag("0.0.0-dev"), 0);
        expectEquals(AppUpdate::runNumberFromTag("v2026.11.06-100"), 100);
        expect(AppUpdate::isNewer("v2026.11.06-178", "v2026.11.06-100"));
        expect(!AppUpdate::isNewer("v2026.11.06-100", "v2026.11.06-178"));
        expect(!AppUpdate::isNewer("v2026.11.06-100", "v2026.11.06-100"));
        expect(!AppUpdate::isNewer("not-a-tag", "v2026.11.06-100"));
        expect(!AppUpdate::isNewer("release-9999", "v2026.11.06-100"));
        expect(AppUpdate::isNewer("v2026.11.09-1", "v2026.11.06-999"));
        expect(AppUpdate::isNewer("v1.2.0", "v1.1.9"));
        expect(!AppUpdate::isNewer("v1.2.0", "v1.2.0"));
        expect(AppUpdate::isNewer("v1.0.0", "v2026.11.06-185"));
        expectEquals(AppUpdate::installerFileName("macos", "arm64"), juce::String("Spectra-macos-arm64.pkg"));
        expectEquals(AppUpdate::installerFileName("windows", "x64"), juce::String("Spectra-windows-x64.exe"));
        expectEquals(AppUpdate::installerFileName("linux", "x64"), juce::String("Spectra-linux-x64.run"));
        expectEquals(AppUpdate::currentTag(), juce::String("v2026.11.06-100"));
        expect(AppUpdate::isInstalledRelease());
    }

    void testParseLatest() {
        const auto json = juce::String(
            R"({"tag_name":"v2026.11.06-178","body":"## What's Changed\n)"
            R"(* fix(ui): centre the update offer by @QuentinStoll in https://github.com/QuentinStoll/SpectraDsp/pull/1\n)"
            R"(* chore: publish a no-op release by @QuentinStoll in https://github.com/QuentinStoll/SpectraDsp/pull/2\n\n)"
            R"(**Full Changelog**: https://example.com/compare\n","assets":[)"
            R"({"name":"Spectra-windows-x64.exe","browser_download_url":"https://github.com/QuentinStoll/SpectraDsp/releases/download/v2026.11.06-178/Spectra-windows-x64.exe"},)"
            R"({"name":"Spectra-macos-arm64.pkg","browser_download_url":"https://github.com/QuentinStoll/SpectraDsp/releases/download/v2026.11.06-178/Spectra-macos-arm64.pkg"},)"
            R"({"name":"Spectra-linux-x64.run","browser_download_url":"https://github.com/QuentinStoll/SpectraDsp/releases/download/v2026.11.06-178/Spectra-linux-x64.run"}]})");

        const auto update = AppUpdate::parseLatestJson(json, "Spectra-windows-x64.exe", "v2026.11.06-100");
        expect(update.available);
        expectEquals(update.latestTag, juce::String("v2026.11.06-178"));
        expectEquals(update.installerUrl, juce::String("https://github.com/QuentinStoll/SpectraDsp/releases/download/v2026.11.06-178/Spectra-windows-x64.exe"));
        expectEquals(update.changes.size(), 2);
        expectEquals(update.changes[0], juce::String("fix(ui): centre the update offer"));
        expectEquals(update.changes[1], juce::String("chore: publish a no-op release"));

        const auto unsafe = json.replace("https://github.com/QuentinStoll/SpectraDsp/releases/download/v2026.11.06-178/Spectra-windows-x64.exe", "file:///tmp/installer.exe");
        expect(!AppUpdate::parseLatestJson(unsafe, "Spectra-windows-x64.exe", "v2026.11.06-100").available);
        juce::String error;
        expect(!AppUpdate::downloadInstaller("file:///tmp/installer.exe", juce::File{}, &error));
        expect(error.containsIgnoreCase("check"), error);

        const auto current = AppUpdate::parseLatestJson(json, "Spectra-windows-x64.exe", "v2026.11.06-178");
        expect(!current.available);
        expect(current.message.containsIgnoreCase("up to date"));

        const auto mac = AppUpdate::parseLatestJson(json, "Spectra-macos-arm64.pkg", "v2026.11.06-100");
        expect(mac.available);
        expectEquals(mac.installerUrl, juce::String("https://github.com/QuentinStoll/SpectraDsp/releases/download/v2026.11.06-178/Spectra-macos-arm64.pkg"));

        const auto missing = AppUpdate::parseLatestJson(json, "Spectra-macos-x64.pkg", "v2026.11.06-100");
        expect(!missing.available);
        expect(missing.message.containsIgnoreCase("No installer"));
    }
};

AppUpdateTests appUpdateTests;

}  // namespace
}  // namespace profiler_tests
