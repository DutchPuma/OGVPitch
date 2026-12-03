#include "NoteCanvas.h"

NoteCanvas::NoteCanvas (ToonvormProcessor& p) : proc (p)
{
    setWantsKeyboardFocus (true);
    setOpaque (true);
    startTimerHz (30);
}

// ===========================================================================
// Coördinaten
// ===========================================================================
float NoteCanvas::xVoorTijd (double sec) const    { return (float) (toetsBreedte + (sec - viewStart) * pxPerSec); }
double NoteCanvas::tijdVoorX (float x) const      { return viewStart + (x - toetsBreedte) / pxPerSec; }
float NoteCanvas::yVoorMidi (float midi) const    { return linealHoogte + (topMidi - midi) * pxPerSemi; }
float NoteCanvas::midiVoorY (float y) const       { return topMidi - (y - linealHoogte) / pxPerSemi; }
double NoteCanvas::frameTijd (double frame) const
{
    return analysis.sampleRate > 0.0 ? frame * analysis.hop / analysis.sampleRate : 0.0;
}

double NoteCanvas::fps() const
{
    return analysis.hop > 0 ? analysis.sampleRate / analysis.hop : 172.0;
}

double NoteCanvas::tijdPerTel() const
{
    return 60.0 / juce::jlimit (20.0, 400.0, proc.getBpm());
}

double NoteCanvas::snapTijd (double sec, bool vrij) const
{
    if (vrij || snap == Snap::Geen) return sec;
    const double tel = tijdPerTel();
    const double stap = snap == Snap::Stap ? tel / 4.0 : snap == Snap::HalveTel ? tel / 2.0
                      : snap == Snap::Tel ? tel : tel * proc.getMaatTeller();
    return std::round (sec / stap) * stap;
}

double NoteCanvas::totaleDuur() const
{
    double d = frameTijd ((double) analysis.frames.size());
    for (const auto& n : notes) d = juce::jmax (d, frameTijd (n.outEnd));
    return juce::jmax (d, 4.0 * tijdPerTel() * proc.getMaatTeller());
}

void NoteCanvas::bewaarZoom()
{
    zoomGeschiedenis.push_back ({ viewStart, pxPerSec, topMidi, pxPerSemi });
    if (zoomGeschiedenis.size() > 30) zoomGeschiedenis.erase (zoomGeschiedenis.begin());
}

void NoteCanvas::zoomRond (double factor, float x)
{
    const double t = tijdVoorX (x);
    pxPerSec = juce::jlimit (5.0, 4000.0, pxPerSec * factor);
    viewStart = juce::jmax (0.0, t - (x - toetsBreedte) / pxPerSec);
    volgAfspeelkop = false;
    repaint();
}

void NoteCanvas::zoomNaar (double t0, double t1, float mLo, float mHi)
{
    bewaarZoom();
    if (t1 - t0 > 0.01)
    {
        pxPerSec = juce::jlimit (5.0, 4000.0, (getWidth() - toetsBreedte) / (t1 - t0));
        viewStart = juce::jmax (0.0, t0);
    }
    if (mHi - mLo > 0.5f)
    {
        pxPerSemi = juce::jlimit (6.0f, 60.0f, (getHeight() - linealHoogte) / (mHi - mLo));
        topMidi = mHi;
    }
    volgAfspeelkop = false;
    repaint();
}

juce::Rectangle<float> NoteCanvas::nootRect (const pc::Note& n) const
{
    const float x1 = xVoorTijd (frameTijd (n.outStart));
    const float x2 = xVoorTijd (frameTijd (n.outEnd));
    const float yc = yVoorMidi (n.target());
    const float h = juce::jmax (6.0f, pxPerSemi * 0.9f);
    return { x1, yc - h * 0.5f, juce::jmax (2.0f, x2 - x1), h };
}

int NoteCanvas::nootOnder (juce::Point<float> p) const
{
    for (int i = (int) notes.size(); --i >= 0;)
        if (nootRect (notes[(size_t) i]).expanded (0.0f, 2.0f).contains (p))
            return i;
    return -1;
}

// ===========================================================================
// Model ophalen
// ===========================================================================
void NoteCanvas::haalModelOp()
{
    const juce::ScopedLock sl (proc.modelLock);
    if (proc.modelVersion == gezieneVersie) return;
    gezieneVersie = proc.modelVersion;
    analysis = proc.analysis;
    if (notes.size() != proc.notes.size())
        selectie.clear();
    notes = proc.notes;

    // pitch na bewerking (incl. overgangen) om de mint lijn te tekenen
    std::vector<float> ratio;
    pc::bouwCorrectie (analysis, notes, ratio, nullptr, &doelMidi);
}

void NoteCanvas::timerCallback()
{
    haalModelOp();

    const auto st = proc.getStatus();
    if (st != laatsteStatus)
    {
        // net klaar met analyseren: alles netjes in beeld
        if (laatsteStatus == ToonvormProcessor::Status::Analyseren && ! notes.empty())
            passend();
        if (st == ToonvormProcessor::Status::Opnemen || st == ToonvormProcessor::Status::KlaarOmOpTeNemen)
        {
            viewStart = 0.0;
            volgAfspeelkop = true;
        }
        laatsteStatus = st;
    }

    // afspeelkop volgen
    if (volgAfspeelkop && (proc.isHostPlaying() || proc.isAanHetAfspelen()))
    {
        const double ph = proc.getPlayheadSeconds();
        const float x = xVoorTijd (ph);
        if (ph >= 0.0 && (x > getWidth() * 0.85f || x < toetsBreedte))
            viewStart = juce::jmax (0.0, ph - (getWidth() - toetsBreedte) * 0.15 / pxPerSec);
    }

    // tijdens opnemen de laatste toon in beeld houden
    if (st == ToonvormProcessor::Status::Opnemen && ! analysis.frames.empty())
    {
        for (int i = (int) analysis.frames.size(); --i >= juce::jmax (0, (int) analysis.frames.size() - 40);)
        {
            if (analysis.isVoiced (i))
            {
                const float m = analysis.midi (i);
                const float y = yVoorMidi (m);
                if (y < linealHoogte + 20 || y > getHeight() - 20)
                    topMidi = m + (getHeight() - linealHoogte) / pxPerSemi * 0.5f;
                break;
            }
        }
    }

    repaint();
}

// ===========================================================================
// Tekenen
// ===========================================================================
void NoteCanvas::paint (juce::Graphics& g)
{
    g.fillAll (kleur::achtergrond);
    auto area = getLocalBounds().withTrimmedLeft (toetsBreedte).withTrimmedTop (linealHoogte);

    tekenRaster (g, area);

    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (area);
        tekenNoten (g);
        tekenCurves (g);

        // tijdselectie (Cmd+slepen in de lineaal)
        if (! tijdSelectie.isEmpty())
        {
            const float x1 = xVoorTijd (tijdSelectie.getStart()), x2 = xVoorTijd (tijdSelectie.getEnd());
            g.setColour (kleur::mint.withAlpha (0.08f));
            g.fillRect (x1, (float) area.getY(), x2 - x1, (float) area.getHeight());
        }

        // afspeelkop
        const double ph = proc.getPlayheadSeconds();
        if (ph >= 0.0)
        {
            const float x = xVoorTijd (ph);
            g.setColour (kleur::mint.withAlpha (0.9f));
            g.fillRect (x - 0.5f, (float) area.getY(), 1.5f, (float) area.getHeight());
        }

        if (sleep == Sleep::ZoomVak)
        {
            g.setColour (kleur::tekst.withAlpha (0.08f));
            g.fillRect (rubberRect);
            g.setColour (kleur::tekst.withAlpha (0.6f));
            g.drawRect (rubberRect, 1.0f);
        }

        if (sleep == Sleep::Vak)
        {
            g.setColour (kleur::mint.withAlpha (0.12f));
            g.fillRect (rubberRect);
            g.setColour (kleur::mint.withAlpha (0.7f));
            g.drawRect (rubberRect, 1.0f);
        }
    }

    tekenToetsen (g);
    tekenLineaal (g);
    tekenUitleg (g);
}

