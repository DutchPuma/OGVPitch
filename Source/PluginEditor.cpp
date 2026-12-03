#include "PluginEditor.h"

ToonvormEditor::ToonvormEditor (ToonvormProcessor& p)
    : AudioProcessorEditor (p), proc (p), canvas (p), live (p),
      midiKnop ("MIDI", [&p] { return p.nieuwExportBestand ("melodie", ".mid"); },
                [&p] (const juce::File& f) { return p.schrijfMidi (f); }),
      audioKnop ("Sleep naar FL", [&p] { return p.nieuwExportBestand ("zang", ".wav"); },
                 [&p] (const juce::File& f) { return p.schrijfAudio (f); })
{
    setLookAndFeel (&look);

    addAndMakeVisible (canvas);
    addAndMakeVisible (live);

    opnemen.setClickingTogglesState (false);
    opnemen.setTooltip ("OGV Pitch luistert vanzelf mee als hij leeg is: druk in FL op play en daarna op stop. "
                        "Met deze knop begin je opnieuw of zet je het meeluisteren uit.");
    opnemen.onClick = [this]
    {
        const auto st = proc.getStatus();
        if (st == ToonvormProcessor::Status::Opnemen || st == ToonvormProcessor::Status::KlaarOmOpTeNemen)
            proc.stopOpname();
        else
            proc.startOpname();
        werkKnoppenBij();
    };

    openKnop.setTooltip ("Open een audiobestand. Je kunt een bestand ook gewoon in dit venster slepen "
                         "(uit de FL-browser of uit Finder).");
    openKnop.onClick = [this]
    {
        openChooser = std::make_unique<juce::FileChooser> ("Zang openen", juce::File(), "*.wav;*.aif;*.aiff;*.mp3;*.flac;*.ogg;*.m4a");
        openChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                  [this] (const juce::FileChooser& fc)
        {
            if (fc.getResult().existsAsFile()) laad (fc.getResult());
        });
    };

    afspeelKnop.setTooltip ("Speel de (bewerkte) zang af in OGV Pitch zelf. Klik in de tijdbalk bovenaan "
                            "om te kiezen waar hij begint. (De spatiebalk is van FL: die speelt je project af. "
                            "Druk je op play in FL, dan stopt dit afspelen vanzelf.)");
    afspeelKnop.onClick = [this]
    {
        if (proc.isAanHetAfspelen()) proc.stopAfspelen(); else proc.startAfspelen();
        werkKnoppenBij();
    };

    opslaanKnop.setTooltip ("Schrijf de bewerkte zang terug in het geopende bestand. "
                            "Het origineel blijft bewaard als \"(origineel)\". "
                            "Is het geen WAV of AIFF, dan komt er een nieuw WAV-bestand naast.");
    opslaanKnop.onClick = [this]
    {
        juce::String melding;
        const bool ok = proc.slaOpInOrigineel (melding);
        juce::AlertWindow::showMessageBoxAsync (ok ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon,
                                                ok ? "Opgeslagen" : "Niet opgeslagen", melding, "OK", this);
    };

    midiKnop.setTooltip ("Melodie als MIDI. Sleep deze knop naar de piano roll of playlist van FL Studio, "
                         "of klik om een .mid-bestand op te slaan.");
    audioKnop.groot = true;
    audioKnop.setColour (juce::TextButton::buttonColourId, kleur::mint.withAlpha (0.22f));
    audioKnop.setTooltip ("Pak deze knop vast en sleep hem naar je playlist: daar komt de bewerkte zang als nieuwe clip. "
                          "Laat los bij maat 1, dan staat alles precies op de goede plek. "
                          "(Een bestand dat je erin had gesleept begint bij het begin van dat bestand.) "
                          "Klikken = opslaan waar je wilt. Elke keer slepen maakt een nieuw bestand in Muziek > OGV Pitch.");

    opToon.setTooltip ("Trek de geselecteerde noten (of alles) naar de dichtstbijzijnde toon in de gekozen toonsoort. "
                       "Tip: dubbelklik op een noot doet hetzelfde voor één noot.");
    opToon.onClick = [this] { canvas.allesOpToon(); };

    undoKnop.setTooltip ("Ongedaan maken (Cmd+Z)");
    undoKnop.onClick = [this] { proc.undo(); };
    redoKnop.setTooltip ("Opnieuw (Cmd+Shift+Z)");
    redoKnop.onClick = [this] { proc.redo(); };

    passendKnop.setTooltip ("Alles in beeld");
    passendKnop.onClick = [this] { canvas.passend(); };

    wisKnop.setTooltip ("Opname en bewerkingen weggooien");
    wisKnop.onClick = [this]
    {
        juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::WarningIcon, "Alles wissen?",
            "De opname en al je bewerkingen in deze OGV Pitch worden weggegooid.", "Wissen", "Annuleren", this,
            juce::ModalCallbackFunction::create ([this] (int r) { if (r == 1) proc.wisAlles(); }));
    };

    const char* tonen[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    for (int i = 0; i < 12; ++i) toonsoort.addItem (tonen[i], i + 1);
    toonsoort.setSelectedId (proc.grondtoon.load() + 1, juce::dontSendNotification);
    toonsoort.setTooltip ("Grondtoon van de beat");
    toonsoort.onChange = [this] { proc.grondtoon.store (toonsoort.getSelectedId() - 1); };

    schaal.addItem ("Chromatisch", 1);
    schaal.addItem ("Majeur", 2);
    schaal.addItem ("Mineur", 3);
    schaal.setSelectedId (proc.schaal.load() + 1, juce::dontSendNotification);
    schaal.setTooltip ("Chromatisch = elke halve toon. Majeur/Mineur = alleen tonen uit de toonsoort.");
    schaal.onChange = [this]
    {
        proc.schaal.store (schaal.getSelectedId() - 1);
        toonsoort.setEnabled (schaal.getSelectedId() != 1);
    };
    toonsoort.setEnabled (schaal.getSelectedId() != 1);

    // --- gereedschappen ---
    pitchKnop.setTooltip ("Pitch (1): noten omhoog/omlaag slepen. Dubbelklik = op toon.");
    tijdKnop.setTooltip ("Tijd (2): noot verplaatsen in de tijd, of een rand slepen om hem langer/korter te maken.");
    knipKnop.setTooltip ("Knip (3): klik in een noot om hem in tweeën te knippen.");
    for (auto* b2 : { &pitchKnop, &tijdKnop, &knipKnop })
    {
        b2->setClickingTogglesState (true);
        b2->setRadioGroupId (1001);
    }
    pitchKnop.onClick = [this] { if (pitchKnop.getToggleState()) canvas.zetGereedschap (NoteCanvas::Gereedschap::Pitch); };
    tijdKnop.onClick  = [this] { if (tijdKnop.getToggleState())  canvas.zetGereedschap (NoteCanvas::Gereedschap::Tijd); };
    knipKnop.onClick  = [this] { if (knipKnop.getToggleState())  canvas.zetGereedschap (NoteCanvas::Gereedschap::Knip); };
    pitchKnop.setToggleState (true, juce::dontSendNotification);
    canvas.onGereedschapVeranderd = [this]
    {
        const auto g = canvas.getGereedschap();
        pitchKnop.setToggleState (g == NoteCanvas::Gereedschap::Pitch, juce::dontSendNotification);
        tijdKnop.setToggleState  (g == NoteCanvas::Gereedschap::Tijd,  juce::dontSendNotification);
        knipKnop.setToggleState  (g == NoteCanvas::Gereedschap::Knip,  juce::dontSendNotification);
    };

    maakSchuif (recht, rechtLabel, NoteCanvas::Eigenschap::Rechttrekken, 0.0, 100.0, 1.0, " %",
                "Trek het wiebelen (vibrato, uitschieters) binnen de noten recht.");
    maakSchuif (overgang, overgangLabel, NoteCanvas::Eigenschap::Overgang, 0.0, 400.0, 5.0, " ms",
                "Hoe lang de toon glijdt vanaf de vorige noot. 0 = natuurlijk.");
    maakSchuif (formant, formantLabel, NoteCanvas::Eigenschap::Formant, -12.0, 12.0, 0.1, " st",
                "Klankkleur van de stem: min = donkerder/voller, plus = lichter/jonger. De toon blijft hetzelfde.");

    snapKeuze.addItem ("Snap: uit", (int) NoteCanvas::Snap::Geen);
    snapKeuze.addItem ("Snap: stap (1/16)", (int) NoteCanvas::Snap::Stap);
    snapKeuze.addItem ("Snap: halve tel", (int) NoteCanvas::Snap::HalveTel);
    snapKeuze.addItem ("Snap: tel", (int) NoteCanvas::Snap::Tel);
    snapKeuze.addItem ("Snap: maat", (int) NoteCanvas::Snap::Maat);
    snapKeuze.setSelectedId ((int) canvas.getSnap(), juce::dontSendNotification);
    snapKeuze.setTooltip ("Waar noten en de positiemarker op vastklikken bij verplaatsen, oprekken en knippen. "
                          "Houd Option (Alt) ingedrukt om tijdelijk vrij te bewegen.");
    snapKeuze.onChange = [this] { canvas.zetSnap ((NoteCanvas::Snap) snapKeuze.getSelectedId()); };

    samenKnop.setTooltip ("Voeg de geselecteerde noten samen tot één noot (J)");
    samenKnop.onClick = [this] { canvas.samenvoegen(); };

    canvas.onSelectieVeranderd = [this] { schuivenVerversen = true; };

    statusLabel.setColour (juce::Label::textColourId, kleur::tekstZacht);
    statusLabel.setFont (juce::FontOptions (12.0f));
    statusLabel.setJustificationType (juce::Justification::centredRight);

    for (juce::Component* c : { (juce::Component*) &opnemen, (juce::Component*) &opToon, (juce::Component*) &undoKnop,
                                (juce::Component*) &redoKnop, (juce::Component*) &passendKnop, (juce::Component*) &wisKnop,
                                (juce::Component*) &toonsoort, (juce::Component*) &schaal, (juce::Component*) &statusLabel,
                                (juce::Component*) &pitchKnop, (juce::Component*) &tijdKnop, (juce::Component*) &knipKnop,
                                (juce::Component*) &recht, (juce::Component*) &rechtLabel,
                                (juce::Component*) &overgang, (juce::Component*) &overgangLabel,
                                (juce::Component*) &formant, (juce::Component*) &formantLabel,
                                (juce::Component*) &samenKnop, (juce::Component*) &midiKnop,
                                (juce::Component*) &audioKnop, (juce::Component*) &openKnop, (juce::Component*) &afspeelKnop,
                                (juce::Component*) &opslaanKnop, (juce::Component*) &snapKeuze })
        addAndMakeVisible (c);

    logoPlek.setInterceptsMouseClicks (false, false);
    addAndMakeVisible (logoPlek);

    // vrij schalen: aan de hoek slepen (of aan de rand van het FL-venster)
    setResizable (true, true);
    setResizeLimits (560, 380, 5000, 3000);
    setSize (juce::jlimit (560, 5000, proc.editorBreedte.load()), juce::jlimit (380, 3000, proc.editorHoogte.load()));

    werkKnoppenBij();
    startTimerHz (10);
}

