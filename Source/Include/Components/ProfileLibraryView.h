#pragma once

#include <JuceHeader.h>

#include <functional>

// Dessin d'une carte de la bibliothèque et cache des pochettes.
class ProfileLibraryView {
   public:
    struct Card {
        juce::String id;
        juce::String title;
        juce::String author;
        juce::String summary;
        juce::String badge;
        juce::String coverUrl;
        juce::Image image;
        bool spectra = true;
    };

    static void paintCard(juce::Graphics& g, juce::Rectangle<float> bounds, const Card& card);
    static void loadCover(const juce::String& url, std::function<void(juce::Image)> ready);
};
