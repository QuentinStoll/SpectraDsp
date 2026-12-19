#include "Components/TunerDisplay.h"

#include <cmath>

#include "Localisation.h"
#include "Stylesheet.h"

namespace {
const juce::Colour kInTune = juce::Colour(0xff34D399);
const juce::Colour kOff = ProfilerStyle::Colors::accent;
const juce::Colour kIdle = ProfilerStyle::Colors::lighterGrey;

juce::Colour centsColour(float cents) {
    const float off = std::abs(cents);
    if (off <= TunerDisplay::kInTuneCents) {
        return kInTune;
    }
    // From amber near the target to orange far from it.
    return juce::Colour(0xffF59E0B).interpolatedWith(kOff, juce::jlimit(0.0f, 1.0f, (off - 1.0f) / 15.0f));
}

void drawArrow(juce::Graphics& g, juce::Rectangle<float> box, bool pointsRight, juce::Colour colour) {
    juce::Path path;
    const auto c = box.getCentre();
    const float w = box.getWidth() * 0.5f;
    const float h = box.getHeight() * 0.5f;
    if (pointsRight) {
        path.addTriangle(c.x - w, c.y - h, c.x - w, c.y + h, c.x + w, c.y);
    } else {
        path.addTriangle(c.x + w, c.y - h, c.x + w, c.y + h, c.x - w, c.y);
    }
    g.setColour(colour);
    g.fillPath(path);
}
}  // namespace

juce::String TunerDisplay::noteName(int midi) {
    static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    if (midi < 0) {
        return "--";
    }
    return names[midi % 12];
}

void TunerDisplay::setSnapshot(const Fx::TunerSnapshot& snapshot) {
    _snapshot = snapshot;
    repaint();
}

void TunerDisplay::paint(juce::Graphics& g) {
    auto area = getLocalBounds().toFloat();
    g.setColour(juce::Colours::black);
    g.fillRect(area);
    ProfilerStyle::Surfaces::fillPanel(g, area.reduced(0.5f));
    area = area.reduced(juce::jmax(8.0f, area.getHeight() * 0.04f));
    paintHeader(g, area.removeFromTop(juce::jmax(16.0f, area.getHeight() * 0.09f)));
    if (_snapshot.mode == 1) {
        paintPoly(g, area);
    } else {
        paintMono(g, area);
    }
}

void TunerDisplay::paintHeader(juce::Graphics& g, juce::Rectangle<float> area) const {
    const float text = juce::jlimit(10.0f, 18.0f, area.getHeight() * 0.8f);
    g.setFont(ProfilerStyle::Fonts::medium(text));
    g.setColour(ProfilerStyle::Colors::textMuted);
    g.drawText("A4 = " + juce::String(_snapshot.reference, std::abs(_snapshot.reference - std::round(_snapshot.reference)) > 0.05f ? 1 : 0) + " Hz",
               area, juce::Justification::centredLeft);
    if (_snapshot.muted) {
        const auto label = tr("MUTED");
        const float width = text * 6.5f;
        auto badge = area.removeFromRight(width).withSizeKeepingCentre(width, text * 1.5f);
        g.setColour(juce::Colour(0xffE11D48));
        g.fillRoundedRectangle(badge, 4.0f);
        g.setColour(juce::Colours::white);
        g.setFont(ProfilerStyle::Fonts::bold(text * 0.9f));
        g.drawText(label, badge, juce::Justification::centred);
    } else if (_snapshot.levelDb < -62.0f) {
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText(tr("Play one string"), area, juce::Justification::centredRight);
    }
}