void ToonvormEditor::maakSchuif (juce::Slider& sl, juce::Label& lb, NoteCanvas::Eigenschap e, double min, double max,
                                 double stap, const juce::String& suffix, const juce::String& tip)
{
    sl.setSliderStyle (juce::Slider::LinearHorizontal);
    sl.setTextBoxStyle (juce::Slider::TextBoxRight, false, 58, 20);
    sl.setRange (min, max, stap);
    sl.setTextValueSuffix (suffix);
    sl.setTooltip (tip + " Werkt op de selectie, of op alles als niets geselecteerd is.");
    if (min < 0.0) sl.setDoubleClickReturnValue (true, 0.0);
    // procenten bij rechttrekken: schuif 0..100 -> 0..1
    const double schaalFactor = e == NoteCanvas::Eigenschap::Rechttrekken ? 0.01 : 1.0;
    sl.onDragStart = [this] { canvas.schuifStart(); };
    sl.onValueChange = [this, &sl, e, schaalFactor]
    {
        if (! sl.isMouseButtonDown()) canvas.schuifStart();   // getypt of dubbelklik
        canvas.schuifWaarde (e, (float) (sl.getValue() * schaalFactor));
        if (! sl.isMouseButtonDown()) canvas.schuifEind();
    };
    sl.onDragEnd = [this] { canvas.schuifEind(); };
    lb.setColour (juce::Label::textColourId, kleur::tekstZacht);
    lb.setFont (juce::FontOptions (12.0f));
    lb.setJustificationType (juce::Justification::centredRight);
}

