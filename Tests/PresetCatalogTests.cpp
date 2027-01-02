#include <JuceHeader.h>

#include <utility>

#include "KeyVault.h"
#include "PluginProcessor.h"
#include "PresetManager.h"
#include "ProfileCatalog.h"
#include "SoundGroups.h"
#include "SpectraEngine.h"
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
        runCase("preset lifecycle preserves the selected identity", [this] { testPresetLifecycle(); });
        runCase("catalog keeps profiles encrypted", [this] { testCatalogKeepsProfilesEncrypted(); });
        runCase("catalog groups pack sounds", [this] { testCatalogGroupsPackSounds(); });
        runCase("key vault seals a key for this computer", [this] { testKeyVault(); });
        runCase("catalog forgets keys that left the account", [this] { testCatalogForgetsKeys(); });
        runCase("downloaded amp opens again after a restart", [this] { testAmpSurvivesRestart(); });
        runCase("a shared preset travels as one file", [this] { testSharedPresetFile(); });
        runCase("factory presets stay read-only", [this] { testFactoryPresets(); });
        runCase("factory captures survive signing out", [this] { testFactoryCaptures(); });
        runCase("a preset names the captures it misses", [this] { testMissingCaptures(); });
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

    static juce::MemoryBlock makeKey(int value) {
        juce::MemoryBlock key;
        key.setSize(32);
        key.fillWith(static_cast<juce::uint8>(value));
        return key;
    }

    void testKeyVault() {
        const auto key = makeKey(0x5A);
        juce::MemoryBlock sealed;
        expect(KeyVault::seal(key, "amp:one", sealed));
        expect(sealed != key);

        juce::MemoryBlock opened;
        expect(KeyVault::open(sealed, "amp:one", opened));
        expect(opened == key);
        expect(!KeyVault::open(sealed, "amp:two", opened), "A sealed key belongs to one profile.");

        sealed[sealed.getSize() - 1] = static_cast<char>(sealed[sealed.getSize() - 1] ^ 1);
        expect(!KeyVault::open(sealed, "amp:one", opened), "A changed blob is refused.");
        expect(!KeyVault::seal(juce::MemoryBlock(), "amp:one", sealed), "There is nothing to seal.");

        // Une clé emballée et une session sont plus longues qu'une clé brute.
        juce::MemoryBlock longSecret(4000, false);
        juce::Random(7).fillBitsRandomly(longSecret.getData(), longSecret.getSize());
        expect(KeyVault::seal(longSecret, "session", sealed));
        expect(KeyVault::open(sealed, "session", opened));
        expect(opened == longSecret);
    }

    void testCatalogForgetsKeys() {
        auto root = makeTestFolder();
        juce::MemoryBlock cipher;
        cipher.setSize(16);
        cipher.fillWith(0x11);
        juce::MemoryBlock found;
        {
            ProfileCatalog catalog(root.folder);
            for (const auto* id : {"kept", "gone"}) {
                expect(catalog.storeCipher(id, id, ProfileCatalog::Kind::Amp, cipher, 0, 0.0f, false));
                catalog.rememberKey(id, ProfileCatalog::Kind::Amp, makeKey(1));
            }
            expect(catalog.storeCipher("mine", "mine", ProfileCatalog::Kind::Ir, cipher, 0, 0.0f, true));
            catalog.rememberKey("mine", ProfileCatalog::Kind::Ir, makeKey(2));

            ProfileCatalog::Listing listing;
            listing.id = "kept";
            catalog.syncAccount({listing});
        }
        {
            ProfileCatalog catalog(root.folder);
            expect(catalog.copyKey("kept", ProfileCatalog::Kind::Amp, found));
            expect(!catalog.copyKey("gone", ProfileCatalog::Kind::Amp, found), "A removed purchase loses its key.");

            juce::MemoryBlock wrapped(SpectraEngine::kWrappedKeySize, true);
            juce::Random(11).fillBitsRandomly(wrapped.getData(), wrapped.getSize());
            catalog.rememberKey("kept", ProfileCatalog::Kind::Amp, wrapped);
            ProfileCatalog reloaded(root.folder);
            expect(reloaded.copyKey("kept", ProfileCatalog::Kind::Amp, found));
            expect(found == wrapped, "A wrapped key survives a restart too.");
            catalog.forgetAccountKeys();
            expect(!catalog.copyKey("kept", ProfileCatalog::Kind::Amp, found), "Signing out drops account keys.");
        }
        ProfileCatalog catalog(root.folder);
        expect(!catalog.copyKey("kept", ProfileCatalog::Kind::Amp, found));
        expect(catalog.copyKey("mine", ProfileCatalog::Kind::Ir, found), "A capture made here keeps its key.");
    }

    // Scelle un petit modèle avec le moteur, le range, puis l'ouvre avec un processeur neuf.
    void testAmpSurvivesRestart() {
        const auto path = juce::SystemStats::getEnvironmentVariable("SPECTRA_DSP_PATH", {});
        juce::DynamicLibrary library;
        if (path.isEmpty()) {
            expect(true, "No Spectra engine here.");
            return;
        }
        expect(library.open(path), "The engine given by SPECTRA_DSP_PATH should load.");
        struct Buffer {
            uint8_t* data;
            size_t size;
        };
        const auto unlock = reinterpret_cast<int (*)(const char*)>(library.getFunction("spectra_session_unlock"));
        const auto seal = reinterpret_cast<int (*)(const uint8_t*, size_t, uint8_t*, size_t, Buffer*)>(
            library.getFunction("spectra_model_seal"));
        const auto release = reinterpret_cast<void (*)(Buffer*)>(library.getFunction("spectra_buffer_free"));
        expect(unlock != nullptr && seal != nullptr && release != nullptr);
        if (unlock == nullptr || seal == nullptr || release == nullptr) {
            return;
        }

        const juce::String model{
            R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[1.0],"sample_rate":48000})"};
        juce::MemoryBlock key;
        key.setSize(32);
        Buffer sealed{};
        expectEquals(unlock("test"), 0);
        expectEquals(seal(reinterpret_cast<const uint8_t*>(model.toRawUTF8()), model.getNumBytesAsUTF8(),
                          static_cast<uint8_t*>(key.getData()), key.getSize(), &sealed),
                     0);
        const juce::MemoryBlock cipher(sealed.data, sealed.size);
        release(&sealed);

        const auto id = "restart-" + juce::Uuid().toDashedString();
        juce::String error;
        {
            ProfilerAudioProcessor processor;
            expect(processor.storeEncryptedProfile(ProfileCatalog::Kind::Amp, id, "Restart", cipher, key, 0, 0.0f, false,
                                                   &error),
                   error);
        }
        ProfilerAudioProcessor processor;
        processor.unlockSpectraSession("test");
        expect(processor.loadCatalogProfile(ProfileCatalog::Kind::Amp, id, &error), "Opens without a download: " + error);
        processor.getProfileCatalog().remove(id, ProfileCatalog::Kind::Amp);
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
        if (groups.size() != 2) {
            return;
        }
        const auto& pack = groups.front();
        expectEquals(pack.title, juce::String("Modern Cut"));
        expectEquals(static_cast<int>(pack.sounds.size()), 4);
        if (pack.sounds.size() != 4) {
            return;
        }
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
        if (grid.rows.size() != 2 || grid.rows[0].cells.size() < 3 || grid.rows[1].cells.size() < 4) {
            expect(false, "The grid must contain the expected gain columns.");
            return;
        }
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
        expectEquals(SoundGroups::clockLabel(0.0f), juce::String("12:00"));
        expectEquals(SoundGroups::clockLabel(-3.0f), juce::String("9:00"));
        expectEquals(SoundGroups::clockLabel(2.5f), juce::String("2:30"));
    }

    void testPresetLifecycle() {
        auto root = makeTestFolder();
        const auto folder = root.folder.getChildFile("presets");
        PresetManager manager(folder);
        juce::String error;
        Preset preset;
        preset.name = "Clean";
        expect(manager.savePreset(preset, &error), error);
        manager.setCurrentPresetId(preset.id);
        manager.setCurrentPresetId("unknown");
        expectEquals(manager.getCurrentId(), preset.id);
        expect(!manager.renamePreset(-1, "New", &error));
        expect(!manager.renamePreset(0, "  ", &error));
        expect(!manager.deletePreset(1, &error));
        expect(!manager.duplicatePreset(1, nullptr, &error));
        expect(!manager.exportPreset(-1, root.folder.getChildFile("export.spectrapreset"), &error));
        expect(!manager.importPresetFile(root.folder.getChildFile("absent.spectrapreset"), nullptr, &error));
        expect(!manager.importPresetText(R"({"format":"spectrapreset","version":99})", {}, {}, nullptr, &error));
        expect(manager.duplicatePreset(0, nullptr, &error), error);
        expect(manager.duplicatePreset(manager.indexOfId(preset.id), nullptr, &error), error);
        expect(manager.getNames().contains("Clean copy 2"));
        expect(!manager.renamePreset(manager.getCurrentIndex(), " CLEAN COPY ", &error));
        expect(manager.renamePreset(manager.getCurrentIndex(), " Lead ", &error), error);
        expectEquals(manager.getCurrentId(), preset.id);
        PresetManager reloaded(folder);
        expectEquals(reloaded.getCurrentId(), preset.id);
        expect(reloaded.getNames().contains("Lead"));
        expect(reloaded.deletePreset(reloaded.getCurrentIndex(), &error), error);
        expect(reloaded.getCurrentId().isEmpty());
        expectEquals(reloaded.getUserCount(), 2);
        PresetManager afterRemoval(folder);
        expectEquals(afterRemoval.getCurrentIndex(), -1);
        expect(!preset.file.existsAsFile());
    }

    void testSharedPresetFile() {
        auto root = makeTestFolder();
        PresetManager manager(root.folder.getChildFile("presets"));
        Preset preset;
        preset.name = "Crunch";
        preset.parameters.set("master", 70.0);
        preset.ampProfileId = "amp-1";
        preset.blockPrograms = "a~5~1~0~1~0~0~amp-2;c~7~1~80~ir-9;p~3~1~4~65~0~0~pedal-4";
        preset.author = "Quentin";
        preset.description = "Rythmique metal, micros actifs.";
        preset.tags = juce::StringArray{"metal", "rhythm"};
        preset.captures = {{"amp-2", "amp", "5150 Lead"}};
        juce::String error;
        expect(manager.savePreset(preset, &error), error);

        const auto required = PresetManager::referencedCaptures(preset);
        expectEquals(static_cast<int>(required.size()), 4);
        if (required.size() != 4) {
            return;
        }
        expectEquals(required[0].id, juce::String("amp-2"));
        expectEquals(required[1].kind, juce::String("ir"));
        expectEquals(required[2].kind, juce::String("pedal"));
        expectEquals(required[3].id, juce::String("amp-1"));

        const auto exported = root.folder.getChildFile("Crunch.spectrapreset");
        expect(manager.exportPreset(0, exported, &error), error);
        const auto text = exported.loadFileAsString();
        expect(text.contains("\"author\""));
        expect(text.contains("5150 Lead"));
        expect(!text.contains("\"source\""), "A shared file says nothing about where it was kept.");

        juce::String newId;
        expect(manager.importPresetFile(exported, &newId, &error), error);
        expectEquals(manager.getUserCount(), 2);
        const auto* imported = manager.getPreset(manager.indexOfId(newId));
        expect(imported != nullptr);
        if (imported == nullptr) {
            return;
        }
        expectEquals(imported->name, juce::String("Crunch (2)"));
        expectEquals(imported->description, preset.description);
        expect(imported->tags.contains("metal"));
        expectEquals(static_cast<double>(imported->parameters["master"]), 70.0);

        // Le même preset du marketplace repris deux fois met à jour la première copie.
        expect(manager.importPresetText(text, "marketplace", "site-1", &newId, &error), error);
        const auto firstId = newId;
        expect(manager.importPresetText(text.replace("Rythmique", "Lead"), "marketplace", "site-1", &newId, &error), error);
        expectEquals(newId, firstId);
        expectEquals(manager.getUserCount(), 3);
        const auto* updated = manager.getPreset(manager.indexOfId(newId));
        expect(updated != nullptr && updated->description.startsWith("Lead"));

        expect(!manager.importPresetText("{\"format\":\"other\"}", {}, {}, nullptr, &error));
        expect(!manager.importPresetText(R"({"format":"spectrapreset","chainLayoutLow":1e30})", {}, {}, nullptr, &error));
        expect(manager.importPresetText(R"({"format":"spectrapreset","parameters":{"gain":1e100}})", {}, {}, &newId, &error));
        expect(!manager.getPreset(manager.indexOfId(newId))->parameters.contains("gain"));
        expect(error.isNotEmpty());
        // Une valeur qui n'est pas un nombre n'entre pas dans les réglages.
        const auto hostile = text.replace("\"master\": 70.0", "\"master\": \"rm -rf\"").replace("\"master\":70.0", "\"master\":\"x\"");
        expect(manager.importPresetText(hostile, {}, {}, &newId, &error), error);
        const auto* sanitised = manager.getPreset(manager.indexOfId(newId));
        expect(sanitised != nullptr && !sanitised->parameters.contains("master"));
    }

    void testFactoryPresets() {
        auto root = makeTestFolder();
        PresetManager manager(root.folder.getChildFile("presets"));
        Preset mine;
        mine.name = "Clean";
        juce::String error;
        expect(manager.savePreset(mine, &error), error);

        Preset shared;
        shared.name = "Clean";
        shared.ampProfileId = "factory-amp";
        const auto document = manager.toSharedText(shared);
        Preset second;
        second.name = "Ambient";
        const auto other = manager.toSharedText(second);
        expectEquals(manager.installFactoryPresets({{"b-2", other}, {"a-1", document}, {"bad/../id", "not json"}}), 2);
        expectEquals(manager.getCount(), 3);
        expectEquals(manager.getUserCount(), 1);
        const auto* user = manager.getPreset(0);
        const auto* ambient = manager.getPreset(1);
        const auto* factory = manager.getPreset(2);
        if (user == nullptr || ambient == nullptr || factory == nullptr) {
            expect(false, "The user preset and both factory presets must be available.");
            return;
        }
        expectEquals(user->name, juce::String("Clean"));
        expect(!user->readOnly);
        expectEquals(ambient->name, juce::String("Ambient"), "Factory presets keep the order the site gave.");
        expect(factory->readOnly);
        expectEquals(factory->id, juce::String("factory-a-1"));
        auto copy = *factory;

        expect(!manager.renamePreset(2, "Other", &error));
        expect(!manager.deletePreset(2, &error));
        expect(!manager.savePreset(copy, &error), "A factory preset is never written over.");

        juce::String copyId;
        expect(manager.duplicatePreset(2, &copyId, &error), error);
        const auto* taken = manager.getPreset(manager.indexOfId(copyId));
        expect(taken != nullptr && !taken->readOnly);
        if (taken == nullptr) {
            return;
        }
        expectEquals(taken->name, juce::String("Clean copy"), "The user's own Clean keeps its name.");
        expect(taken->sourceKind.isEmpty());

        PresetManager reloaded(root.folder.getChildFile("presets"));
        expectEquals(reloaded.getCount(), 4);
        expectEquals(reloaded.factoryIds().size(), 2);

        // Une nouvelle liste remplace l'ancienne.
        expectEquals(manager.installFactoryPresets({{"a-1", document}}), 1);
        expectEquals(manager.factoryIds().size(), 1);
        expectEquals(manager.getUserCount(), 2);
    }

    void testFactoryCaptures() {
        auto root = makeTestFolder();
        juce::MemoryBlock cipher;
        cipher.setSize(16);
        cipher.fillWith(0x22);
        juce::MemoryBlock found;
        {
            ProfileCatalog catalog(root.folder);
            expect(catalog.needsFactoryDownload("free-amp", ProfileCatalog::Kind::Amp));
            expect(catalog.storeCipher("free-amp", "Free amp", ProfileCatalog::Kind::Amp, cipher, 0, 0.0f, false, nullptr, true));
            expect(catalog.needsFactoryDownload("free-amp", ProfileCatalog::Kind::Amp), "A cipher without its key is not ready.");
            catalog.rememberKey("free-amp", ProfileCatalog::Kind::Amp, makeKey(3));
            expect(!catalog.needsFactoryDownload("free-amp", ProfileCatalog::Kind::Amp));
            catalog.syncAccount({});
            catalog.forgetAccountKeys();
        }
        ProfileCatalog catalog(root.folder);
        const auto* entry = catalog.find("free-amp", ProfileCatalog::Kind::Amp);
        expect(entry != nullptr && entry->factory, "Factory content is not part of the account.");
        expect(catalog.copyKey("free-amp", ProfileCatalog::Kind::Amp, found), "Signing out keeps factory keys.");
    }

    void testMissingCaptures() {
        auto root = makeTestFolder();
        auto profiles = root.folder.getChildFile("profiles");
        auto settings = root.folder.getChildFile("settings.json");
        auto presets = root.folder.getChildFile("presets");
        auto catalogFolder = root.folder.getChildFile("catalog");
        expect(profiles.createDirectory().wasOk());
        expect(presets.createDirectory().wasOk());
        expect(catalogFolder.createDirectory().wasOk());
        ProfilerAudioProcessor processor(profiles, settings, presets, catalogFolder);

        Preset preset;
        preset.name = "Needs amp";
        preset.ampProfileId = "absent-amp";
        preset.captures = {{"absent-amp", "amp", "JCM 800"}};
        juce::String error;
        expect(processor.getPresetManager().savePreset(preset, &error), error);
        expect(processor.missingCaptures(preset).size() == 1);

        expect(processor.applyPreset(processor.getPresetManager().indexOfId(preset.id), &error));
        expect(error.contains("JCM 800"), error);

        processor.clearAllChainBlocks();
        processor.placeChainStage(SignalChain::Stage::Amp, 5);
        processor.placeChainStage(SignalChain::Stage::ReverbPlate, 6);
        const auto annotated = processor.annotatePreset(processor.getPresetManager().getPreset(0) != nullptr
                                                            ? *processor.getPresetManager().getPreset(0)
                                                            : preset);
        expect(annotated.captures.size() == 1 && annotated.captures[0].title == "JCM 800",
               "A title known from the file is kept when the capture is not here.");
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
        if (master == nullptr) {
            return;
        }
        master->setValueNotifyingHost(master->convertTo0to1(82.0f));
        auto* rate = processor._apvts.getParameter("ensRate");
        rate->setValueNotifyingHost(0.0f);
        processor.clearAllChainBlocks();
        processor.placeChainStage(SignalChain::Stage::Pedal, 3);
        processor.placeChainStage(SignalChain::Stage::Amp, 5);

        juce::String error;
        expect(processor.saveCurrentPreset("Heavy", &error), error);

        master->setValueNotifyingHost(master->convertTo0to1(10.0f));
        rate->setValueNotifyingHost(1.0f);
        processor.resetChainLayout();

        expect(processor.applyPreset(0, &error), error);
        expectWithinAbsoluteError(master->convertFrom0to1(master->getValue()), 82.0f, 0.01f);
        expectEquals(rate->getValue(), 0.0f);

        const auto layout = processor.getChainLayout();
        expect(layout.atSlot(3) == SignalChain::Stage::Pedal);
        expect(layout.atSlot(5) == SignalChain::Stage::Amp);
        expect(layout.slotFor(SignalChain::Stage::Cab) < 0);

        constexpr char model[] =
            R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[0.5],"sample_rate":48000})";
        expect(processor.loadAmpFromMemory(model, sizeof(model) - 1));
        expect(processor.isAmpLoadedAt(5));
        auto broken = *processor.getPresetManager().getPreset(0);
        broken.blockPrograms = "a~5~1~3~1~0~0~broken-amp";
        juce::MemoryBlock cipher(16, true);
        expect(processor.getProfileCatalog().storeCipher("broken-amp", "Broken", ProfileCatalog::Kind::Amp,
                                                         cipher, 0, 0.0f, false));
        expect(processor.getPresetManager().savePreset(broken, &error), error);
        expect(processor.missingCaptures(broken).empty());
        expect(processor.applyPreset(0, &error));
        expect(error.isNotEmpty(), "An unreadable capture must produce a warning.");
        expect(!processor.isAmpLoadedAt(5), "The failed block must not play the previous amp.");
        expectEquals(processor.getActiveAmpProfileId(), juce::String("broken-amp"),
                     "The reference must survive so the preset can be repaired.");

        if (!processor.isSpectraLoaded()) {
            expect(error.containsIgnoreCase("engine"), error);
        }

        const auto files = presets.findChildFiles(juce::File::findFiles, false, "*.spectrapreset");
        if (files.isEmpty()) {
            expect(false, "Saving the chain must create a preset file.");
            return;
        }
        const auto savedFile = files[0];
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
        key.fillWith(0xAB);

        juce::String error;
        expect(catalog.storeCipher("amp-1", "Clean", ProfileCatalog::Kind::Amp, cipher, 1, 40.0f, false, &error), error);
        catalog.rememberKey("amp-1", ProfileCatalog::Kind::Amp, key);

        const auto files = root.folder.findChildFiles(juce::File::findFiles, true, "*");
        expect(files.size() >= 2);
        bool sawCipher = false;
        for (const auto& file : files) {
            expect(file.getFileExtension() == ".spectra" || file.getFileName() == "catalog.json" ||
                   file.getFileName() == "keys.vault");
            // La clé n'apparaît en clair dans aucun fichier.
            expect(!file.loadFileAsString().contains(key.toBase64Encoding()));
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
        expect(reloaded.copyKey("amp-1", ProfileCatalog::Kind::Amp, storedKey), "The key survives a restart.");
        expect(storedKey == key);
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