void TunerDisplay::paintMono(juce::Graphics& g, juce::Rectangle<float> area) const {
    const bool active = _snapshot.count > 0;
    const float cents = active ? _snapshot.cents[0] : 0.0f;
    const bool held = _snapshot.held;
    const auto colour = !active ? kIdle : centsColour(cents).withMultipliedAlpha(held ? 0.45f : 1.0f);

    // Note name: as tall as the space allows, with the octave beside it.
    auto noteArea = area.removeFromTop(area.getHeight() * 0.58f);
    // Orbitron capitals fill about 70 % of the font height, so the font is set taller than the box.
    const float noteHeight = juce::jmin(noteArea.getHeight() * 1.35f, noteArea.getWidth() * 0.34f);
    const auto name = active ? noteName(_snapshot.midi[0]) : juce::String("--");
    const auto noteFont = ProfilerStyle::Fonts::black(noteHeight);
    const float nameWidth = juce::GlyphArrangement::getStringWidth(noteFont, name);
    auto nameBox = noteArea.withSizeKeepingCentre(nameWidth + noteHeight * 0.2f, noteArea.getHeight());
    g.setColour(active ? (std::abs(cents) <= kInTuneCents ? kInTune : ProfilerStyle::Colors::text).withMultipliedAlpha(held ? 0.45f : 1.0f)
                       : kIdle);
    g.setFont(noteFont);
    g.drawText(name, nameBox, juce::Justification::centred);
    if (active) {
        g.setFont(ProfilerStyle::Fonts::bold(noteHeight * 0.3f));
        g.setColour(ProfilerStyle::Colors::textMuted.withMultipliedAlpha(held ? 0.6f : 1.0f));
        g.drawText(juce::String(_snapshot.midi[0] / 12 - 1), nameBox.withX(nameBox.getRight()).withWidth(noteHeight * 0.4f),
                   juce::Justification::bottomLeft);
    }
    // Flat and sharp arrows light on the side the string must move away from.
    const float arrow = noteArea.getHeight() * 0.42f;
    const float gap = noteArea.getHeight() * 0.55f;
    drawArrow(g, juce::Rectangle<float>(arrow, arrow).withCentre({nameBox.getX() - gap, nameBox.getCentreY()}), true,
              active && cents < -kInTuneCents ? colour : kIdle.withAlpha(0.5f));
    drawArrow(g, juce::Rectangle<float>(arrow, arrow).withCentre({nameBox.getRight() + gap + noteHeight * 0.25f, nameBox.getCentreY()}), false,
              active && cents > kInTuneCents ? colour : kIdle.withAlpha(0.5f));

    area.removeFromTop(area.getHeight() * 0.04f);
    paintMeter(g, area.removeFromTop(area.getHeight() * 0.5f), cents, active && !held);
    area.removeFromTop(area.getHeight() * 0.1f);
    auto strobe = area.removeFromTop(area.getHeight() * 0.38f);
    paintStrobe(g, strobe, active && !held);
    area.removeFromTop(area.getHeight() * 0.1f);

    const float text = juce::jlimit(10.0f, 40.0f, area.getHeight() * 0.6f);
    g.setFont(ProfilerStyle::Fonts::medium(text));
    if (active) {
        g.setColour(colour);
        g.drawText((cents > 0.0f ? "+" : "") + juce::String(cents, 1) + " ct", area, juce::Justification::centredLeft);
        g.setColour(ProfilerStyle::Colors::textMuted);
        g.drawText(juce::String(_snapshot.frequency[0], 2) + " Hz", area, juce::Justification::centredRight);
    }
    if (active || held) {
        const auto status = held ? tr("Hold") : (std::abs(cents) <= kInTuneCents ? tr("In tune") : (cents > 0.0f ? tr("Sharp") : tr("Flat")));
        g.setColour(colour);
        g.drawText(upperText(status), area, juce::Justification::centred);
    }
}

void TunerDisplay::paintMeter(juce::Graphics& g, juce::Rectangle<float> area, float cents, bool active) const {
    auto scale = area.reduced(area.getWidth() * 0.04f, 0.0f);
    const float mid = scale.getCentreY();
    auto xFor = [&](float value) { return scale.getX() + (juce::jlimit(-50.0f, 50.0f, value) + 50.0f) / 100.0f * scale.getWidth(); };

    // In-tune window, drawn wider than 1 cent so it reads from a distance.
    const float window = scale.getWidth() * 0.05f;
    g.setColour(kInTune.withAlpha(active && std::abs(cents) <= kInTuneCents ? 0.35f : 0.12f));
    g.fillRoundedRectangle(juce::Rectangle<float>(window, scale.getHeight()).withCentre({xFor(0.0f), mid}), 4.0f);

    g.setFont(ProfilerStyle::Fonts::medium(juce::jlimit(9.0f, 14.0f, scale.getHeight() * 0.22f)));
    for (int tick = -50; tick <= 50; tick += 5) {
        const float x = xFor((float)tick);
        const bool major = tick % 10 == 0;
        const float h = scale.getHeight() * (tick == 0 ? 0.62f : (major ? 0.42f : 0.22f));
        g.setColour(tick == 0 ? kInTune.withAlpha(0.8f) : ProfilerStyle::Colors::lightestGrey);
        g.fillRect(juce::Rectangle<float>(tick == 0 ? 2.0f : 1.0f, h).withCentre({x, mid - scale.getHeight() * 0.12f}));
        if (major && tick != 0) {
            g.setColour(ProfilerStyle::Colors::textMuted);
            g.drawText(juce::String(std::abs(tick)), juce::Rectangle<float>(28.0f, scale.getHeight() * 0.3f).withCentre({x, scale.getBottom() - scale.getHeight() * 0.13f}),
                       juce::Justification::centred);
        }
    }
    if (!active) {
        return;
    }
    // Needle: a bright bar with a soft glow, the house style for live values.
    const float x = xFor(cents);
    const auto colour = centsColour(cents);
    const auto needle = juce::Rectangle<float>(juce::jmax(4.0f, scale.getWidth() * 0.008f), scale.getHeight() * 0.86f).withCentre({x, mid - scale.getHeight() * 0.06f});
    g.setColour(colour.withAlpha(0.25f));
    g.fillRoundedRectangle(needle.expanded(5.0f, 2.0f), 4.0f);
    g.setColour(colour);
    g.fillRoundedRectangle(needle, 2.0f);
}