void NoteCanvas::tekenRaster (juce::Graphics& g, juce::Rectangle<int> area)
{
    const int lo = (int) std::floor (midiVoorY ((float) getHeight())) - 1;
    const int hi = (int) std::ceil (midiVoorY ((float) linealHoogte)) + 1;
    for (int m = lo; m <= hi; ++m)
    {
        const float yTop = yVoorMidi (m + 0.5f), yBot = yVoorMidi (m - 0.5f);
        if (isZwarteToets (m))
        {
            g.setColour (kleur::rij);
            g.fillRect ((float) area.getX(), yTop, (float) area.getWidth(), yBot - yTop);
        }
        g.setColour (((m % 12) + 12) % 12 == 0 ? kleur::lijnC : kleur::lijn);
        g.drawHorizontalLine ((int) yBot, (float) area.getX(), (float) area.getRight());
    }

    // maten, tellen en stappen (zoals het raster in de playlist)
    {
        const double tel = tijdPerTel();
        const int perMaat = proc.getMaatTeller();
        const double telPx = tel * pxPerSec;
        const int stappenPerTel = telPx / 4.0 >= 10.0 ? 4 : (telPx >= 8.0 ? 1 : 0);
        const double t0 = tijdVoorX ((float) area.getX()), t1 = tijdVoorX ((float) area.getRight());
        if (stappenPerTel > 0)
        {
            const double stap = tel / stappenPerTel;
            for (long long k = (long long) std::floor (t0 / stap); k * stap <= t1; ++k)
            {
                if (k < 0) continue;
                const float x = xVoorTijd (k * stap);
                const bool isMaat = k % (stappenPerTel * perMaat) == 0;
                const bool isTel = k % stappenPerTel == 0;
                g.setColour (isMaat ? kleur::lijnC.brighter (0.15f) : isTel ? kleur::lijnC.withAlpha (0.7f) : kleur::lijn.withAlpha (0.6f));
                g.drawVerticalLine ((int) x, (float) area.getY(), (float) area.getBottom());
            }
        }
        else
        {
            // ver uitgezoomd: alleen maten (of elke paar maten)
            const double maat = tel * perMaat;
            int elke = 1;
            while (maat * elke * pxPerSec < 12.0) elke *= 2;
            for (long long k = (long long) std::floor (t0 / (maat * elke)); k * maat * elke <= t1; ++k)
            {
                if (k < 0) continue;
                g.setColour (kleur::lijnC.withAlpha (0.8f));
                g.drawVerticalLine ((int) xVoorTijd (k * maat * elke), (float) area.getY(), (float) area.getBottom());
            }
        }
    }

    // opgenomen stuk iets lichter
    if (analysis.sampleRate > 0.0 && ! analysis.frames.empty())
    {
        const float x1 = juce::jmax ((float) area.getX(), xVoorTijd (0.0));
        const float x2 = juce::jmin ((float) area.getRight(), xVoorTijd (frameTijd ((int) analysis.frames.size())));
        if (x2 > x1)
        {
            g.setColour (kleur::mint.withAlpha (0.025f));
            g.fillRect (x1, (float) area.getY(), x2 - x1, (float) area.getHeight());
        }
    }
}

void NoteCanvas::tekenToetsen (juce::Graphics& g)
{
    auto r = juce::Rectangle<float> (0, (float) linealHoogte, (float) toetsBreedte, (float) (getHeight() - linealHoogte));
    g.setColour (kleur::paneel);
    g.fillRect (r);

    const int lo = (int) std::floor (midiVoorY ((float) getHeight())) - 1;
    const int hi = (int) std::ceil (midiVoorY ((float) linealHoogte)) + 1;
    g.setFont (juce::FontOptions (juce::jlimit (9.0f, 12.0f, pxPerSemi * 0.7f)));
    for (int m = lo; m <= hi; ++m)
    {
        const float yTop = yVoorMidi (m + 0.5f), yBot = yVoorMidi (m - 0.5f);
        auto key = juce::Rectangle<float> (4.0f, yTop + 0.5f, (float) toetsBreedte - 8.0f, yBot - yTop - 1.0f);
        g.setColour (isZwarteToets (m) ? kleur::achtergrond : kleur::paneelLicht);
        g.fillRoundedRectangle (key, 2.0f);
        if (((m % 12) + 12) % 12 == 0 || pxPerSemi >= 18.0f)
        {
            g.setColour (((m % 12) + 12) % 12 == 0 ? kleur::tekst : kleur::tekstZacht);
            g.drawText (nootNaam (m), key.reduced (4.0f, 0.0f), juce::Justification::centredLeft, false);
        }
    }
    g.setColour (kleur::lijn);
    g.drawVerticalLine (toetsBreedte - 1, (float) linealHoogte, (float) getHeight());
}

void NoteCanvas::tekenLineaal (juce::Graphics& g)
{
    g.setColour (kleur::paneel);
    g.fillRect (0, 0, getWidth(), linealHoogte);
    g.setColour (kleur::lijn);
    g.drawHorizontalLine (linealHoogte - 1, 0.0f, (float) getWidth());
    g.drawHorizontalLine (scrollHoogte, 0.0f, (float) getWidth());

    tekenScrollbalk (g);

    // maatnummers (1, 2, 3 ...) zoals in FL, met streepjes voor de tellen
    const double tel = tijdPerTel();
    const int perMaat = proc.getMaatTeller();
    const double maat = tel * perMaat;
    int elke = 1;
    while (maat * elke * pxPerSec < 34.0) elke *= 2;

    const int y0 = scrollHoogte + 1, h = linealHoogte - scrollHoogte - 1;
    const double tL = tijdVoorX ((float) toetsBreedte), tR = tijdVoorX ((float) getWidth());

    // tellen
    if (tel * pxPerSec >= 10.0)
    {
        g.setColour (kleur::lijnC);
        for (long long k = juce::jmax (0LL, (long long) std::floor (tL / tel)); k * tel <= tR; ++k)
            if (k % perMaat != 0)
                g.drawVerticalLine ((int) xVoorTijd (k * tel), (float) (linealHoogte - 5), (float) linealHoogte);
    }

    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    for (long long k = juce::jmax (0LL, (long long) std::floor (tL / (maat * elke))); k * maat * elke <= tR; ++k)
    {
        const long long maatNr = k * elke;
        const float x = xVoorTijd (maatNr * maat);
        g.setColour (kleur::tekstZacht.brighter (0.3f));
        g.drawVerticalLine ((int) x, (float) (linealHoogte - 10), (float) linealHoogte);
        g.setColour (maatNr % (4 * elke) == 0 ? kleur::tekst : kleur::tekstZacht);
        g.drawText (juce::String (maatNr + 1), (int) x + 3, y0, 50, h - 4, juce::Justification::centredLeft, false);
    }

    // positiemarker in de lineaal (driehoekje)
    const double ph = proc.getPlayheadSeconds();
    if (ph >= 0.0)
    {
        const float x = xVoorTijd (ph);
        if (x >= toetsBreedte)
        {
            juce::Path p;
            p.addTriangle (x - 6.0f, (float) y0 + 2.0f, x + 6.0f, (float) y0 + 2.0f, x, (float) linealHoogte - 2.0f);
            g.setColour (kleur::mint);
            g.fillPath (p);
        }
    }

    // tijdselectie in de lineaal
    if (! tijdSelectie.isEmpty())
    {
        const float x1 = juce::jmax ((float) toetsBreedte, xVoorTijd (tijdSelectie.getStart()));
        const float x2 = xVoorTijd (tijdSelectie.getEnd());
        if (x2 > x1)
        {
            g.setColour (kleur::mint.withAlpha (0.35f));
            g.fillRect (x1, (float) y0, x2 - x1, 4.0f);
        }
    }

    // linksboven: tempo
    g.setColour (kleur::paneel);
    g.fillRect (0, 0, toetsBreedte, linealHoogte);
    g.setColour (kleur::tekstZacht);
    g.setFont (juce::FontOptions (10.0f));
    g.drawText (juce::String (proc.getBpm(), 0) + " bpm", 0, y0, toetsBreedte - 2, h, juce::Justification::centred, false);
}

