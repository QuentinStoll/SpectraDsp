#include "Localisation.h"

#include <atomic>
#include <cstring>

#include "UiSettings.h"

namespace {
std::atomic<int> activeLanguage{static_cast<int>(Localisation::Language::English)};

juce::String quoted(const char* text) {
    return "\"" + juce::String::fromUTF8(text).replace("\"", "\\\"").replace("\n", "\\n") + "\"";
}

juce::String frenchFile() {
    juce::String file{"language: French\ncountries: fr be ch ca\n\n"};
    for (const auto& [english, french] : Localisation::frenchPairs()) {
        file << quoted(english) << " = " << quoted(french) << "\n";
    }
    return file;
}
}  // namespace

namespace Localisation {

Language current() noexcept {
    return static_cast<Language>(activeLanguage.load());
}

Language systemLanguage() {
    return juce::SystemStats::getUserLanguage().startsWithIgnoreCase("fr") ? Language::French : Language::English;
}

Language saved() {
    const auto setting = UiSettings::loadLanguageSetting();
    return setting == 0 ? systemLanguage() : static_cast<Language>(setting);
}

void apply(Language language) {
    activeLanguage.store(static_cast<int>(language));
    juce::LocalisedStrings::setCurrentMappings(language == Language::French
                                                   ? new juce::LocalisedStrings(frenchFile(), false)
                                                   : nullptr);
}

const char* frenchText(const char* english) {
    for (const auto& [key, french] : frenchPairs()) {
        if (std::strcmp(key, english) == 0) {
            return french;
        }
    }
    return english;
}

}  // namespace Localisation

juce::String tr(const char* english) {
    return juce::translate(juce::CharPointer_UTF8(english));
}

juce::String trText(const juce::String& english) {
    return english.isEmpty() ? english : juce::translate(english);
}

juce::String upperText(const juce::String& text) {
    static const juce::String lower = juce::String::fromUTF8("àâäçéèêëîïôöùûü");
    static const juce::String upper = juce::String::fromUTF8("ÀÂÄÇÉÈÊËÎÏÔÖÙÛÜ");
    return text.replaceCharacters(lower, upper).toUpperCase();
}

juce::String tr(const char* english, std::initializer_list<juce::String> values) {
    const auto pattern = tr(english);
    juce::String text;
    int from = 0;
    // Un seul passage : une valeur qui contient « {1} » reste telle quelle.
    for (int open = pattern.indexOfChar('{'); open >= 0; open = pattern.indexOfChar(open + 1, '{')) {
        const auto close = pattern.indexOfChar(open + 1, '}');
        if (close != open + 2) {
            continue;
        }
        const auto index = static_cast<int>(pattern[open + 1] - '0');
        if (index < 0 || index >= static_cast<int>(values.size())) {
            continue;
        }
        text << pattern.substring(from, open) << *(values.begin() + index);
        from = close + 1;
    }
    text << pattern.substring(from);
    return text;
}
