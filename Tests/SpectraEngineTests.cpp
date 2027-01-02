#include <JuceHeader.h>

#include "PluginProcessor.h"
#include "SpectraEngine.h"
#include "TestRunner.h"

namespace {
juce::MemoryBlock makeSilentWav() {
    std::unique_ptr<juce::OutputStream> stream = std::make_unique<juce::MemoryOutputStream>();
    auto* rawStream = static_cast<juce::MemoryOutputStream*>(stream.get());
    juce::WavAudioFormat format;
    auto writer = format.createWriterFor(stream, juce::AudioFormatWriterOptions{}.withSampleRate(44100.0));
    if (writer == nullptr) {
        return {};
    }

    juce::AudioBuffer<float> samples(1, 8);
    samples.clear();
    const auto wrote = writer->writeFromAudioSampleBuffer(samples, 0, samples.getNumSamples());
    writer->flush();
    auto block = rawStream->getMemoryBlock();
    writer.reset();
    if (!wrote) {
        return {};
    }
    return block;
}
}  // namespace

class SpectraEngineTests : public juce::UnitTest {
   public:
    SpectraEngineTests()
        : juce::UnitTest("SpectraEngine", "Profiler") {}

    void runTest() override {
        runCase("spectra engine runtime contract", [this] { testRuntime(); });
        runCase("spectra engine IR capture", [this] { testIrCapture(); });
        runCase("spectra engine clears stale output", [this] { testUnavailable(); });
        runCase("spectra engine decrypts only after unlock", [this] { testSession(); });
        runCase("protected assets load from memory", [this] { testAssets(); });
    }

   private:
    template <typename Function>
    void runCase(const juce::String& caseName, Function&& function) {
        if (profiler_tests::requestedTestCase.isNotEmpty() && profiler_tests::requestedTestCase != caseName) {
            return;
        }
        beginTest(caseName);
        function();
    }

    void testRuntime() {
        SpectraEngine engine;
        expect(!engine.open(juce::File(SpectraEngineWrongAbi_PATH)));
        expect(!engine.isLoaded());
        expectEquals(engine.abiVersion(), 0);
        const auto fixture = juce::File(SpectraEngineFixture_PATH);
        if (!expectLoads(engine, fixture)) {
            return;
        }
        expect(engine.open(fixture));
        expectEquals(engine.abiVersion(), 2);
        expect(engine.canOpenModel());
        expectEquals(engine.deviceId(), juce::String::repeatedString("42", 32));
        const uint8_t bytes[] = {1, 2, 3};
        juce::MemoryBlock plain;
        expect(!engine.unlock({}));
        expect(!engine.decryptModel(bytes, sizeof(bytes), plain));
        expect(engine.unlock("session"));
        expect(!engine.decryptIr(nullptr, sizeof(bytes), plain));
        expect(!engine.decryptModel(bytes, 0, plain));
        expect(engine.decryptModel(bytes, sizeof(bytes), plain));
        expect(plain.matches(bytes, sizeof(bytes)));
        expect(engine.decryptIr(bytes, sizeof(bytes), plain));
        expect(plain.matches(bytes, sizeof(bytes)));
        engine.lock();
        expect(!engine.decryptIr(bytes, sizeof(bytes), plain));
        expect(plain.isEmpty());

        const std::array<uint8_t, SpectraEngine::kRawKeySize> key{};
        expect(engine.openModel(key.data(), key.size(), bytes, sizeof(bytes), plain));
        expect(plain.matches(bytes, sizeof(bytes)));
        expect(!engine.openModel(key.data(), 1, bytes, sizeof(bytes), plain));
        expect(plain.isEmpty());
        expect(!engine.openModel(nullptr, key.size(), bytes, sizeof(bytes), plain));
        expect(!engine.openModel(key.data(), key.size(), nullptr, sizeof(bytes), plain));
        engine.close();
        expect(!engine.canOpenModel());
        expect(engine.deviceId().isEmpty());
        expectEquals(engine.abiVersion(), 0);
        expect(engine.open(fixture));
    }

    bool expectLoads(SpectraEngine& engine, const juce::File& fixture) {
        const bool loaded = engine.open(fixture);
        expect(loaded, "The ABI test fixture should load.");
        return loaded;
    }