void NoteCanvas::tekenScrollbalk (juce::Graphics& g)
{
    auto balk = juce::Rectangle<float> ((float) toetsBreedte, 2.0f, (float) (getWidth() - toetsBreedte - 4), (float) scrollHoogte - 4.0f);
    g.setColour (kleur::achtergrond);
    g.fillRoundedRectangle (balk, 3.0f);

    const double totaal = juce::jmax (totaleDuur(), tijdVoorX ((float) getWidth()));
    auto xVoorTotaal = [&] (double t) { return balk.getX() + (float) (t / totaal) * balk.getWidth(); };

    // mini-overzicht van de noten
    g.setColour (kleur::amber.withAlpha (0.55f));
    for (const auto& n : notes)
    {
        const float x1 = xVoorTotaal (frameTijd (n.outStart)), x2 = xVoorTotaal (frameTijd (n.outEnd));
        g.fillRect (x1, balk.getY() + 3.0f, juce::jmax (1.0f, x2 - x1), balk.getHeight() - 6.0f);
    }

    // greep = wat je nu ziet; aan de randen trekken = zoomen
    const float g1 = xVoorTotaal (viewStart), g2 = xVoorTotaal (tijdVoorX ((float) getWidth()));
    auto greep = juce::Rectangle<float> (g1, balk.getY(), juce::jmax (8.0f, g2 - g1), balk.getHeight());
    g.setColour (kleur::tekst.withAlpha (0.14f));
    g.fillRoundedRectangle (greep, 3.0f);
    g.setColour (kleur::tekst.withAlpha (0.35f));
    g.drawRoundedRectangle (greep, 3.0f, 1.0f);
    g.setColour (kleur::tekst.withAlpha (0.6f));
    g.fillRect (greep.getX() + 2.0f, greep.getY() + 3.0f, 2.0f, greep.getHeight() - 6.0f);
    g.fillRect (greep.getRight() - 4.0f, greep.getY() + 3.0f, 2.0f, greep.getHeight() - 6.0f);
}

void NoteCanvas::tekenNoten (juce::Graphics& g)
{
    const float links = (float) toetsBreedte, rechts = (float) getWidth();
    for (int i = 0; i < (int) notes.size(); ++i)
    {
        const auto& n = notes[(size_t) i];
        auto r = nootRect (n);
        if (r.getRight() < links || r.getX() > rechts) continue;
        const bool sel = std::find (selectie.begin(), selectie.end(), i) != selectie.end();

        // spook van de originele plek (toon en/of tijd)
        if (std::abs (n.shift) > 0.05f || n.tijdBewerkt())
        {
            const float gx1 = xVoorTijd (frameTijd (n.startFrame)), gx2 = xVoorTijd (frameTijd (n.endFrame));
            auto ghost = juce::Rectangle<float> (gx1, yVoorMidi (n.detected) - r.getHeight() * 0.5f, gx2 - gx1, r.getHeight());
            juce::Path p, dashed;
            p.addRoundedRectangle (ghost, 4.0f);
            const float dash[] = { 4.0f, 3.0f };
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, p, dash, 2);
            g.setColour (kleur::tekstZacht.withAlpha (0.5f));
            g.fillPath (dashed);
        }

        juce::ColourGradient grad (kleur::amber.withAlpha (sel ? 1.0f : 0.85f), 0, r.getY(),
                                   kleur::koraal.withAlpha (sel ? 1.0f : 0.8f), 0, r.getBottom(), false);
        g.setGradientFill (grad);
        g.fillRoundedRectangle (r, 4.0f);

        // overgang: een mint wigje aan het begin
        if (n.overgang > 0.0f)
        {
            const float w = juce::jmin (r.getWidth(), (float) (n.overgang / 1000.0 * pxPerSec));
            juce::Path wig;
            wig.addTriangle (r.getX(), r.getBottom(), r.getX() + w, r.getY(), r.getX() + w, r.getBottom());
            g.setColour (kleur::mint.withAlpha (0.35f));
            g.fillPath (wig);
        }

        if (sel)
        {
            g.setColour (kleur::mint);
            g.drawRoundedRectangle (r.expanded (1.0f), 5.0f, 2.0f);
        }

        // randen tonen in het tijd-gereedschap
        if (gereedschap == Gereedschap::Tijd && r.expanded (8.0f, 2.0f).contains (muis))
        {
            g.setColour (kleur::tekst.withAlpha (0.8f));
            g.fillRoundedRectangle (r.getX() - 1.0f, r.getY() + 2.0f, 3.0f, r.getHeight() - 4.0f, 1.5f);
            g.fillRoundedRectangle (r.getRight() - 2.0f, r.getY() + 2.0f, 3.0f, r.getHeight() - 4.0f, 1.5f);
        }

        if (r.getWidth() > 34.0f && r.getHeight() >= 10.0f)
        {
            const int toon = (int) std::round (n.target());
            const float cent = (n.target() - (float) toon) * 100.0f;
            juce::String tekst = nootNaam (toon);
            if (std::abs (cent) >= 5.0f) tekst << (cent > 0 ? " +" : " ") << (int) std::round (cent);
            if (std::abs (n.formant) >= 0.05f && r.getWidth() > 80.0f)
                tekst << "  F" << (n.formant > 0 ? "+" : "") << juce::String (n.formant, 1);
            g.setColour (kleur::achtergrond.withAlpha (0.85f));
            g.setFont (juce::FontOptions (juce::jlimit (9.0f, 12.0f, r.getHeight() * 0.75f), juce::Font::bold));
            g.drawText (tekst, r.reduced (5.0f, 0.0f), juce::Justification::centredLeft, false);
        }
    }

    // knip-lijn onder de muis
    if (gereedschap == Gereedschap::Knip)
    {
        const int idx = nootOnder (muis);
        if (idx >= 0)
        {
            auto r = nootRect (notes[(size_t) idx]);
            g.setColour (kleur::tekst);
            g.drawLine (muis.x, r.getY() - 4.0f, muis.x, r.getBottom() + 4.0f, 1.5f);
        }
    }
}