void ToonvormEditor::werkSchuivenBij()
{
    if (recht.isMouseButtonDown() || overgang.isMouseButtonDown() || formant.isMouseButtonDown()) return;
    recht.setValue (canvas.waardeVanSelectie (NoteCanvas::Eigenschap::Rechttrekken) * 100.0, juce::dontSendNotification);
    overgang.setValue (canvas.waardeVanSelectie (NoteCanvas::Eigenschap::Overgang), juce::dontSendNotification);
    formant.setValue (canvas.waardeVanSelectie (NoteCanvas::Eigenschap::Formant), juce::dontSendNotification);
}

ToonvormEditor::~ToonvormEditor()
{
    setLookAndFeel (nullptr);
}

void ToonvormEditor::paint (juce::Graphics& g)
{
    g.fillAll (kleur::achtergrond);

    // de twee balken (kunnen bij een smal venster uit meerdere rijen bestaan)
    g.setColour (kleur::paneel);
    g.fillRect (kopGebied);
    g.setColour (kleur::paneelLicht.withAlpha (0.55f));
    g.fillRect (balkGebied);
    g.setColour (kleur::lijn);
    g.drawHorizontalLine (kopGebied.getBottom() - 1, 0.0f, (float) getWidth());
    g.drawHorizontalLine (balkGebied.getBottom() - 1, 0.0f, (float) getWidth());

    // logo: een golfje dat een rechte lijn wordt
    auto plek = logoPlek.getBounds().toFloat();
    auto logo = plek.removeFromLeft (34.0f).reduced (2.0f, 6.0f);
    juce::Path golf;
    golf.startNewSubPath (logo.getX(), logo.getCentreY());
    for (int i = 1; i <= 24; ++i)
    {
        const float t = i / 24.0f;
        const float amp = (1.0f - t) * logo.getHeight() * 0.45f;
        golf.lineTo (logo.getX() + t * logo.getWidth(), logo.getCentreY() + std::sin (t * 12.0f) * amp);
    }
    g.setColour (kleur::mint);
    g.strokePath (golf, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (plek.getWidth() > 60.0f)
    {
        plek.removeFromLeft (6.0f);
        g.setColour (kleur::tekst);
        g.setFont (juce::FontOptions (19.0f, juce::Font::bold).withKerningFactor (0.12f));
        g.drawText ("OGV PITCH", plek.removeFromTop (plek.getHeight() * 0.62f).toNearestInt(), juce::Justification::bottomLeft);
        g.setColour (kleur::tekstZacht);
        g.setFont (juce::FontOptions (10.0f).withKerningFactor (0.1f));
        g.drawText ("PITCH EDITOR", plek.toNearestInt(), juce::Justification::topLeft);
    }
}

void ToonvormEditor::paintOverChildren (juce::Graphics& g)
{
    // rode stip in de opnameknop, driehoekje in de afspeelknop
    const auto st = proc.getStatus();
    const bool rec = st == ToonvormProcessor::Status::Opnemen || st == ToonvormProcessor::Status::KlaarOmOpTeNemen;
    auto b = opnemen.getBounds().toFloat();
    const float d = 10.0f;
    const bool knipper = rec && (juce::Time::getMillisecondCounter() / 400) % 2 == 0;
    g.setColour (kleur::opname.withAlpha (knipper ? 0.35f : 1.0f));
    g.fillEllipse (b.getX() + 12.0f, b.getCentreY() - d * 0.5f, d, d);

    auto a = afspeelKnop.getBounds().toFloat();
    g.setColour (afspeelKnop.isEnabled() ? kleur::mint : kleur::tekstZacht.withAlpha (0.4f));
    if (proc.isAanHetAfspelen())
        g.fillRect (a.getX() + 11.0f, a.getCentreY() - 5.0f, 10.0f, 10.0f);
    else
    {
        juce::Path tri;
        tri.addTriangle (a.getX() + 12.0f, a.getCentreY() - 6.0f, a.getX() + 12.0f, a.getCentreY() + 6.0f,
                         a.getX() + 22.0f, a.getCentreY());
        g.fillPath (tri);
    }

    if (sleepErboven)
    {
        auto r = getLocalBounds().toFloat().reduced (8.0f);
        g.setColour (kleur::mint.withAlpha (0.12f));
        g.fillRoundedRectangle (r, 14.0f);
        g.setColour (kleur::mint);
        g.drawRoundedRectangle (r, 14.0f, 3.0f);
        g.setFont (juce::FontOptions (26.0f, juce::Font::bold));
        g.drawText ("Laat los om de zang te laden", r, juce::Justification::centred);
    }
}

bool ToonvormEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;mp3;flac;ogg;m4a;caf"))
            return true;
    return false;
}

