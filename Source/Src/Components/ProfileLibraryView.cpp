#include "Components/ProfileLibraryView.h"

#include <functional>
#include <map>
#include <thread>
#include <vector>

#include "Localisation.h"
#include "Stylesheet.h"

namespace {
void drawBadge(juce::Graphics& g, juce::Rectangle<float> bounds, const juce::String& text, juce::Colour colour) {
    g.setColour(juce::Colours::black.withAlpha(0.35f));
    g.fillRoundedRectangle(bounds, 5.0f);
    g.setColour(colour);
    g.drawRoundedRectangle(bounds.reduced(0.5f), 5.0f, 1.2f);
    g.setFont(ProfilerStyle::Fonts::bold(10.0f));
    g.drawFittedText(text, bounds.toNearestInt().reduced(6, 0), juce::Justification::centred, 1);
}

struct CoverCache {
    juce::CriticalSection lock;
    std::map<juce::String, juce::Image> images;
    std::map<juce::String, std::vector<std::function<void(juce::Image)>>> waiting;
};

CoverCache& coverCache() {
    static CoverCache cache;
    return cache;
}

bool remoteCoverUrl(const juce::String& url) {
    return url.startsWith("https://") || url.startsWith("http://");
}
}  // namespace

void ProfileLibraryView::paintCard(juce::Graphics& g, juce::Rectangle<float> area, const Card& card) {
    auto bounds = area.reduced(1.0f);
    g.setColour(juce::Colour(0xff101218));
    g.fillRoundedRectangle(bounds, 12.0f);

    auto art = bounds.removeFromTop(juce::jmax(64.0f, bounds.getHeight() * 0.42f));
    juce::ColourGradient gradient(juce::Colour(0xff2c1452),
                                  art.getTopLeft(),
                                  juce::Colour(0xff6d2454),
                                  art.getBottomRight(),
                                  false);
    juce::Path artPath;
    artPath.addRoundedRectangle(art.getX(), art.getY(), art.getWidth(), art.getHeight(), 12.0f, 12.0f, true, true, false, false);
    g.saveState();
    g.reduceClipRegion(artPath);
    if (card.image.isValid()) {
        g.setColour(juce::Colour(0xff101218));
        g.fillPath(artPath);
        g.drawImage(card.image, art, juce::RectanglePlacement::centred | juce::RectanglePlacement::onlyReduceInSize);
    } else {
        g.setGradientFill(gradient);
        g.fillPath(artPath);
        g.setColour(juce::Colours::white.withAlpha(0.16f));
        g.setFont(ProfilerStyle::Fonts::black(juce::jmin(34.0f, art.getHeight() * 0.42f)));
        g.drawFittedText(tr("PROFILE"), art.toNearestInt(), juce::Justification::centred, 1);
    }
    g.restoreState();

    auto badges = art.reduced(8.0f).removeFromTop(18.0f);
    if (card.spectra) {
        auto spectra = badges.removeFromLeft(62.0f);
        drawBadge(g, spectra, "SPECTRA", juce::Colour(0xffb026ff));
        badges.removeFromLeft(6.0f);
    }
    if (card.badge.isNotEmpty()) {
        const auto badgeWidth = juce::jmin(badges.getWidth(), card.badge.length() * 7.0f + 16.0f);
        drawBadge(g, badges.removeFromLeft(badgeWidth), card.badge, juce::Colour(0xff3dd68c));
    }

    auto text = bounds.reduced(10.0f, 8.0f);
    g.setColour(ProfilerStyle::Colors::text);
    g.setFont(ProfilerStyle::Fonts::bold(13.0f));
    g.drawFittedText(card.title, text.removeFromTop(34).toNearestInt(), juce::Justification::topLeft, 2);

    if (card.author.isNotEmpty()) {
        g.setColour(ProfilerStyle::Colors::accentCyan);
        g.setFont(ProfilerStyle::Fonts::bold(11.0f));
        g.drawFittedText(tr("By {0}", {card.author}), text.removeFromTop(16).toNearestInt(), juce::Justification::centredLeft, 1);
    }

    if (card.summary.isNotEmpty()) {
        text.removeFromTop(2.0f);
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.setFont(ProfilerStyle::Fonts::regular(11.0f));
        g.drawFittedText(card.summary, text.toNearestInt(), juce::Justification::topLeft, 3);
    }

    g.setColour(juce::Colour(0xff2a2c34));
    g.drawRoundedRectangle(area.reduced(1.0f), 12.0f, 1.0f);
}

void ProfileLibraryView::loadCover(const juce::String& url, std::function<void(juce::Image)> ready) {
    const auto trimmed = url.trim();
    if (!remoteCoverUrl(trimmed) || !ready) {
        return;
    }

    auto& cache = coverCache();
    {
        const juce::ScopedLock guard(cache.lock);
        const auto found = cache.images.find(trimmed);
        if (found != cache.images.end()) {
            auto image = found->second;
            juce::MessageManager::callAsync([ready, image]() { ready(image); });
            return;
        }
        const auto first = cache.waiting[trimmed].empty();
        cache.waiting[trimmed].push_back(std::move(ready));
        if (!first) {
            return;
        }
    }

    std::thread([trimmed]() {
        juce::MemoryBlock bytes;
        juce::Image image;
        const auto request = juce::URL::createWithoutParsing(trimmed);
        const auto options = juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress).withConnectionTimeoutMs(15000);
        if (auto stream = request.createInputStream(options)) {
            stream->readIntoMemoryBlock(bytes, 3 * 1024 * 1024);
        }
        if (bytes.getSize() > 32) {
            image = juce::ImageFileFormat::loadFrom(bytes.getData(), bytes.getSize());
        }
        std::vector<std::function<void(juce::Image)>> waiters;
        {
            auto& cache = coverCache();
            const juce::ScopedLock guard(cache.lock);
            if (image.isValid()) {
                cache.images[trimmed] = image;
            }
            waiters.swap(cache.waiting[trimmed]);
            cache.waiting.erase(trimmed);
        }
        juce::MessageManager::callAsync([waiters = std::move(waiters), image]() {
            for (const auto& waiter : waiters) {
                if (waiter) {
                    waiter(image);
                }
            }
        });
    }).detach();
}
