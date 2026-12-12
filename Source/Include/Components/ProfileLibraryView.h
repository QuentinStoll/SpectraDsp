#pragma once

#include <JuceHeader.h>

#include <vector>

class ProfileLibraryView : public juce::Component {
   public:
    static constexpr const char* importWavId = "import-wav-ir";

    struct Card {
        juce::String id;
        juce::String title;
        juce::String author;
        juce::String summary;
        juce::String badge;
        juce::String coverUrl;
        juce::Image image;
        bool spectra = true;
        bool selected = false;
        bool importWav = false;
    };

    ProfileLibraryView();

    static void paintCard(juce::Graphics& g, juce::Rectangle<float> bounds, const Card& card);
    static void loadCover(const juce::String& url, std::function<void(juce::Image)> ready);

    void setCards(std::vector<Card> cards);
    std::function<void(const juce::String& id)> onCardClicked;

    void resized() override;
    void paint(juce::Graphics& g) override;

   private:
    juce::Viewport _viewport;
    juce::Component _row;
    std::vector<std::unique_ptr<juce::Component>> _buttons;
    bool _empty = true;

    void layoutCards();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ProfileLibraryView)
};
