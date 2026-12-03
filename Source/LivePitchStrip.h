// Live pitch-grafiek: laat zien welke noot er nú binnenkomt, en hoe zuiver.
#pragma once

#include "PluginProcessor.h"
#include "Theme.h"

class LivePitchStrip : public juce::Component,
                       private juce::Timer
{
public:
    explicit LivePitchStrip (ToonvormProcessor& p) : proc (p)
    {
        geschiedenis.assign (240, std::numeric_limits<float>::quiet_NaN());   // ~8 s bij 30 fps
        audio.resize (4096);
        startTimerHz (30);
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        g.setColour (kleur::paneel);
        g.fillRect (r);
        g.setColour (kleur::lijn);
        g.drawHorizontalLine (0, 0.0f, r.getRight());

        auto uitlezing = r.removeFromRight (190.0f);
        auto grafiek = r.reduced (12.0f, 10.0f);

        // label
        g.setColour (kleur::tekstZacht);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText ("LIVE", grafiek.removeFromLeft (40.0f), juce::Justification::topLeft);

        // bereik rond de recente toon
        const float midden = std::isnan (centrum) ? 60.0f : centrum;
        const float lo = midden - 6.0f, hi = midden + 6.0f;
        auto yVoor = [&] (float m) { return grafiek.getBottom() - (m - lo) / (hi - lo) * grafiek.getHeight(); };

        g.setFont (juce::FontOptions (10.0f));
        for (int m = (int) std::ceil (lo); m <= (int) std::floor (hi); ++m)
        {
            const float y = yVoor ((float) m);
            g.setColour (((m % 12) + 12) % 12 == 0 ? kleur::lijnC : kleur::lijn);
            g.drawHorizontalLine ((int) y, grafiek.getX() + 30.0f, grafiek.getRight());
            if (! isZwarteToets (m))
            {
                g.setColour (kleur::tekstZacht.withAlpha (0.7f));
                g.drawText (nootNaam (m), (int) grafiek.getX(), (int) y - 6, 28, 12, juce::Justification::centredRight);
            }
        }

        // lijn: mint als zuiver, amber als ernaast
        const float x0 = grafiek.getX() + 34.0f, w = grafiek.getRight() - x0;
        const int n = (int) geschiedenis.size();
        for (int i = 1; i < n; ++i)
        {
            const float a = geschiedenis[(size_t) i - 1], b = geschiedenis[(size_t) i];
            if (std::isnan (a) || std::isnan (b) || std::abs (a - b) > 1.5f) continue;
            const float afw = std::abs (b - std::round (b));
            g.setColour (afw < 0.15f ? kleur::mint : kleur::amber);
            g.drawLine (x0 + w * (i - 1) / (n - 1), juce::jlimit (grafiek.getY(), grafiek.getBottom(), yVoor (a)),
                        x0 + w * i / (n - 1),       juce::jlimit (grafiek.getY(), grafiek.getBottom(), yVoor (b)), 2.0f);
        }

        // grote uitlezing rechts
        g.setColour (kleur::paneelLicht);
        g.fillRoundedRectangle (uitlezing.reduced (10.0f, 10.0f), 10.0f);
        auto u = uitlezing.reduced (18.0f, 12.0f);
        const float nu = geschiedenis.back();
        if (std::isnan (nu))
        {
            g.setColour (kleur::tekstZacht);
            g.setFont (juce::FontOptions (16.0f));
            g.drawText ("geen toon", u, juce::Justification::centred);
            return;
        }
        const int toon = (int) std::round (nu);
        const int cent = (int) std::round ((nu - toon) * 100.0f);
        const bool zuiver = std::abs (cent) < 15;
        g.setColour (kleur::tekst);
        g.setFont (juce::FontOptions (30.0f, juce::Font::bold));
        g.drawText (nootNaam (toon), u.removeFromLeft (u.getWidth() * 0.55f), juce::Justification::centredLeft);
        g.setColour (zuiver ? kleur::mint : kleur::amber);
        g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
        g.drawText ((cent > 0 ? "+" : "") + juce::String (cent) + " ct", u, juce::Justification::centredRight);
    }

private:
    void timerCallback() override
    {
        proc.kopieerLiveAudio (audio.data(), (int) audio.size());
        const float hz = pc::detectPitchOnce (audio.data(), (int) audio.size(), proc.getLiveSampleRate());
        const float m = hz > 0.0f ? pc::hzNaarMidi (hz) : std::numeric_limits<float>::quiet_NaN();

        std::rotate (geschiedenis.begin(), geschiedenis.begin() + 1, geschiedenis.end());
        geschiedenis.back() = m;

        // het midden van de grafiek volgt rustig de gezongen toon
        if (! std::isnan (m))
            centrum = std::isnan (centrum) ? std::round (m) : (std::abs (m - centrum) > 5.0f ? std::round (m) : centrum);

        repaint();
    }

    ToonvormProcessor& proc;
    std::vector<float> geschiedenis, audio;
    float centrum = std::numeric_limits<float>::quiet_NaN();
};
