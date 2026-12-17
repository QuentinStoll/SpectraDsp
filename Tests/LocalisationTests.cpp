#include <regex>
#include <set>
#include <string>

#include "Fx/FxCatalog.h"
#include "Localisation.h"
#include "TestRunner.h"

namespace profiler_tests {
namespace {

// Les textes passés à tr() dans les sources, tels qu'ils seront à l'exécution.
std::set<juce::String> translationKeys() {
    static const std::regex call(R"re(\btr\(\s*"((?:[^"\\]|\\.)*)")re");
    static const std::regex choice(R"re(\btr\([^"()]*\?\s*"((?:[^"\\]|\\.)*)"\s*:\s*"((?:[^"\\]|\\.)*)")re");
    std::set<juce::String> keys;

    const auto add = [&keys](const std::string& literal) {
        keys.insert(juce::String::fromUTF8(literal.c_str()).replace("\\\"", "\"").replace("\\n", "\n"));
    };

    for (const auto& entry : juce::RangedDirectoryIterator(juce::File(SPECTRA_SOURCE_DIR), true, "*.cpp;*.h")) {
        const auto file = entry.getFile();
        if (file.getFileName().startsWith("Localisation")) {
            continue;
        }
        const auto text = file.loadFileAsString().toStdString();
        for (std::sregex_iterator it(text.begin(), text.end(), call), end; it != end; ++it) {
            add((*it)[1].str());
        }
        for (std::sregex_iterator it(text.begin(), text.end(), choice), end; it != end; ++it) {
            add((*it)[1].str());
            add((*it)[2].str());
        }
    }
    return keys;
}

class LocalisationUnitTests : public juce::UnitTest {
   public:
    LocalisationUnitTests()
        : juce::UnitTest("Localisation", "Profiler") {}

    void runTest() override {
        runCase("every interface text has a French version", [this] { testCoverage(); });
        runCase("language switch keeps accents and values", [this] { testSwitch(); });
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

    void testCoverage() {
        std::set<juce::String> french;
        for (const auto& [english, translated] : Localisation::frenchPairs()) {
            expect(french.insert(juce::String::fromUTF8(english)).second, juce::String("Duplicate key: ") + english);
            expect(juce::CharPointer_UTF8::isValidString(translated, static_cast<int>(std::strlen(translated))),
                   juce::String("Broken characters for: ") + english);
        }

        const auto keys = translationKeys();
        expect(keys.size() > 200, "The source scan should find the interface texts.");
        for (const auto& key : keys) {
            expect(french.count(key) == 1, "No French text for: " + key);
        }
        for (int index = 0; index < Fx::moduleCount(); ++index) {
            const juce::String description = Fx::moduleAt(index).algorithm;
            expect(french.count(description) == 1, "No French text for: " + description);
        }
    }

    void testSwitch() {
        Localisation::apply(Localisation::Language::French);
        expectEquals(tr("Light"), juce::String::fromUTF8("L\xc3\xa9ger"));
        expectEquals(tr("{0} sounds", {"6"}), juce::String("6 sons"));
        expectEquals(trText("Threshold"), juce::String("Seuil"));
        expectEquals(upperText(juce::String::fromUTF8("Tonalit\xc3\xa9")), juce::String::fromUTF8("TONALIT\xc3\x89"));

        Localisation::apply(Localisation::Language::English);
        expectEquals(tr("Light"), juce::String("Light"));
        expectEquals(tr("By {0}", {"{1}"}), juce::String("By {1}"));
    }
};

LocalisationUnitTests localisationUnitTests;

}  // namespace
}  // namespace profiler_tests