void ToonvormEditor::filesDropped (const juce::StringArray& files, int, int)
{
    sleepErboven = false;
    for (auto& f : files)
    {
        juce::File file (f);
        if (file.hasFileExtension ("wav;aif;aiff;mp3;flac;ogg;m4a;caf")) { laad (file); break; }
    }
    repaint();
}

void ToonvormEditor::laad (const juce::File& f)
{
    juce::String fout;
    if (! proc.laadBestand (f, fout))
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Kan niet laden", fout, "OK", this);
    werkKnoppenBij();
}


// Legt knoppen op rijen: past iets niet meer, dan gaat het naar de volgende rij.
// Onderdelen met 'rek' worden breder als er ruimte over is.
int ToonvormEditor::legUit (const std::vector<Stuk>& stukken, juce::Rectangle<int> gebied)
{
    const int rijHoogte = 32, tussen = 6, rijTussen = 6;
    const int breedte = gebied.getWidth();

    std::vector<std::vector<const Stuk*>> rijen (1);
    int bezet = 0;
    for (const auto& s : stukken)
    {
        if (s.c == nullptr || ! s.c->isVisible()) continue;
        const int nodig = s.min + (rijen.back().empty() ? 0 : tussen + s.extraVoor);
        if (! rijen.back().empty() && bezet + nodig > breedte)
        {
            rijen.emplace_back();
            bezet = 0;
        }
        bezet += rijen.back().empty() ? s.min : nodig;
        rijen.back().push_back (&s);
    }

    int y = gebied.getY();
    for (const auto& rij : rijen)
    {
        int vast = 0, rekkers = 0;
        for (size_t i = 0; i < rij.size(); ++i)
        {
            vast += rij[i]->min + (i > 0 ? tussen + rij[i]->extraVoor : 0);
            if (rij[i]->rek) ++rekkers;
        }
        const int over = juce::jmax (0, breedte - vast);
        int x = gebied.getX();
        for (size_t i = 0; i < rij.size(); ++i)
        {
            const auto& s = *rij[i];
            if (i > 0) x += tussen + s.extraVoor;
            int w = s.min + (s.rek && rekkers > 0 ? over / rekkers : 0);
            juce::Rectangle<int> plek (x, y, w, rijHoogte);
            if (s.label != nullptr)
            {
                s.label->setBounds (plek.removeFromLeft (juce::jmin (84, plek.getWidth() / 3)));
                s.label->setVisible (true);
            }
            s.c->setBounds (plek);
            x += w;
        }
        y += rijHoogte + rijTussen;
    }
    return (int) rijen.size() * (rijHoogte + rijTussen) - rijTussen;
}

