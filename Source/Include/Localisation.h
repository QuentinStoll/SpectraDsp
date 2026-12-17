#pragma once

#include <JuceHeader.h>

#include <initializer_list>
#include <utility>
#include <vector>

// Langue de l'interface. Les clés de traduction sont les phrases anglaises.
namespace Localisation {

enum class Language {
    English = 1,
    French = 2
};

Language current() noexcept;

// Français si le système est en français, anglais sinon.
Language systemLanguage();

// Le choix enregistré dans les réglages, sinon la langue du système.
Language saved();

void apply(Language language);

// Couples { anglais, français }.
const std::vector<std::pair<const char*, const char*>>& frenchPairs();

// La version française d'un texte, quelle que soit la langue choisie (UTF-8).
const char* frenchText(const char* english);

}  // namespace Localisation

// Texte d'interface dans la langue choisie.
juce::String tr(const char* english);

// Même chose avec des valeurs à placer : {0}, {1}...
juce::String tr(const char* english, std::initializer_list<juce::String> values);

// Pour un texte qui vient d'un tableau (noms d'effets, libellés de potards).
juce::String trText(const juce::String& english);
// Majuscules accents compris : toUpperCase() les ignore selon la locale.
juce::String upperText(const juce::String& text);