void NoteCanvas::tekenCurves (juce::Graphics& g)
{
    if (analysis.frames.empty() || analysis.sampleRate <= 0.0) return;

    const int nf = (int) analysis.frames.size();
    const double tL = tijdVoorX ((float) toetsBreedte), tR = tijdVoorX ((float) getWidth());

    // grijs: wat er echt gezongen is, op de originele plek
    {
        const int f0 = juce::jlimit (0, nf, (int) std::floor (tL * fps()) - 1);
        const int f1 = juce::jlimit (0, nf, (int) std::ceil (tR * fps()) + 1);
        juce::Path ruw;
        bool open = false;
        for (int f = f0; f < f1; ++f)
        {
            const float m = analysis.midi (f);
            if (std::isnan (m)) { open = false; continue; }
            const float x = xVoorTijd (frameTijd (f)), y = yVoorMidi (m);
            if (! open) { ruw.startNewSubPath (x, y); open = true; } else ruw.lineTo (x, y);
        }
        g.setColour (kleur::ruwePitch.withAlpha (0.8f));
        g.strokePath (ruw, juce::PathStrokeType (1.2f));
    }

    // mint: wat je na de bewerking hoort, op de nieuwe plek
    juce::Path bewerkt;
    for (const auto& n : notes)
    {
        if (frameTijd (n.outEnd) < tL || frameTijd (n.outStart) > tR) continue;
        bool open = false;
        for (int f = juce::jmax (0, n.startFrame); f < juce::jmin (nf, n.endFrame); ++f)
        {
            const float d = f < (int) doelMidi.size() ? doelMidi[(size_t) f] : std::numeric_limits<float>::quiet_NaN();
            if (std::isnan (d)) { open = false; continue; }
            const float x = xVoorTijd (frameTijd (n.uitVoorBron (f))), y = yVoorMidi (d);
            if (! open) { bewerkt.startNewSubPath (x, y); open = true; } else bewerkt.lineTo (x, y);
        }
    }
    g.setColour (kleur::mint);
    g.strokePath (bewerkt, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void NoteCanvas::tekenUitleg (juce::Graphics& g)
{
    uitlegVak = uitlegSluit = uitlegNooit = {};
    const auto st = proc.getStatus();
    juce::String kop, sub, kort;
    bool welkom = false;   // het grote uitleg-vak (dat je kunt uitzetten)
    const juce::String routing (juce::CharPointer_UTF8 (
        "Zet je vocal op deze mixer-track: dubbelklik op de clip in de playlist en zet "
        "rechtsboven het mixer-tracknummer op de track waar OGV Pitch op staat."));

    if (st == ToonvormProcessor::Status::KlaarOmOpTeNemen && proc.hoordeGeenZang())
    {
        kop = "Ik hoorde geen zang";
        sub = routing + "\n\nDruk daarna gewoon weer op play.";
        kort = "Ik hoorde geen zang: staat je vocal op deze mixer-track?";
        welkom = true;
    }
    else if (st == ToonvormProcessor::Status::KlaarOmOpTeNemen || st == ToonvormProcessor::Status::Leeg)
    {
        kop = juce::String (juce::CharPointer_UTF8 ("Druk op play in FL \xe2\x80\x94 ik luister mee"));
        sub = juce::String (juce::CharPointer_UTF8 (
                  "Speel het stuk met zang \xc3\xa9\xc3\xa9n keer af en druk op stop. "
                  "Je noten verschijnen dan hier, op dezelfde plek als in je playlist.\n\n"))
              + routing
              + juce::String (juce::CharPointer_UTF8 ("\n\nOf sleep een audiobestand in dit venster."));
        welkom = true;
    }
    else if (st == ToonvormProcessor::Status::Opnemen)
    {
        kort = juce::String (juce::CharPointer_UTF8 ("Luistert mee\xe2\x80\xa6 druk op stop als je klaar bent"));
    }
    else if (st == ToonvormProcessor::Status::Analyseren && notes.empty())
    {
        kort = juce::String (juce::CharPointer_UTF8 ("Noten zoeken\xe2\x80\xa6"));
    }
    else if (! proc.sampleRateKlopt() && ! proc.isBestandsModus())
    {
        kort = "Andere sample rate: deze opname is gemaakt op " + juce::String ((int) proc.getSampleRateOfCapture())
               + " Hz. Zet FL terug of neem opnieuw op.";
    }

    const bool vakVerborgen = uitlegWeg || instellingen->uitlegVerborgen();

    // Groot vak alleen als de uitleg niet is uitgezet; anders een klein regeltje (of niets)
    if (welkom && ! vakVerborgen)
    {
        auto r = getLocalBounds().withTrimmedLeft (toetsBreedte).withTrimmedTop (linealHoogte)
                     .withSizeKeepingCentre (juce::jmin (560, getWidth() - toetsBreedte - 20), 250).toFloat();
        uitlegVak = r;
        g.setColour (kleur::paneel.withAlpha (0.95f));
        g.fillRoundedRectangle (r, 12.0f);
        g.setColour (kleur::lijnC);
        g.drawRoundedRectangle (r, 12.0f, 1.0f);

        // kruisje rechtsboven
        uitlegSluit = juce::Rectangle<float> (r.getRight() - 34.0f, r.getY() + 10.0f, 24.0f, 24.0f);
        g.setColour (uitlegSluit.contains (muis) ? kleur::tekst : kleur::tekstZacht);
        const auto k = uitlegSluit.reduced (7.0f);
        g.drawLine (k.getX(), k.getY(), k.getRight(), k.getBottom(), 1.8f);
        g.drawLine (k.getRight(), k.getY(), k.getX(), k.getBottom(), 1.8f);

        // "Niet meer tonen" onderaan
        auto onder = r.removeFromBottom (38.0f).reduced (20.0f, 8.0f);
        uitlegNooit = onder.removeFromLeft (230.0f);
        g.setColour (uitlegNooit.contains (muis) ? kleur::mint : kleur::mint.withAlpha (0.75f));
        g.drawRoundedRectangle (uitlegNooit.removeFromLeft (16.0f).withSizeKeepingCentre (14.0f, 14.0f), 3.0f, 1.5f);
        g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
        g.drawText ("Niet meer tonen", uitlegNooit.withTrimmedLeft (8.0f), juce::Justification::centredLeft);
        uitlegNooit = uitlegNooit.withX (uitlegNooit.getX() - 16.0f).withWidth (uitlegNooit.getWidth() + 16.0f);

        g.setColour (kleur::tekst);
        g.setFont (juce::FontOptions (19.0f, juce::Font::bold));
        g.drawText (kop, r.removeFromTop (54.0f).reduced (20.0f, 0.0f).withTrimmedTop (10.0f).withTrimmedRight (30.0f),
                    juce::Justification::centredLeft);
        g.setColour (kleur::tekstZacht);
        g.setFont (juce::FontOptions (14.0f));
        g.drawFittedText (sub, r.reduced (20.0f, 6.0f).toNearestInt(), juce::Justification::topLeft, 9);
        return;
    }

    if (kort.isEmpty()) return;

    // klein regeltje linksboven
    const bool rec = st == ToonvormProcessor::Status::Opnemen;
    g.setColour (rec ? kleur::opname : kleur::amber);
    g.fillEllipse ((float) toetsBreedte + 12.0f, (float) linealHoogte + 12.0f, 10.0f, 10.0f);
    g.setColour (kleur::tekst);
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText (kort, toetsBreedte + 30, linealHoogte + 6, getWidth() - toetsBreedte - 40, 22, juce::Justification::centredLeft);
}

// ===========================================================================
// Bewerken
// ===========================================================================
template <typename Fn>
void NoteCanvas::bewerkSelectie (Fn&& fn, bool undo)
{
    if (undo) proc.bewaarVoorUndo();
    {
        const juce::ScopedLock sl (proc.modelLock);
        if (selectie.empty())
            for (auto& n : proc.notes) fn (n);
        else
            for (int i : selectie)
                if (i >= 0 && i < (int) proc.notes.size()) fn (proc.notes[(size_t) i]);
        ++proc.modelVersion;
    }
    haalModelOp();
    proc.vraagRender();
    repaint();
}

template <typename Fn>
void NoteCanvas::bewerkLijst (Fn&& fn)
{
    proc.bewaarVoorUndo();
    {
        const juce::ScopedLock sl (proc.modelLock);
        fn (proc.notes);
        ++proc.modelVersion;
    }
    haalModelOp();
    proc.vraagRender();
    repaint();
}

void NoteCanvas::zetGereedschap (Gereedschap gr)
{
    gereedschap = gr;
    updateCursor (muis);
    if (onGereedschapVeranderd) onGereedschapVeranderd();
    repaint();
}

void NoteCanvas::allesOpToon()
{
    bewerkSelectie ([this] (pc::Note& n) { n.shift = proc.dichtstbijzijndeToon (n.target()) - n.detected; });
}

void NoteCanvas::schuifStart()
{
    proc.bewaarVoorUndo();
}

void NoteCanvas::schuifWaarde (Eigenschap e, float v)
{
    {
        const juce::ScopedLock sl (proc.modelLock);
        auto zet = [e, v] (pc::Note& n)
        {
            switch (e)
            {
                case Eigenschap::Rechttrekken: n.drift = juce::jlimit (0.0f, 1.0f, v); break;
                case Eigenschap::Overgang:     n.overgang = juce::jlimit (0.0f, 500.0f, v); break;
                case Eigenschap::Formant:      n.formant = juce::jlimit (-12.0f, 12.0f, v); break;
            }
        };
        if (selectie.empty()) for (auto& n : proc.notes) zet (n);
        else for (int i : selectie) if (i < (int) proc.notes.size()) zet (proc.notes[(size_t) i]);
        ++proc.modelVersion;
    }
    haalModelOp();
    repaint();
}

void NoteCanvas::schuifEind()
{
    proc.vraagRender();
}

float NoteCanvas::waardeVanSelectie (Eigenschap e) const
{
    const pc::Note* n = nullptr;
    if (! selectie.empty() && selectie.front() < (int) notes.size()) n = &notes[(size_t) selectie.front()];
    else if (! notes.empty()) n = &notes.front();
    if (n == nullptr) return 0.0f;
    switch (e)
    {
        case Eigenschap::Rechttrekken: return n->drift;
        case Eigenschap::Overgang:     return n->overgang;
        case Eigenschap::Formant:      return n->formant;
    }
    return 0.0f;
}

bool NoteCanvas::samenvoegen()
{
    if (selectie.size() < 2) return false;
    const int lo = *std::min_element (selectie.begin(), selectie.end());
    const int hi = *std::max_element (selectie.begin(), selectie.end());
    bool ok = false;
    bewerkLijst ([&] (std::vector<pc::Note>& ns) { ok = pc::voegSamen (analysis, ns, lo, hi); });
    selectie = { lo };
    if (onSelectieVeranderd) onSelectieVeranderd();
    return ok;
}

void NoteCanvas::knipOp (int idx, float x)
{
    if (idx < 0 || idx >= (int) notes.size()) return;
    const bool vrij = juce::ModifierKeys::currentModifiers.isAltDown();
    const double uitFrame = snapTijd (tijdVoorX (x), vrij) * fps();
    const int bron = (int) std::lround (notes[(size_t) idx].bronVoorUit (uitFrame));
    bool ok = false;
    bewerkLijst ([&] (std::vector<pc::Note>& ns) { ok = pc::knip (analysis, ns, idx, bron); });
    if (ok)
    {
        selectie = { idx + 1 };
        if (onSelectieVeranderd) onSelectieVeranderd();
    }
}

void NoteCanvas::verschuifSelectie (float semis)
{
    if (selectie.empty()) return;
    bewerkSelectie ([semis] (pc::Note& n) { n.shift += semis; });
}

void NoteCanvas::selecteer (int idx, bool toevoegen)
{
    if (! toevoegen) selectie.clear();
    if (idx >= 0)
    {
        auto it = std::find (selectie.begin(), selectie.end(), idx);
        if (it == selectie.end()) selectie.push_back (idx);
        else if (toevoegen) selectie.erase (it);
    }
    if (onSelectieVeranderd) onSelectieVeranderd();
}

void NoteCanvas::passend()
{
    if (analysis.frames.empty()) return;
    bewaarZoom();

    float lo = 1000.0f, hi = -1000.0f;
    for (const auto& n : notes)
    {
        lo = juce::jmin (lo, n.target(), n.detected);
        hi = juce::jmax (hi, n.target(), n.detected);
    }
    if (lo > hi)
        for (int f = 0; f < (int) analysis.frames.size(); ++f)
            if (analysis.isVoiced (f)) { lo = juce::jmin (lo, analysis.midi (f)); hi = juce::jmax (hi, analysis.midi (f)); }
    if (lo > hi) { lo = 55.0f; hi = 72.0f; }

    const float hoogte = (float) (getHeight() - linealHoogte);
    pxPerSemi = juce::jlimit (8.0f, 36.0f, hoogte / (hi - lo + 8.0f));
    topMidi = hi + ((hoogte / pxPerSemi) - (hi - lo)) * 0.5f;

    // tijd: van de eerste tot de laatste noot (zang begint vaak niet bij 0:00)
    double t0 = 0.0, t1 = frameTijd ((double) analysis.frames.size());
    if (! notes.empty())
    {
        t0 = frameTijd (notes.front().outStart);
        t1 = frameTijd (notes.back().outEnd);
    }
    const double marge = juce::jmax (0.3, (t1 - t0) * 0.03);
    t0 = juce::jmax (0.0, t0 - marge);
    t1 += marge;
    pxPerSec = juce::jlimit (5.0, 2000.0, (getWidth() - toetsBreedte - 10) / juce::jmax (0.5, t1 - t0));
    viewStart = t0;
    volgAfspeelkop = true;
    repaint();
}

void NoteCanvas::toonMenu (int idx, juce::Point<float> waar)
{
    if (idx >= 0 && std::find (selectie.begin(), selectie.end(), idx) == selectie.end())
        selecteer (idx, false);

    const bool alles = selectie.empty();
    juce::PopupMenu m;
    m.addSectionHeader (alles ? "Alle noten" : (selectie.size() == 1 ? juce::String ("Deze noot") : juce::String (selectie.size()) + " noten"));
    m.addItem (1, "Op toon trekken");
    m.addItem (2, "Wiebelen half rechttrekken");
    m.addItem (3, "Wiebelen helemaal rechttrekken");
    m.addItem (4, "Wiebelen terugzetten");
    m.addSeparator();
    m.addItem (5, "Octaaf omhoog");
    m.addItem (6, "Octaaf omlaag");
    m.addSeparator();
    juce::PopupMenu ov;
    ov.addItem (20, "Geen");
    ov.addItem (21, "Kort (60 ms)");
    ov.addItem (22, "Middel (120 ms)");
    ov.addItem (23, "Lang (250 ms)");
    m.addSubMenu ("Overgang", ov);
    juce::PopupMenu fo;
    fo.addItem (30, "Donkerder (-3)");
    fo.addItem (31, "Normaal (0)");
    fo.addItem (32, "Lichter (+3)");
    m.addSubMenu ("Formant", fo);
    m.addSeparator();
    m.addItem (10, "Knip hier", idx >= 0);
    m.addItem (11, "Samenvoegen met volgende", idx >= 0 && idx + 1 < (int) notes.size());
    m.addItem (12, "Geselecteerde samenvoegen", selectie.size() >= 2);
    m.addItem (13, "Timing terugzetten");
    m.addSeparator();
    m.addItem (7, "Alles terug naar origineel");
    if (instellingen->uitlegVerborgen() || uitlegWeg)
    {
        m.addSeparator();
        m.addItem (40, "Uitleg weer tonen");
    }

    m.showMenuAsync (juce::PopupMenu::Options(), [this, idx, waar] (int r)
    {
        switch (r)
        {
            case 1: allesOpToon(); break;
            case 2: bewerkSelectie ([] (pc::Note& n) { n.drift = 0.5f; }); break;
            case 3: bewerkSelectie ([] (pc::Note& n) { n.drift = 1.0f; }); break;
            case 4: bewerkSelectie ([] (pc::Note& n) { n.drift = 0.0f; }); break;
            case 5: bewerkSelectie ([] (pc::Note& n) { n.shift += 12.0f; }); break;
            case 6: bewerkSelectie ([] (pc::Note& n) { n.shift -= 12.0f; }); break;
            case 20: case 21: case 22: case 23:
            {
                const float ms = r == 20 ? 0.0f : r == 21 ? 60.0f : r == 22 ? 120.0f : 250.0f;
                bewerkSelectie ([ms] (pc::Note& n) { n.overgang = ms; });
                break;
            }
            case 30: case 31: case 32:
            {
                const float f = r == 30 ? -3.0f : r == 31 ? 0.0f : 3.0f;
                bewerkSelectie ([f] (pc::Note& n) { n.formant = f; });
                break;
            }
            case 10: knipOp (idx, waar.x); break;
            case 11: selectie = { idx, idx + 1 }; samenvoegen(); break;
            case 12: samenvoegen(); break;
            case 40: instellingen->zetUitlegVerborgen (false); uitlegWeg = false; repaint(); break;
            case 13: bewerkSelectie ([] (pc::Note& n) { n.outStart = n.startFrame; n.outEnd = n.endFrame; }); break;
            case 7:
                bewerkSelectie ([] (pc::Note& n)
                {
                    n.shift = n.drift = n.formant = n.overgang = 0.0f;
                    n.outStart = n.startFrame; n.outEnd = n.endFrame;
                });
                break;
            default: break;
        }
        if (r != 0 && onSelectieVeranderd) onSelectieVeranderd();
    });
}

// ===========================================================================
// Muis en toetsenbord
// ===========================================================================
void NoteCanvas::updateCursor (juce::Point<float> p)
{
    auto c = juce::MouseCursor::NormalCursor;
    const int idx = nootOnder (p);
    if (gereedschap == Gereedschap::Knip)
        c = idx >= 0 ? juce::MouseCursor::IBeamCursor : juce::MouseCursor::NormalCursor;
    else if (gereedschap == Gereedschap::Tijd && idx >= 0)
    {
        auto r = nootRect (notes[(size_t) idx]);
        const bool rand = p.x - r.getX() < 7.0f || r.getRight() - p.x < 7.0f;
        c = rand ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::DraggingHandCursor;
    }
    else if (gereedschap == Gereedschap::Pitch && idx >= 0)
        c = juce::MouseCursor::UpDownResizeCursor;
    setMouseCursor (c);
}

void NoteCanvas::mouseMove (const juce::MouseEvent& e)
{
    muis = e.position;
    updateCursor (muis);
    if (gereedschap != Gereedschap::Pitch || ! uitlegVak.isEmpty()) repaint();
}

void NoteCanvas::mouseExit (const juce::MouseEvent&)
{
    muis = { -1.0f, -1.0f };
    repaint();
}

void NoteCanvas::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const auto p = e.position;
    sleepStart = p;
    sleepViewStart = viewStart;
    sleepPps = pxPerSec;
    sleepTop = topMidi;
    aanHetSlepen = false;

    // uitleg-vak: kruisje / "Niet meer tonen"
    if (! uitlegVak.isEmpty() && uitlegVak.contains (p))
    {
        if (uitlegNooit.contains (p))      instellingen->zetUitlegVerborgen (true);
        else if (uitlegSluit.contains (p)) uitlegWeg = true;
        sleep = Sleep::Geen;
        repaint();
        return;
    }

    // middelste muisknop: schuiven in alle richtingen
    if (e.mods.isMiddleButtonDown())
    {
        sleep = Sleep::Pan;
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        return;
    }

    // Cmd + rechts slepen: inzoomen op een vak (zonder slepen: terug naar vorige zoom)
    if (e.mods.isPopupMenu() && e.mods.isCommandDown())
    {
        sleep = Sleep::ZoomVak;
        rubberRect = {};
        return;
    }

    // schuif/zoombalk helemaal bovenaan
    if (p.y < scrollHoogte && p.x >= toetsBreedte)
    {
        const float bx = (float) toetsBreedte, bw = (float) (getWidth() - toetsBreedte - 4);
        const double totaal = juce::jmax (totaleDuur(), tijdVoorX ((float) getWidth()));
        const float g1 = bx + (float) (viewStart / totaal) * bw;
        const float g2 = bx + (float) (tijdVoorX ((float) getWidth()) / totaal) * bw;
        if (std::abs (p.x - g1) < 6.0f)      sleep = Sleep::ScrollLinks;
        else if (std::abs (p.x - g2) < 6.0f) sleep = Sleep::ScrollRechts;
        else
        {
            if (p.x < g1 || p.x > g2)   // naast de greep: daarheen springen
            {
                const double zicht = (getWidth() - toetsBreedte) / pxPerSec;
                viewStart = juce::jmax (0.0, (p.x - bx) / bw * totaal - zicht * 0.5);
                sleepViewStart = viewStart;
            }
            sleep = Sleep::ScrollGreep;
        }
        volgAfspeelkop = false;
        repaint();
        return;
    }

    // lineaal: klikken/slepen = positie, Cmd+slepen = tijdselectie
    if (p.y < linealHoogte && p.x >= toetsBreedte)
    {
        const double t = juce::jmax (0.0, snapTijd (tijdVoorX (p.x), e.mods.isAltDown()));
        if (e.mods.isCommandDown())
        {
            sleep = Sleep::TijdSelectie;
            tijdSelectie = { t, t };
        }
        else
        {
            sleep = Sleep::Positie;
            proc.zetAfspeelPositie (t);
        }
        repaint();
        return;
    }
    if (p.x < toetsBreedte || p.y < linealHoogte) return;

    const int idx = nootOnder (p);
    sleep = Sleep::Geen;

    if (e.mods.isPopupMenu())
    {
        toonMenu (idx, p);
        return;
    }

    if (idx < 0)
    {
        if (! e.mods.isShiftDown()) selecteer (-1, false);
        sleep = Sleep::Vak;
        sleepStart = p;
        rubberRect = {};
        return;
    }

    if (gereedschap == Gereedschap::Knip)
    {
        knipOp (idx, p.x);
        return;
    }

    const bool alGeselecteerd = std::find (selectie.begin(), selectie.end(), idx) != selectie.end();
    if (e.mods.isShiftDown() || e.mods.isCommandDown()) selecteer (idx, true);
    else if (! alGeselecteerd) selecteer (idx, false);

    sleepNoot = idx;
    sleepStart = p;
    {
        const juce::ScopedLock sl (proc.modelLock);
        sleepKopie = proc.notes;
    }

    if (gereedschap == Gereedschap::Tijd)
    {
        auto r = nootRect (notes[(size_t) idx]);
        if (p.x - r.getX() < 7.0f)            sleep = Sleep::RandLinks;
        else if (r.getRight() - p.x < 7.0f)   sleep = Sleep::RandRechts;
        else                                   sleep = Sleep::Verplaats;
    }
    else
    {
        sleep = Sleep::Pitch;
        sleepStartShift.clear();
        for (int i : selectie) sleepStartShift.push_back (notes[(size_t) i].shift);
    }
}

void NoteCanvas::mouseDrag (const juce::MouseEvent& e)
{
    muis = e.position;
    const auto dd = e.position - sleepStart;

    switch (sleep)
    {
        case Sleep::Pan:
            viewStart = juce::jmax (0.0, sleepViewStart - dd.x / pxPerSec);
            topMidi = juce::jlimit (20.0f, 130.0f, sleepTop + dd.y / pxPerSemi);
            volgAfspeelkop = false;
            repaint();
            return;
        case Sleep::ZoomVak:
            rubberRect = juce::Rectangle<float> (sleepStart, e.position);
            repaint();
            return;
        case Sleep::Positie:
            proc.zetAfspeelPositie (juce::jmax (0.0, snapTijd (tijdVoorX (e.position.x), e.mods.isAltDown())));
            repaint();
            return;
        case Sleep::TijdSelectie:
        {
            const double t0 = juce::jmax (0.0, snapTijd (tijdVoorX (sleepStart.x), e.mods.isAltDown()));
            const double t1 = juce::jmax (0.0, snapTijd (tijdVoorX (e.position.x), e.mods.isAltDown()));
            tijdSelectie = { juce::jmin (t0, t1), juce::jmax (t0, t1) };
            selectie.clear();
            for (int i = 0; i < (int) notes.size(); ++i)
                if (frameTijd (notes[(size_t) i].outEnd) > tijdSelectie.getStart()
                    && frameTijd (notes[(size_t) i].outStart) < tijdSelectie.getEnd())
                    selectie.push_back (i);
            if (onSelectieVeranderd) onSelectieVeranderd();
            repaint();
            return;
        }
        case Sleep::ScrollGreep:
        case Sleep::ScrollLinks:
        case Sleep::ScrollRechts:
        {
            const float bw = (float) (getWidth() - toetsBreedte - 4);
            const double totaal = juce::jmax (totaleDuur(), sleepViewStart + (getWidth() - toetsBreedte) / sleepPps);
            const double dt = dd.x / bw * totaal;
            const double zichtOud = (getWidth() - toetsBreedte) / sleepPps;
            if (sleep == Sleep::ScrollGreep)
                viewStart = juce::jmax (0.0, sleepViewStart + dt);
            else if (sleep == Sleep::ScrollLinks)
            {
                const double eind = sleepViewStart + zichtOud;
                const double start = juce::jlimit (0.0, eind - 0.05, sleepViewStart + dt);
                pxPerSec = juce::jlimit (5.0, 4000.0, (getWidth() - toetsBreedte) / (eind - start));
                viewStart = juce::jmax (0.0, eind - (getWidth() - toetsBreedte) / pxPerSec);
            }
            else
            {
                const double eind = juce::jmax (sleepViewStart + 0.05, sleepViewStart + zichtOud + dt);
                pxPerSec = juce::jlimit (5.0, 4000.0, (getWidth() - toetsBreedte) / (eind - sleepViewStart));
            }
            volgAfspeelkop = false;
            repaint();
            return;
        }
        default: break;
    }

    if (sleep == Sleep::Vak)
    {
        rubberRect = juce::Rectangle<float> (sleepStart, e.position);
        selectie.clear();
        for (int i = 0; i < (int) notes.size(); ++i)
            if (nootRect (notes[(size_t) i]).intersects (rubberRect))
                selectie.push_back (i);
        if (onSelectieVeranderd) onSelectieVeranderd();
        repaint();
        return;
    }

    if (sleep == Sleep::Geen || sleepNoot < 0 || sleepNoot >= (int) sleepKopie.size()) return;

    const auto d = e.position - sleepStart;
    if (! aanHetSlepen)
    {
        if (std::abs (d.x) < 3.0f && std::abs (d.y) < 3.0f) return;
        proc.bewaarVoorUndo();
        aanHetSlepen = true;
    }

    if (sleep == Sleep::Pitch)
    {
        // de noot onder de muis bepaalt de stap; Alt/Option = vrij (zonder vastklikken)
        auto it = std::find (selectie.begin(), selectie.end(), sleepNoot);
        if (it == selectie.end()) return;
        const float ankerShift = sleepStartShift[(size_t) (it - selectie.begin())];
        const float startDoel = sleepKopie[(size_t) sleepNoot].detected + ankerShift;
        float doel = startDoel - d.y / pxPerSemi;
        if (! e.mods.isAltDown()) doel = proc.dichtstbijzijndeToon (doel);
        const float delta = doel - startDoel;

        const juce::ScopedLock sl (proc.modelLock);
        for (size_t k = 0; k < selectie.size(); ++k)
        {
            const int i = selectie[k];
            if (i < (int) proc.notes.size())
                proc.notes[(size_t) i].shift = sleepStartShift[k] + delta;
        }
        ++proc.modelVersion;
    }
    else
    {
        // timing: verplaatsen of een rand verslepen (alleen deze noot)
        const double df = d.x / pxPerSec * fps();
        auto kopie = sleepKopie;
        const auto& n = kopie[(size_t) sleepNoot];
        double s = n.outStart, en = n.outEnd;
        const bool vrij = e.mods.isAltDown();
        auto snapF = [&] (double frame) { return snapTijd (frame / fps(), vrij) * fps(); };
        if (sleep == Sleep::Verplaats)       { const double ns = snapF (s + df); en += ns - s; s = ns; }
        else if (sleep == Sleep::RandLinks)  { s = snapF (s + df); }
        else                                 { en = snapF (en + df); }
        pc::zetTijd (kopie, sleepNoot, s, en, (int) analysis.frames.size());

        const juce::ScopedLock sl (proc.modelLock);
        if (proc.notes.size() == kopie.size())
            proc.notes = kopie;
        ++proc.modelVersion;
    }
    haalModelOp();
    repaint();
}

void NoteCanvas::mouseUp (const juce::MouseEvent& e)
{
    if (sleep == Sleep::ZoomVak)
    {
        if (rubberRect.getWidth() > 8.0f)
            zoomNaar (tijdVoorX (rubberRect.getX()), tijdVoorX (rubberRect.getRight()),
                      rubberRect.getHeight() > 8.0f ? midiVoorY (rubberRect.getBottom()) : 0.0f,
                      rubberRect.getHeight() > 8.0f ? midiVoorY (rubberRect.getY()) : 0.0f);
        else if (! zoomGeschiedenis.empty())
        {
            const auto z = zoomGeschiedenis.back();   // terug naar de vorige zoom
            zoomGeschiedenis.pop_back();
            viewStart = z.start; pxPerSec = z.pps; topMidi = z.top; pxPerSemi = z.semi;
        }
        else
            passend();
        rubberRect = {};
    }
    if (sleep == Sleep::Pan) updateCursor (e.position);
    if (aanHetSlepen) proc.vraagRender();
    aanHetSlepen = false;
    sleep = Sleep::Geen;
    sleepNoot = -1;
    repaint();
}

void NoteCanvas::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (e.position.y < linealHoogte)
    {
        tijdSelectie = {};
        repaint();
        return;
    }
    if (gereedschap != Gereedschap::Pitch) return;
    const int idx = nootOnder (e.position);
    if (idx < 0) return;
    selecteer (idx, false);
    allesOpToon();   // alleen deze noot, want die is geselecteerd
}