void ToonvormEditor::resized()
{
    proc.editorBreedte.store (getWidth());
    proc.editorHoogte.store (getHeight());

    const bool smal = getWidth() < 900;
    auto r = getLocalBounds();

    // --- bovenste balk ---
    logoPlek.setVisible (true);
    {
        std::vector<Stuk> kop {
            { &logoPlek, smal ? 40 : 178 },
            { &opnemen, 140, false, 8 }, { &openKnop, 80 },
            { &schaal, 112, false, 10 }, { &toonsoort, 60 }, { &opToon, 80 },
            { &statusLabel, 120, true, 10 },
            { &opslaanKnop, 80 },
            { &undoKnop, 78, false, 4 }, { &redoKnop, 72 }, { &passendKnop, 74 }, { &wisKnop, 64 } };
        auto gebied = r.reduced (10, 0).withTrimmedTop (10);
        const int h = legUit (kop, gebied);
        kopGebied = r.removeFromTop (h + 20);
    }

    // --- gereedschapsbalk ---
    {
        std::vector<Stuk> balk {
            { &afspeelKnop, 124 },
            { &pitchKnop, 60, false, 6 }, { &tijdKnop, 54 }, { &knipKnop, 54 },
            { &snapKeuze, 140 },
            { &recht, 180, true, 10, &rechtLabel }, { &overgang, 180, true, 0, &overgangLabel },
            { &formant, 180, true, 0, &formantLabel },
            { &samenKnop, 108, false, 10 }, { &midiKnop, 58 }, { &audioKnop, 128 } };
        auto gebied = r.reduced (10, 0).withTrimmedTop (8);
        const int h = legUit (balk, gebied);
        balkGebied = r.removeFromTop (h + 16);
    }

    // live-strook: kleiner of weg als het venster laag is
    const int liveH = getHeight() >= 620 ? 96 : (getHeight() >= 470 ? 66 : 0);
    live.setVisible (liveH > 0);
    if (liveH > 0) live.setBounds (r.removeFromBottom (liveH));
    canvas.setBounds (r);
    repaint();
}