    void testIrCapture() {
        SpectraEngine engine;
        if (!expectLoads(engine, juce::File(SpectraEngineFixture_PATH))) {
            return;
        }
        std::vector<float> sweep;
        size_t frames = 0;
        expect(engine.prepareIrSweep(48000.0, sweep, frames));
        expectEquals(static_cast<int>(sweep.size()), 2);
        if (sweep.size() == 2) {
            expectWithinAbsoluteError(sweep[0], 1.0f, 0.00001f);
            expectWithinAbsoluteError(sweep[1], -1.0f, 0.00001f);
        }
        expect(frames == 4);
        expect(!engine.prepareIrSweep(44100.0, sweep, frames));
        expect(sweep.empty() && frames == 0);
        expect(!engine.prepareIrSweep(0.0, sweep, frames));
        const float samples[] = {1.0f, 0.0f, 0.0f, 0.0f};
        std::array<uint8_t, 32> key{};
        juce::MemoryBlock sealed;
        juce::MemoryBlock plain;
        expect(!engine.sealIr(nullptr, 4, 48000.0, key, sealed));
        expect(!engine.sealIr(samples, 0, 48000.0, key, sealed));
        expect(engine.sealIr(samples, 4, 48000.0, key, sealed));
        expect(engine.openIr(key.data(), key.size(), sealed.getData(), sealed.getSize(), plain));
        expect(plain.matches(samples, sizeof(samples)));
        expect(!engine.openIr(key.data(), 1, sealed.getData(), sealed.getSize(), plain));
        expect(plain.isEmpty());
        expect(!engine.openIr(key.data(), key.size(), sealed.getData(), 0, plain));
        expect(!engine.sealIr(samples, 4, 44100.0, key, sealed));
        expect(sealed.isEmpty());
        expect(key == std::array<uint8_t, 32>{});
    }

    void testUnavailable() {
        SpectraEngine engine;
        const uint8_t bytes[] = {1, 2, 3};
        juce::MemoryBlock plain(bytes, sizeof(bytes));
        expect(!engine.decryptModel(bytes, sizeof(bytes), plain));
        expect(plain.isEmpty());
        plain.replaceAll(bytes, sizeof(bytes));
        expect(!engine.decryptIr(bytes, sizeof(bytes), plain));
        expect(plain.isEmpty());
        std::vector<float> sweep{1.0f};
        size_t frames = 1;
        expect(!engine.prepareIrSweep(48000.0, sweep, frames));
        expect(sweep.empty() && frames == 0);
        expect(!engine.unlock("session"));
        engine.lock();
    }

    void testSession() {
        SpectraEngine engine;
        const auto loaded = engine.open();
        const char cipher[] = {'a', 'm', 'p'};
        juce::MemoryBlock plain;

        if (!loaded) {
            expect(!engine.isLoaded(), "Missing library stays unloaded.");
            expect(!engine.decryptModel(cipher, sizeof(cipher), plain), "Decrypt fails without the library.");
            expect(plain.isEmpty(), "No plaintext is produced without the library.");
        } else {
            expectEquals(engine.abiVersion(), 2);
            expect(!engine.unlock({}), "Empty token is rejected.");
            expect(!engine.decryptModel(cipher, sizeof(cipher), plain), "Decrypt waits for a session.");
            expect(engine.unlock("session"), "Session unlocks.");
            expect(engine.decryptModel(cipher, sizeof(cipher), plain), "Model decrypts in memory.");
            expect(plain.getSize() > 0, "Decrypt returns a buffer.");
            engine.lock();
            expect(!engine.decryptIr(cipher, sizeof(cipher), plain), "Lock closes decryption.");
        }
    }

    void testAssets() {
        ProfilerAudioProcessor processor;
        const char junk[] = {'n', 'o', 'p', 'e'};
        expect(!processor.loadAmpFromMemory(nullptr, 0), "Empty model is rejected.");
        expect(!processor.loadAmpFromMemory(junk, sizeof(junk)), "Invalid model JSON is rejected.");
        expect(!processor.isAmpFileLoaded(), "A rejected model does not publish a file.");
        expect(!processor.loadIrFromMemory(nullptr, 0), "Empty IR is rejected.");

        const auto wav = makeSilentWav();
        expect(wav.getSize() > 0, "Test wav should be written.");
        expect(processor.loadIrFromMemory(wav.getData(), wav.getSize()), "IR loads from memory.");
        expect(processor.isIRLoaded(), "In-memory IR is active.");
        expect(processor.getCurrentIRFile() == juce::File{}, "In-memory IR has no plaintext path.");

        if (!processor.isSpectraLoaded()) {
            expect(!processor.loadProtectedAmp(junk, sizeof(junk)), "Protected amp needs the library.");
            expect(!processor.loadProtectedIr(wav.getData(), wav.getSize()), "Protected IR needs the library.");
            return;
        }

        expect(!processor.loadProtectedAmp(junk, sizeof(junk)), "Protected amp waits for a session.");
        expect(processor.unlockSpectraSession("session"), "Processor session unlocks.");
        expect(!processor.loadProtectedAmp(junk, sizeof(junk)), "Protected junk is not a model.");
        expect(!processor.isAmpFileLoaded(), "Protected load does not invent a file path.");
        expect(processor.loadProtectedIr(wav.getData(), wav.getSize()), "Protected IR decrypts into the convolver.");
        expect(processor.isIRLoaded(), "Protected IR is active.");
        expect(processor.getCurrentIRFile() == juce::File{}, "Protected IR is not stored as a wav path.");
        processor.lockSpectraSession();
    }
};

static SpectraEngineTests spectraEngineTests;
