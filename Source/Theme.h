// OGV Pitch — kleuren en look. Eigen stijl: diep nachtblauw, mint en amber.
#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace kleur
{
    const juce::Colour achtergrond { 0xff0b0f14 };   // bijna zwart, koel
    const juce::Colour paneel      { 0xff121821 };   // balken en panelen
    const juce::Colour paneelLicht { 0xff1a2230 };
    const juce::Colour rij         { 0xff0f141b };   // rijen van zwarte toetsen
    const juce::Colour lijn        { 0xff1e2733 };   // rasterlijnen
    const juce::Colour lijnC       { 0xff2c3848 };   // lijn bij elke C
    const juce::Colour tekst       { 0xffe8eef5 };
    const juce::Colour tekstZacht  { 0xff8695a8 };
    const juce::Colour mint        { 0xff3df2c4 };   // doel-pitch, selectie, accenten
    const juce::Colour amber       { 0xffffb547 };   // noten
    const juce::Colour koraal      { 0xffff7a45 };   // noten (onderkant van het verloop)
    const juce::Colour opname      { 0xffff4d5e };   // opnameknop
    const juce::Colour ruwePitch   { 0xff6b7a90 };   // gemeten pitch
}

// Noot-namen zoals in FL Studio: MIDI 60 = C5.
inline juce::String nootNaam (int midi)
{
    static const char* namen[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return juce::String (namen[((midi % 12) + 12) % 12]) + juce::String (midi / 12);
}

inline bool isZwarteToets (int midi)
{
    const int p = ((midi % 12) + 12) % 12;
    return p == 1 || p == 3 || p == 6 || p == 8 || p == 10;
}

class OGVPitchLook : public juce::LookAndFeel_V4
{
public:
    OGVPitchLook()
    {
        setColour (juce::ResizableWindow::backgroundColourId, kleur::achtergrond);
        setColour (juce::TextButton::buttonColourId, kleur::paneelLicht);
        setColour (juce::TextButton::buttonOnColourId, kleur::mint);
        setColour (juce::TextButton::textColourOffId, kleur::tekst);
        setColour (juce::TextButton::textColourOnId, kleur::achtergrond);
        setColour (juce::ComboBox::backgroundColourId, kleur::paneelLicht);
        setColour (juce::ComboBox::textColourId, kleur::tekst);
        setColour (juce::ComboBox::outlineColourId, kleur::lijn);
        setColour (juce::ComboBox::arrowColourId, kleur::mint);
        setColour (juce::PopupMenu::backgroundColourId, kleur::paneel);
        setColour (juce::PopupMenu::textColourId, kleur::tekst);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, kleur::mint.withAlpha (0.25f));
        setColour (juce::PopupMenu::highlightedTextColourId, kleur::tekst);
        setColour (juce::Label::textColourId, kleur::tekst);
        setColour (juce::Slider::thumbColourId, kleur::mint);
        setColour (juce::Slider::trackColourId, kleur::mint.withAlpha (0.6f));
        setColour (juce::Slider::backgroundColourId, kleur::paneelLicht);
        setColour (juce::Slider::textBoxTextColourId, kleur::tekst);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::TooltipWindow::backgroundColourId, kleur::paneel);
        setColour (juce::TooltipWindow::textColourId, kleur::tekst);
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bg,
                               bool over, bool down) override
    {
        auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        auto c = b.getToggleState() ? findColour (juce::TextButton::buttonOnColourId) : bg;
        if (down)      c = c.brighter (0.15f);
        else if (over) c = c.brighter (0.07f);
        g.setColour (c);
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (kleur::lijn.brighter (0.2f));
        g.drawRoundedRectangle (r, 6.0f, 1.0f);
    }

    juce::Font getTextButtonFont (juce::TextButton&, int h) override
    {
        return juce::Font (juce::FontOptions (juce::jmin (14.0f, h * 0.5f), juce::Font::bold));
    }
};