void ToonvormEditor::werkKnoppenBij()
{
    const auto st = proc.getStatus();
    const bool rec = st == ToonvormProcessor::Status::Opnemen || st == ToonvormProcessor::Status::KlaarOmOpTeNemen;
    opnemen.setButtonText (rec ? "   Stop" : (st == ToonvormProcessor::Status::Klaar ? "   Nieuwe opname" : "   Opnemen"));
    opnemen.setColour (juce::TextButton::buttonColourId, rec ? kleur::opname.withAlpha (0.25f) : kleur::paneelLicht);
    afspeelKnop.setButtonText (proc.isAanHetAfspelen() ? "    Stop" : "    Afspelen");
    afspeelKnop.setEnabled (! rec && proc.getCapturedLength() > 0);

    const juce::String punt (juce::CharPointer_UTF8 ("  \xc2\xb7  "));
    juce::String s;
    switch (st)
    {
        case ToonvormProcessor::Status::Leeg:             s = "Uit"; break;
        case ToonvormProcessor::Status::KlaarOmOpTeNemen: s = "Luistert mee zodra FL speelt"; break;
        case ToonvormProcessor::Status::Opnemen:
            s = "Opnemen  " + juce::String (proc.getCapturedLength() / juce::jmax (1.0, proc.getSampleRateOfCapture()), 1) + " s";
            break;
        case ToonvormProcessor::Status::Analyseren:       s = "Noten zoeken..."; break;
        case ToonvormProcessor::Status::Klaar:
        {
            int n;
            { const juce::ScopedLock sl (proc.modelLock); n = (int) proc.notes.size(); }
            s = juce::String (n) + " noten";
            if (proc.isBestandsModus() && proc.getBestandsnaam().isNotEmpty())
                s = proc.getBestandsnaam().substring (0, 28) + punt + s;
            if (canvas.aantalGeselecteerd() > 0) s << punt << canvas.aantalGeselecteerd() << " geselecteerd";
            break;
        }
    }
    statusLabel.setText (s, juce::dontSendNotification);

    const bool heeftNoten = st == ToonvormProcessor::Status::Klaar;
    for (juce::Component* c : { (juce::Component*) &opToon, (juce::Component*) &recht, (juce::Component*) &overgang,
                                (juce::Component*) &formant, (juce::Component*) &passendKnop, (juce::Component*) &midiKnop,
                                (juce::Component*) &audioKnop })
        c->setEnabled (heeftNoten);
    samenKnop.setEnabled (heeftNoten && canvas.aantalGeselecteerd() >= 2);

    // "Opslaan" alleen bij een geopend bestand
    const bool toonOpslaan = proc.isBestandsModus();
    if (opslaanKnop.isVisible() != toonOpslaan)
    {
        opslaanKnop.setVisible (toonOpslaan);
        resized();
    }
    opslaanKnop.setEnabled (heeftNoten);
}

void ToonvormEditor::timerCallback()
{
    werkKnoppenBij();
    if (schuivenVerversen) { werkSchuivenBij(); schuivenVerversen = false; }
    repaint (opnemen.getBounds().expanded (2));
    repaint (afspeelKnop.getBounds().expanded (2));
}
