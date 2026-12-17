#include <JuceHeader.h>

#include <utility>

#include "PluginProcessor.h"
#include "PresetManager.h"
#include "ProfileCatalog.h"
#include "SoundGroups.h"
#include "TestRunner.h"

namespace profiler_tests {
namespace {

struct ScopedTestFolder {
    explicit ScopedTestFolder(juce::File folderIn)
        : folder(std::move(folderIn)) {}

    ~ScopedTestFolder() {
        if (folder != juce::File{}) {
            folder.deleteRecursively();
        }
    }

    ScopedTestFolder(const ScopedTestFolder&) = delete;
    ScopedTestFolder& operator=(const ScopedTestFolder&) = delete;

    juce::File folder;
};

class PresetCatalogTests : public juce::UnitTest {
   public:
    PresetCatalogTests() : juce::UnitTest("preset and catalog", "Profiler") {}

    void runTest() override {
        runCase("preset restores the chain", [this] { testPresetRestoresChain(); });
        runCase("catalog keeps profiles encrypted", [this] { testCatalogKeepsProfilesEncrypted(); });
        runCase("catalog groups pack sounds", [this] { testCatalogGroupsPackSounds(); });
    }

   private:
    template <typename Function>
    void runCase(const juce::String& testCaseName, Function&& testCase) {
        if (requestedTestCase.isNotEmpty() && requestedTestCase != testCaseName) {
            return;
        }
        beginTest(testCaseName);
        testCase();
    }

    ScopedTestFolder makeTestFolder() {
        const auto baseFolder = juce::File(PROFILER_TEST_TEMP_ROOT);
        expect(baseFolder.createDirectory().wasOk());
        const auto folder = baseFolder.getChildFile(juce::Uuid().toDashedString());
        expect(folder.createDirectory().wasOk());
        return ScopedTestFolder(folder);
    }

    static ProfileCatalog::Listing packSound(const juce::String& id, const juce::String& gain, const juce::String& variant) {
        ProfileCatalog::Listing listing;
        listing.id = id;
        listing.title = "Modern Cut - " + id;
        listing.kind = ProfileCatalog::Kind::Pedal;
        listing.sound = {"pack-1", "Modern Cut", id, gain, variant, {{"Gain", 2.0f}}};
        return listing;
    }

    void testCatalogGroupsPackSounds() {
        auto root = makeTestFolder();
        {
            ProfileCatalog catalog(root.folder);
            ProfileCatalog::Listing alone;
            alone.id = "own";
            alone.title = "My pedal";
            alone.kind = ProfileCatalog::Kind::Pedal;
            catalog.syncAccount({packSound("chug-high", "high", "Chug"), packSound("12h-mid", "mid", "12h"), alone,
                                 packSound("12h-low", "low", "12h"), packSound("chug-ultra", "ultra", "Chug")});
        }

        // Le rangement survit au redémarrage.
        ProfileCatalog catalog(root.folder);
        const auto groups = SoundGroups::group(catalog.entries(ProfileCatalog::Kind::Pedal));
        expectEquals(static_cast<int>(groups.size()), 2);
        const auto& pack = groups.front();
        expectEquals(pack.title, juce::String("Modern Cut"));
        expectEquals(static_cast<int>(pack.sounds.size()), 4);
        expectEquals(pack.sounds[0].id, juce::String("12h-low"));
        expectEquals(pack.sounds[3].id, juce::String("chug-ultra"));
        expectEquals(pack.downloaded(), 0);
        expectEquals(static_cast<int>(pack.sounds[0].sound.settings.size()), 1);
        expectEquals(SoundGroups::soundName(pack.sounds[2]), juce::String::fromUTF8("High \xc2\xb7 Chug"));
        expectEquals(groups.back().title, juce::String("My pedal"));
        expect(!groups.back().isPack());

        const auto grid = SoundGroups::grid(pack);
        expect(grid.isValid());
        expectEquals(grid.gains.size(), 4);
        expectEquals(static_cast<int>(grid.rows.size()), 2);
        expectEquals(grid.rows[0].cells[2], -1);
        expectEquals(grid.rows[1].cells[3], 3);
        expect(!SoundGroups::grid(groups.back()).isValid());

        // Sans gain, ou avec deux sons dans la même case, le pack devient une liste.
        auto unsorted = pack;
        unsorted.sounds[0].sound.gain.clear();
        expect(!SoundGroups::grid(unsorted).isValid());
        auto collision = pack;
        collision.sounds[1].sound.gain = "low";
        expect(!SoundGroups::grid(collision).isValid());

        expect(SoundGroups::matches(pack, "modern"));
        expect(!SoundGroups::matches(pack, "velvet"));
        expectEquals(SoundGroups::clockLabel(0.0f), juce::String("12h"));
        expectEquals(SoundGroups::clockLabel(-3.0f), juce::String("9h"));
        expectEquals(SoundGroups::clockLabel(2.5f), juce::String("2h30"));
    }