void NoteCanvas::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
    {
        zoomRond (1.0 + w.deltaY * 1.5, e.position.x);   // horizontaal zoomen rond de muis
    }
    else if (e.mods.isAltDown())
    {
        const float m = midiVoorY (e.position.y);
        pxPerSemi = juce::jlimit (6.0f, 60.0f, pxPerSemi * (1.0f + w.deltaY * 1.5f));
        topMidi = m + (e.position.y - linealHoogte) / pxPerSemi;
    }
    else if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
    {
        const float d = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
        viewStart = juce::jmax (0.0, viewStart - d * 400.0 / pxPerSec);
        volgAfspeelkop = false;
    }
    else
    {
        topMidi = juce::jlimit (20.0f, 120.0f, topMidi + w.deltaY * 12.0f);
    }
    repaint();
}

void NoteCanvas::mouseMagnify (const juce::MouseEvent& e, float scale)
{
    const double t = tijdVoorX (e.position.x);
    pxPerSec = juce::jlimit (5.0, 4000.0, pxPerSec * scale);
    viewStart = juce::jmax (0.0, t - (e.position.x - toetsBreedte) / pxPerSec);
    repaint();
}

bool NoteCanvas::keyPressed (const juce::KeyPress& k)
{
    const auto mods = k.getModifiers();
    if (k == juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0))
    {
        selectie.clear();
        for (int i = 0; i < (int) notes.size(); ++i) selectie.push_back (i);
        if (onSelectieVeranderd) onSelectieVeranderd();
        repaint();
        return true;
    }
    if (k.getKeyCode() == 'Z' && mods.isCommandDown())
    {
        if (mods.isShiftDown()) proc.redo(); else proc.undo();
        return true;
    }
    if (! mods.isAnyModifierKeyDown() || mods.isShiftDown())
    {
        const auto ch = k.getTextCharacter();
        if (ch == '1') { zetGereedschap (Gereedschap::Pitch); return true; }
        if (ch == '2') { zetGereedschap (Gereedschap::Tijd);  return true; }
        if (ch == '3') { zetGereedschap (Gereedschap::Knip);  return true; }
        if (ch == 'j' || ch == 'J') { samenvoegen(); return true; }
    }
    if (k.getKeyCode() == juce::KeyPress::upKey)   { verschuifSelectie (mods.isAltDown() ? 0.1f : 1.0f);  return true; }
    if (k.getKeyCode() == juce::KeyPress::downKey) { verschuifSelectie (mods.isAltDown() ? -0.1f : -1.0f); return true; }
    if (k.getKeyCode() == juce::KeyPress::deleteKey || k.getKeyCode() == juce::KeyPress::backspaceKey)
    {
        if (! selectie.empty())
            bewerkSelectie ([] (pc::Note& n)
            {
                n.shift = n.drift = n.formant = n.overgang = 0.0f;
                n.outStart = n.startFrame; n.outEnd = n.endFrame;
            });
        return true;
    }
    if (k.getKeyCode() == juce::KeyPress::pageUpKey || k.getKeyCode() == juce::KeyPress::pageDownKey)
    {
        const float x = (muis.x >= toetsBreedte) ? muis.x : (float) (toetsBreedte + getWidth()) * 0.5f;
        zoomRond (k.getKeyCode() == juce::KeyPress::pageUpKey ? 1.4 : 1.0 / 1.4, x);
        return true;
    }
    if (k.getKeyCode() == juce::KeyPress::homeKey)
    {
        proc.zetAfspeelPositie (0.0);
        viewStart = 0.0;
        repaint();
        return true;
    }
    if (k.getKeyCode() == juce::KeyPress::endKey && ! notes.empty())
    {
        proc.zetAfspeelPositie (frameTijd (notes.back().outEnd));
        viewStart = juce::jmax (0.0, frameTijd (notes.back().outEnd) - (getWidth() - toetsBreedte) * 0.8 / pxPerSec);
        repaint();
        return true;
    }
    if (k.getTextCharacter() == 'Z' && mods.isShiftDown() && ! mods.isCommandDown())
    {
        // inzoomen op de selectie (of de tijdselectie)
        double t0 = 1e9, t1 = -1.0; float lo = 200.0f, hi = -200.0f;
        for (int i : selectie)
            if (i < (int) notes.size())
            {
                const auto& n = notes[(size_t) i];
                t0 = juce::jmin (t0, frameTijd (n.outStart)); t1 = juce::jmax (t1, frameTijd (n.outEnd));
                lo = juce::jmin (lo, n.target()); hi = juce::jmax (hi, n.target());
            }
        if (t1 < 0.0 && ! tijdSelectie.isEmpty()) { t0 = tijdSelectie.getStart(); t1 = tijdSelectie.getEnd(); }
        if (t1 > t0)
        {
            const double marge = (t1 - t0) * 0.08 + 0.1;
            zoomNaar (t0 - marge, t1 + marge, hi > lo - 1.0f ? lo - 4.0f : 0.0f, hi > lo - 1.0f ? hi + 4.0f : 0.0f);
        }
        return true;
    }
    // Spatiebalk: in FL is die van FL zelf (play/stop van je project). Alleen in de losse
    // app (zonder FL) bedient hij het afspelen in OGV Pitch.
    if (k.getKeyCode() == juce::KeyPress::spaceKey)
    {
        if (proc.wrapperType != juce::AudioProcessor::wrapperType_Standalone)
            return false;   // doorgeven aan FL
        if (proc.isAanHetAfspelen()) proc.stopAfspelen(); else proc.startAfspelen();
        return true;
    }
    if (k.getKeyCode() == juce::KeyPress::escapeKey) { selecteer (-1, false); tijdSelectie = {}; repaint(); return true; }
    return false;
}