void TunerDisplay::paintStrobe(juce::Graphics& g, juce::Rectangle<float> area, bool active) const {
    g.setColour(juce::Colour(0xff101014));
    g.fillRoundedRectangle(area, area.getHeight() * 0.5f);
    if (!active) {
        return;
    }
    // Stripes drift with the strobe phase: still when in tune, faster the further off.
    const bool locked = std::abs(_snapshot.cents[0]) <= kInTuneCents;
    const auto colour = (locked ? kInTune : centsColour(_snapshot.cents[0])).withAlpha(locked ? 0.7f : 0.5f);
    const float stripe = juce::jmax(6.0f, area.getHeight() * 0.6f);
    const float offset = std::fmod(_snapshot.strobe * stripe * 6.0f, stripe * 2.0f);
    juce::Graphics::ScopedSaveState clip(g);
    juce::Path rounded;
    rounded.addRoundedRectangle(area, area.getHeight() * 0.5f);
    g.reduceClipRegion(rounded);
    g.setColour(colour);
    for (float x = area.getX() - stripe * 2.0f + offset; x < area.getRight() + stripe; x += stripe * 2.0f) {
        g.fillRoundedRectangle(juce::Rectangle<float>(x, area.getY() + area.getHeight() * 0.2f, stripe, area.getHeight() * 0.6f), 2.0f);
    }
}

void TunerDisplay::paintPoly(juce::Graphics& g, juce::Rectangle<float> area) const {
    const int count = juce::jlimit(0, 6, _snapshot.count);
    if (count == 0) {
        g.setColour(kIdle);
        g.setFont(ProfilerStyle::Fonts::bold(juce::jmin(area.getHeight() * 0.25f, 48.0f)));
        g.drawText(tr("Strum all strings"), area, juce::Justification::centred);
        return;
    }
    auto labels = area.removeFromBottom(juce::jmax(18.0f, area.getHeight() * 0.18f));
    auto values = area.removeFromTop(juce::jmax(14.0f, area.getHeight() * 0.12f));
    const float column = area.getWidth() / (float)count;
    for (int string = 0; string < count; ++string) {
        auto lane = area.withX(area.getX() + column * (float)string).withWidth(column).reduced(column * 0.18f, 0.0f);
        const bool ringing = _snapshot.frequency[string] > 0.0f;
        const float cents = _snapshot.cents[string];
        const auto colour = !ringing ? kIdle : centsColour(cents).withMultipliedAlpha(_snapshot.held ? 0.45f : 1.0f);
        g.setColour(ProfilerStyle::Colors::border);
        g.fillRoundedRectangle(lane, 4.0f);
        // Centre line is in tune; the bar grows up when sharp and down when flat.
        const float mid = lane.getCentreY();
        g.setColour(kInTune.withAlpha(0.18f));
        g.fillRect(lane.withHeight(lane.getHeight() * 0.06f).withCentre({lane.getCentreX(), mid}));
        if (ringing) {
            const float reach = juce::jlimit(-1.0f, 1.0f, cents / 25.0f) * lane.getHeight() * 0.5f;
            const float height = std::abs(reach) < 3.0f ? 6.0f : std::abs(reach);
            auto bar = juce::Rectangle<float>(lane.getX(), reach > 0.0f ? mid - height : mid, lane.getWidth(), height);
            if (std::abs(cents) <= kInTuneCents) {
                bar = lane.withHeight(lane.getHeight() * 0.1f).withCentre({lane.getCentreX(), mid});
            }
            g.setColour(colour);
            g.fillRoundedRectangle(bar, 3.0f);
            g.setFont(ProfilerStyle::Fonts::medium(juce::jlimit(9.0f, 16.0f, values.getHeight() * 0.8f)));
            g.drawText((cents > 0.0f ? "+" : "") + juce::String(juce::roundToInt(cents)),
                       values.withX(lane.getX() - column * 0.2f).withWidth(lane.getWidth() + column * 0.4f), juce::Justification::centred);
        }
        g.setColour(ringing ? colour : kIdle);
        g.setFont(ProfilerStyle::Fonts::black(juce::jlimit(12.0f, 40.0f, labels.getHeight() * 0.8f)));
        g.drawText(noteName(_snapshot.midi[string]), labels.withX(lane.getX() - column * 0.2f).withWidth(lane.getWidth() + column * 0.4f),
                   juce::Justification::centred);
    }
}