    void testPresetRestoresChain() {
        auto root = makeTestFolder();
        auto profiles = root.folder.getChildFile("profiles");
        auto settings = root.folder.getChildFile("settings.json");
        auto presets = root.folder.getChildFile("presets");
        auto catalog = root.folder.getChildFile("catalog");
        expect(profiles.createDirectory().wasOk());
        expect(presets.createDirectory().wasOk());
        expect(catalog.createDirectory().wasOk());

        ProfilerAudioProcessor processor(profiles, settings, presets, catalog);
        auto* master = processor._apvts.getParameter("master");
        expect(master != nullptr);
        master->setValueNotifyingHost(master->convertTo0to1(82.0f));
        processor.clearAllChainBlocks();
        processor.placeChainStage(SignalChain::Stage::Pedal, 3);
        processor.placeChainStage(SignalChain::Stage::Amp, 5);

        juce::String error;
        expect(processor.saveCurrentPreset("Heavy", &error), error);

        master->setValueNotifyingHost(master->convertTo0to1(10.0f));
        processor.resetChainLayout();

        expect(processor.applyPreset(0, &error), error);
        expectWithinAbsoluteError(master->convertFrom0to1(master->getValue()), 82.0f, 0.01f);

        const auto layout = processor.getChainLayout();
        expect(layout.atSlot(3) == SignalChain::Stage::Pedal);
        expect(layout.atSlot(5) == SignalChain::Stage::Amp);
        expect(layout.slotFor(SignalChain::Stage::Cab) < 0);

        const auto savedFile = presets.findChildFiles(juce::File::findFiles, false, "*.spectrapreset")[0];
        const auto json = savedFile.loadFileAsString();
        expect(json.contains("ampProfileId"));
        expect(json.contains("pedalProfileId"));
        expect(!json.contains("\"irPath\""));
        expect(!json.contains("\"ampPath\""));

        expect(!processor.isPedalModelLoaded());
        const char payload[] = "not-a-model";
        expect(!processor.loadPedalFromMemory(payload, sizeof(payload) - 1));
        expect(!processor.isPedalModelLoaded());
        expect(processor.getActivePedalProfileId().isEmpty());
    }

    void testCatalogKeepsProfilesEncrypted() {
        auto root = makeTestFolder();
        ProfileCatalog catalog(root.folder);
        juce::MemoryBlock cipher;
        cipher.setSize(16);
        cipher.fillWith(0x11);
        juce::MemoryBlock key;
        key.setSize(32);
        key.fillWith(static_cast<char>(0xAB));

        juce::String error;
        expect(catalog.storeCipher("amp-1", "Clean", ProfileCatalog::Kind::Amp, cipher, 1, 40.0f, false, &error), error);
        catalog.rememberKey("amp-1", ProfileCatalog::Kind::Amp, key);

        const auto files = root.folder.findChildFiles(juce::File::findFiles, true, "*");
        expect(files.size() >= 2);
        bool sawCipher = false;
        for (const auto& file : files) {
            expect(file.getFileExtension() == ".spectra" || file.getFileName() == "catalog.json");
            juce::MemoryBlock bytes;
            expect(file.loadFileAsData(bytes));
            expect(bytes.getSize() < 4 || static_cast<unsigned char>(bytes[0]) != 0xAB);
            if (file.hasFileExtension(".spectra")) {
                sawCipher = true;
                expect(bytes.getSize() == cipher.getSize());
            }
        }
        expect(sawCipher);

        ProfileCatalog reloaded(root.folder);
        juce::MemoryBlock storedKey;
        expect(!reloaded.copyKey("amp-1", ProfileCatalog::Kind::Amp, storedKey));
        juce::MemoryBlock storedCipher;
        expect(reloaded.readCipher("amp-1", ProfileCatalog::Kind::Amp, storedCipher));
        expect(storedCipher.getSize() == cipher.getSize());
        const auto* entry = reloaded.find("amp-1", ProfileCatalog::Kind::Amp);
        expect(entry != nullptr);
        if (entry != nullptr) {
            expectEquals(entry->title, juce::String("Clean"));
            expect(entry->cipherOnDisk);
        }

        expect(ProfileCatalog::kindFromName("pedal") == ProfileCatalog::Kind::Pedal);
        expectEquals(ProfileCatalog::nameOf(ProfileCatalog::Kind::Pedal), juce::String("pedal"));
        expect(catalog.storeCipher("ts9", "Screamer", ProfileCatalog::Kind::Pedal, cipher, 0, 0.0f, true, &error), error);
        expect(root.folder.getChildFile("pedal-ts9.spectra").existsAsFile());
        expect(!root.folder.getChildFile("amp-ts9.spectra").existsAsFile());
        const auto index = root.folder.getChildFile("catalog.json").loadFileAsString();
        expect(index.contains("\"pedal\""));
        ProfileCatalog pedalReload(root.folder);
        const auto* pedal = pedalReload.find("ts9", ProfileCatalog::Kind::Pedal);
        expect(pedal != nullptr);
        if (pedal != nullptr) {
            expectEquals(pedal->title, juce::String("Screamer"));
            expectEquals(pedal->badge, juce::String("PEDAL"));
            expect(pedal->cipherOnDisk);
        }
        expect(pedalReload.find("ts9", ProfileCatalog::Kind::Amp) == nullptr);
    }
};

PresetCatalogTests presetCatalogTests;

}  // namespace
}  // namespace profiler_tests
