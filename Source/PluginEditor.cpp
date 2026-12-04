#include "PluginEditor.h"

OGVPitchEditor::OGVPitchEditor (OGVPitchProcessor& p)
    : AudioProcessorEditor (p), proc (p), canvas (p), live (p),
      midiKnop ("MIDI", [&p] { return p.nieuwExportBestand ("melodie", ".mid"); },
                [&p] (const juce::File& f) { return p.schrijfMidi (f); }),
      audioKnop ("Export naar playlist", [&p] { return p.nieuwExportBestand (p.heeftLus() ? "fragment" : "zang", ".wav"); },
                 [&p] (const juce::File& f) { return p.schrijfAudio (f); }),
      golf (p)
{
    setLookAndFeel (&look);

    addAndMakeVisible (canvas);
    addAndMakeVisible (live);

    // de menubalken schalen als geheel mee met het venster (alles wordt kleiner of groter,
    // de volgorde en verhoudingen blijven hetzelfde)
    addAndMakeVisible (balken);
    balken.addMouseListener (this, true);   // klik op een knop die (nog) uit staat: zeggen waarom
    balken.teken = [this] (juce::Graphics& g) { tekenBalken (g); };

    opnemen.icoon = [this] (juce::Graphics& g, juce::Rectangle<float> b)
    {
        const auto st = proc.getStatus();
        const bool rec = st == OGVPitchProcessor::Status::Opnemen || st == OGVPitchProcessor::Status::KlaarOmOpTeNemen;
        const float d = 10.0f;
        const bool knipper = rec && (juce::Time::getMillisecondCounter() / 400) % 2 == 0;
        g.setColour (kleur::opname.withAlpha (knipper ? 0.35f : 1.0f));
        g.fillEllipse (b.getX() + 12.0f, b.getCentreY() - d * 0.5f, d, d);
    };
    afspeelKnop.icoon = [this] (juce::Graphics& g, juce::Rectangle<float> a)
    {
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
    };

    opnemen.setClickingTogglesState (false);
    opnemen.setTooltip ("OGV Pitch luistert vanzelf mee als hij leeg is: druk in FL op play en daarna op stop. "
                        "Met deze knop begin je opnieuw of zet je het meeluisteren uit.");
    opnemen.onClick = [this]
    {
        const auto st = proc.getStatus();
        if (st == OGVPitchProcessor::Status::Opnemen || st == OGVPitchProcessor::Status::KlaarOmOpTeNemen)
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
                            "om te kiezen waar hij begint. Met de spatiebalk speelt FL af: een ingesleept bestand "
                            "speelt dan mee vanaf maat 1.");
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
        juce::String uitleg;
        const bool ok = proc.slaOpInOrigineel (uitleg);
        juce::AlertWindow::showMessageBoxAsync (ok ? juce::MessageBoxIconType::InfoIcon : juce::MessageBoxIconType::WarningIcon,
                                                ok ? "Opgeslagen" : "Niet opgeslagen", uitleg, "OK", this);
    };

    midiKnop.setTooltip ("Melodie als MIDI. Sleep deze knop naar de piano roll of playlist van FL Studio, "
                         "of klik om een .mid-bestand op te slaan.");
    audioKnop.groot = true;
    audioKnop.setColour (juce::TextButton::buttonColourId, kleur::mint.withAlpha (0.22f));
    audioKnop.setTooltip ("Pak deze knop (of de golfvorm ernaast) vast en sleep hem naar je playlist: daar komt de "
                          "bewerkte zang als nieuwe clip. Laat los bij maat 1, dan staat alles precies op de goede plek. "
                          "(Een bestand dat je erin had gesleept begint bij het begin van dat bestand.) "
                          "Elke keer slepen maakt een nieuw bestand in Muziek > OGV Pitch. "
                          "Opslaan waar je wilt: rechtermuisklik in het notenscherm > Exporteer als audio.");
    golf.setTooltip ("Je getunede zang. Pak hem vast en sleep hem naar de playlist van FL (laat los bij maat 1). "
                     "Heb je in de lineaal een stuk gehighlight, dan zie (en sleep) je alleen dat stuk.");
    {
        auto wijs = [this]
        {
            // een plugin kan zelf niets in de playlist van FL zetten: laat zien wat je moet slepen
            golf.flits();
            melding = "Houd de golfvorm vast en sleep hem naar je playlist (maat 1)";
            meldingTot = juce::Time::getMillisecondCounter() + 5000;
            werkKnoppenBij();
        };
        audioKnop.bijKlik = wijs;
        golf.bijKlik = wijs;
    }

    autoKnop.setTooltip ("Auto-correctie: herkent de toonsoort van je zang en zet elke noot op de goede toon. "
                         "Hoe hard, kies je met Sterkte. Werkt op de selectie, of op alles als niets geselecteerd is. "
                         "Daarna kun je losse noten nog zelf verschuiven.");
    autoKnop.setColour (juce::TextButton::buttonColourId, kleur::mint.withAlpha (0.22f));
    autoKnop.onClick = [this]
    {
        // 1. toonsoort herkennen en invullen
        const auto ts = canvas.herkenToonsoort();
        proc.grondtoon.store (ts.grondtoon);
        proc.schaal.store (ts.mineur ? 2 : 1);
        toonsoort.setSelectedId (ts.grondtoon + 1, juce::dontSendNotification);
        schaal.setSelectedId (ts.mineur ? 3 : 2, juce::dontSendNotification);
        toonsoort.setEnabled (true);

        // 2. corrigeren met de gekozen sterkte (met ongedaan maken)
        canvas.schuifStart();
        canvas.autoZet ((float) sterkte.getValue() / 100.0f);
        canvas.schuifEind();

        static const char* namen[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        melding = juce::String ("Toonsoort: ") + namen[ts.grondtoon] + (ts.mineur ? " mineur" : " majeur")
                  + (ts.zekerheid < 0.35f ? " (twijfel: check even)" : "");
        meldingTot = juce::Time::getMillisecondCounter() + 6000;
        schuivenVerversen = true;
    };

    sterkte.setSliderStyle (juce::Slider::LinearHorizontal);
    sterkte.setTextBoxStyle (juce::Slider::TextBoxRight, false, 50, 20);
    sterkte.setRange (0.0, 100.0, 1.0);
    sterkte.setValue (70.0, juce::dontSendNotification);
    sterkte.setTextValueSuffix (" %");
    sterkte.setDoubleClickReturnValue (true, 70.0);
    sterkte.setTooltip ("Hoe hard Auto corrigeert: ~40 % = subtiel, ~70 % = natuurlijk maar strak, "
                        "100 % = hard (robot-sound). Schuiven past het meteen aan op de selectie (of alles).");
    sterkte.onDragStart = [this] { canvas.schuifStart(); };
    sterkte.onValueChange = [this]
    {
        if (! sterkte.isMouseButtonDown()) canvas.schuifStart();
        canvas.autoZet ((float) sterkte.getValue() / 100.0f);
        if (! sterkte.isMouseButtonDown()) canvas.schuifEind();
    };
    sterkte.onDragEnd = [this] { canvas.schuifEind(); schuivenVerversen = true; };
    sterkteLabel.setColour (juce::Label::textColourId, kleur::tekstZacht);
    sterkteLabel.setFont (juce::FontOptions (12.0f));
    sterkteLabel.setJustificationType (juce::Justification::centredRight);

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
    maakSchuif (vibrato, vibratoLabel, NoteCanvas::Eigenschap::Vibrato, 0.0, 200.0, 1.0, " %",
                "Hoeveel vibrato er blijft: 0 = weg, 100 = zoals gezongen, 200 = dubbel zo veel.");
    vibrato.setDoubleClickReturnValue (true, 100.0);
    maakSchuif (volume, volumeLabel, NoteCanvas::Eigenschap::Volume, -24.0, 12.0, 0.1, " dB",
                "Volume van de noot (0 = zoals gezongen).");
    maakSchuif (fadeIn, fadeInLabel, NoteCanvas::Eigenschap::FadeIn, 0.0, 2000.0, 5.0, " ms",
                "Laat de noot zacht beginnen (0 = geen fade).");
    maakSchuif (fadeUit, fadeUitLabel, NoteCanvas::Eigenschap::FadeUit, 0.0, 2000.0, 5.0, " ms",
                "Laat de noot zacht uitklinken (0 = geen fade).");
    for (auto* s : { &fadeIn, &fadeUit }) s->setSkewFactorFromMidPoint (250.0);

    // Macro zoals in Melodyne: twee losse knoppen, schuiven past het meteen toe
    auto maakMacro = [this] (juce::Slider& sl, juce::Label& lb, const juce::String& tip)
    {
        sl.setSliderStyle (juce::Slider::LinearHorizontal);
        sl.setTextBoxStyle (juce::Slider::TextBoxRight, false, 50, 20);
        sl.setRange (0.0, 100.0, 1.0);
        sl.setValue (0.0, juce::dontSendNotification);
        sl.setTextValueSuffix (" %");
        sl.setTooltip (tip + " Gebruikt de toonsoort hierboven. Werkt op de selectie, of op alles als niets geselecteerd is.");
        sl.onDragStart = [this] { canvas.schuifStart(); };
        sl.onValueChange = [this, &sl]
        {
            if (! sl.isMouseButtonDown()) canvas.schuifStart();
            canvas.macroZet ((float) macroToon.getValue() / 100.0f, (float) macroDrift.getValue() / 100.0f);
            if (! sl.isMouseButtonDown()) canvas.schuifEind();
        };
        sl.onDragEnd = [this] { canvas.schuifEind(); schuivenVerversen = true; };
        lb.setColour (juce::Label::textColourId, kleur::tekstZacht);
        lb.setFont (juce::FontOptions (12.0f));
        lb.setJustificationType (juce::Justification::centredRight);
    };
    maakMacro (macroToon, macroToonLabel, "Hoeveel het midden van elke noot naar de juiste toon gaat: 0 = zoals gezongen, 100 = precies op toon.");
    maakMacro (macroDrift, macroDriftLabel, "Hoeveel het langzame wiebelen binnen de noten wordt rechtgetrokken (vibrato blijft).");
    macroLabel.setColour (juce::Label::textColourId, kleur::tekstZacht);
    macroLabel.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    macroLabel.setJustificationType (juce::Justification::centredRight);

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
    canvas.onToonsoortVeranderd = [this]
    {
        toonsoort.setSelectedId (proc.grondtoon.load() + 1, juce::dontSendNotification);
        schaal.setSelectedId (proc.schaal.load() + 1, juce::dontSendNotification);
        toonsoort.setEnabled (proc.schaal.load() != 0);
    };
    canvas.onSnapVeranderd = [this] { snapKeuze.setSelectedId ((int) canvas.getSnap(), juce::dontSendNotification); };
    canvas.onExportAudio = [this] { audioKnop.bewaarAls(); };
    canvas.onLusVeranderd = [this]
    {
        golf.ververs();
        if (proc.heeftLus())
        {
            melding = "Lus " + juce::String (proc.getLusEind() - proc.getLusBegin(), 1)
                      + " s: afspelen herhaalt dit stuk, slepen geeft alleen dit stuk";
            meldingTot = juce::Time::getMillisecondCounter() + 4000;
        }
        else meldingTot = 0;
    };
    canvas.onExportMidi  = [this] { midiKnop.triggerClick(); };

    statusLabel.setColour (juce::Label::textColourId, kleur::tekstZacht);
    statusLabel.setFont (juce::FontOptions (12.0f));
    statusLabel.setJustificationType (juce::Justification::centredLeft);

    for (juce::Component* c : { (juce::Component*) &opnemen, (juce::Component*) &opToon, (juce::Component*) &undoKnop,
                                (juce::Component*) &redoKnop, (juce::Component*) &passendKnop, (juce::Component*) &wisKnop,
                                (juce::Component*) &toonsoort, (juce::Component*) &schaal, (juce::Component*) &statusLabel,
                                (juce::Component*) &pitchKnop, (juce::Component*) &tijdKnop, (juce::Component*) &knipKnop,
                                (juce::Component*) &recht, (juce::Component*) &rechtLabel,
                                (juce::Component*) &overgang, (juce::Component*) &overgangLabel,
                                (juce::Component*) &formant, (juce::Component*) &formantLabel,
                                (juce::Component*) &vibrato, (juce::Component*) &vibratoLabel,
                                (juce::Component*) &volume, (juce::Component*) &volumeLabel,
                                (juce::Component*) &fadeIn, (juce::Component*) &fadeInLabel,
                                (juce::Component*) &fadeUit, (juce::Component*) &fadeUitLabel,
                                (juce::Component*) &macroLabel, (juce::Component*) &macroToon, (juce::Component*) &macroToonLabel,
                                (juce::Component*) &macroDrift, (juce::Component*) &macroDriftLabel,
                                (juce::Component*) &samenKnop, (juce::Component*) &midiKnop,
                                (juce::Component*) &audioKnop, (juce::Component*) &openKnop, (juce::Component*) &afspeelKnop,
                                (juce::Component*) &opslaanKnop, (juce::Component*) &snapKeuze,
                                (juce::Component*) &autoKnop, (juce::Component*) &sterkte, (juce::Component*) &sterkteLabel,
                                (juce::Component*) &golf })
        balken.addAndMakeVisible (c);

    logoPlek.setInterceptsMouseClicks (false, false);
    balken.addAndMakeVisible (logoPlek);

    // vrij schalen: aan de hoek slepen (of aan de rand van het FL-venster)
    setResizable (true, true);
    setResizeLimits (minBreedte, 440, 5000, 3000);
    setSize (juce::jlimit (minBreedte, 5000, proc.editorBreedte.load()), juce::jlimit (440, 3000, proc.editorHoogte.load()));

    // Spatiebalk is van OGV Pitch zolang dit venster de focus heeft. Knoppen pakken daarom
    // geen toetsenbordfocus (anders "klikt" de spatiebalk op de laatst aangeklikte knop);
    // het notenscherm of het venster zelf vangt hem op.
    setWantsKeyboardFocus (true);
    std::function<void (juce::Component&)> geenKnopFocus = [&] (juce::Component& c)
    {
        for (auto* k : c.getChildren())
        {
            if (dynamic_cast<juce::Button*> (k) != nullptr || dynamic_cast<juce::ComboBox*> (k) != nullptr)
            {
                k->setWantsKeyboardFocus (false);
                k->setMouseClickGrabsKeyboardFocus (false);
            }
            geenKnopFocus (*k);
        }
    };
    geenKnopFocus (*this);

    werkKnoppenBij();
    startTimerHz (10);
}

void OGVPitchEditor::maakSchuif (juce::Slider& sl, juce::Label& lb, NoteCanvas::Eigenschap e, double min, double max,
                                 double stap, const juce::String& suffix, const juce::String& tip)
{
    sl.setSliderStyle (juce::Slider::LinearHorizontal);
    sl.setTextBoxStyle (juce::Slider::TextBoxRight, false, 58, 20);
    sl.setRange (min, max, stap);
    sl.setTextValueSuffix (suffix);
    sl.setTooltip (tip + " Werkt op de selectie, of op alles als niets geselecteerd is.");
    if (min < 0.0) sl.setDoubleClickReturnValue (true, 0.0);
    // procenten bij rechttrekken: schuif 0..100 -> 0..1
    const double schaalFactor = (e == NoteCanvas::Eigenschap::Rechttrekken || e == NoteCanvas::Eigenschap::Vibrato) ? 0.01 : 1.0;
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

void OGVPitchEditor::werkSchuivenBij()
{
    if (recht.isMouseButtonDown() || overgang.isMouseButtonDown() || formant.isMouseButtonDown()
        || vibrato.isMouseButtonDown() || volume.isMouseButtonDown() || fadeIn.isMouseButtonDown()
        || fadeUit.isMouseButtonDown()) return;
    volume.setValue (canvas.waardeVanSelectie (NoteCanvas::Eigenschap::Volume), juce::dontSendNotification);
    fadeIn.setValue (canvas.waardeVanSelectie (NoteCanvas::Eigenschap::FadeIn), juce::dontSendNotification);
    fadeUit.setValue (canvas.waardeVanSelectie (NoteCanvas::Eigenschap::FadeUit), juce::dontSendNotification);
    recht.setValue (canvas.waardeVanSelectie (NoteCanvas::Eigenschap::Rechttrekken) * 100.0, juce::dontSendNotification);
    overgang.setValue (canvas.waardeVanSelectie (NoteCanvas::Eigenschap::Overgang), juce::dontSendNotification);
    formant.setValue (canvas.waardeVanSelectie (NoteCanvas::Eigenschap::Formant), juce::dontSendNotification);
    vibrato.setValue (canvas.waardeVanSelectie (NoteCanvas::Eigenschap::Vibrato) * 100.0, juce::dontSendNotification);
}

OGVPitchEditor::~OGVPitchEditor()
{
    setLookAndFeel (nullptr);
}

void OGVPitchEditor::paint (juce::Graphics& g)
{
    g.fillAll (kleur::achtergrond);
}

void OGVPitchEditor::tekenBalken (juce::Graphics& g)
{
    const float w = (float) balken.getWidth();
    // drie rijen: bestand/export, toonsoort/bewerken, gereedschap
    g.setColour (kleur::paneel);
    g.fillRect (0, 0, balken.getWidth(), rij1Onder);
    g.setColour (kleur::paneel.interpolatedWith (kleur::paneelLicht, 0.5f));
    g.fillRect (0, rij1Onder, balken.getWidth(), rij2Onder - rij1Onder);
    g.setColour (kleur::paneelLicht.withAlpha (0.8f));
    g.fillRect (0, rij2Onder, balken.getWidth(), balken.getHeight() - rij2Onder);
    g.setColour (kleur::lijn);
    g.drawHorizontalLine (rij1Onder - 1, 0.0f, w);
    g.drawHorizontalLine (rij2Onder - 1, 0.0f, w);
    g.drawHorizontalLine (rij3Onder - 1, 0.0f, w);
    g.drawHorizontalLine (balken.getHeight() - 1, 0.0f, w);

    // logo: een golfje dat een rechte lijn wordt
    auto plek = logoPlek.getBounds().toFloat();
    auto logo = plek.removeFromLeft (34.0f).reduced (2.0f, 6.0f);
    juce::Path lijn;
    lijn.startNewSubPath (logo.getX(), logo.getCentreY());
    for (int i = 1; i <= 24; ++i)
    {
        const float t = (float) i / 24.0f;
        const float amp = (1.0f - t) * logo.getHeight() * 0.45f;
        lijn.lineTo (logo.getX() + t * logo.getWidth(), logo.getCentreY() + std::sin (t * 12.0f) * amp);
    }
    g.setColour (kleur::mint);
    g.strokePath (lijn, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    plek.removeFromLeft (6.0f);
    g.setColour (kleur::tekst);
    g.setFont (juce::FontOptions (19.0f, juce::Font::bold).withKerningFactor (0.12f));
    g.drawText ("OGV PITCH", plek.removeFromTop (plek.getHeight() * 0.62f).toNearestInt(), juce::Justification::bottomLeft);
    g.setColour (kleur::tekstZacht);
    g.setFont (juce::FontOptions (10.0f).withKerningFactor (0.1f));
    g.drawText ("PITCH EDITOR", plek.toNearestInt(), juce::Justification::topLeft);
}

void OGVPitchEditor::paintOverChildren (juce::Graphics& g)
{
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

bool OGVPitchEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;mp3;flac;ogg;m4a;caf"))
            return true;
    return false;
}

void OGVPitchEditor::filesDropped (const juce::StringArray& files, int, int)
{
    sleepErboven = false;
    for (auto& f : files)
    {
        juce::File file (f);
        if (file.hasFileExtension ("wav;aif;aiff;mp3;flac;ogg;m4a;caf")) { laad (file); break; }
    }
    repaint();
}

void OGVPitchEditor::laad (const juce::File& f)
{
    juce::String fout;
    if (! proc.laadBestand (f, fout))
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Kan niet laden", fout, "OK", this);
    werkKnoppenBij();
}


// Zet een rij knoppen op vaste plekken, van links naar rechts.
int OGVPitchEditor::zetRij (const std::vector<Plek>& rij, int y)
{
    constexpr int rijHoogte = 32;
    int x = 10;
    bool eerste = true;
    for (const auto& p : rij)
    {
        if (! eerste) x += p.gat;
        eerste = false;
        juce::Rectangle<int> plek (x, y, p.breedte, rijHoogte);
        if (p.label != nullptr) p.label->setBounds (plek.removeFromLeft (p.labelBreedte));
        if (p.c != nullptr) p.c->setBounds (plek);
        x += p.breedte;
    }
    return x;
}

void OGVPitchEditor::resized()
{
    proc.editorBreedte.store (getWidth());
    proc.editorHoogte.store (getHeight());

    // --- de drie menubalken: vaste plekken, ze hangen niet af van de breedte van het venster ---
    constexpr int rijBand = 46, binnen = 7;
    rij1Onder = rijBand;
    rij2Onder = rijBand * 2;
    rij3Onder = rijBand * 3;
    rij4Onder = rijBand * 4;

    // rij 1: bestand en export
    const int eind1 = zetRij ({ { &logoPlek, 178, 0 },
                                { &opnemen, 140, 10 }, { &openKnop, 80 }, { &opslaanKnop, 80 },
                                { &audioKnop, 172, 16 }, { &golf, 236, 6 }, { &midiKnop, 64, 6 },
                                { &statusLabel, 260, 16 } }, binnen);
    // rij 2: toonsoort, auto-correctie, raster, ongedaan maken
    const int eind2 = zetRij ({ { &schaal, 112, 0 }, { &toonsoort, 60 }, { &opToon, 80 },
                                { &autoKnop, 70, 16 }, { &sterkte, 216, 6, &sterkteLabel, 56 },
                                { &snapKeuze, 140, 16 }, { &samenKnop, 108 },
                                { &undoKnop, 80, 16 }, { &redoKnop, 74 }, { &passendKnop, 74 }, { &wisKnop, 66 } },
                              rij1Onder + binnen);
    // rij 3: afspelen, gereedschap en schuiven
    const int eind3 = zetRij ({ { &afspeelKnop, 124, 0 },
                                { &pitchKnop, 60, 16 }, { &tijdKnop, 54 }, { &knipKnop, 54 },
                                { &recht, 236, 16, &rechtLabel, 86 }, { &overgang, 214, 10, &overgangLabel, 64 },
                                { &formant, 210, 10, &formantLabel, 60 }, { &vibrato, 210, 10, &vibratoLabel, 60 } },
                              rij2Onder + binnen);
    // rij 4: volume per noot en de macro
    const int eind4 = zetRij ({ { &volume, 220, 0, &volumeLabel, 56 }, { &fadeIn, 196, 10, &fadeInLabel, 56 },
                                { &fadeUit, 196, 10, &fadeUitLabel, 60 },
                                { &macroLabel, 56, 24 }, { &macroToon, 196, 4, &macroToonLabel, 56 },
                                { &macroDrift, 180, 10, &macroDriftLabel, 40 } },
                              rij3Onder + binnen);

    // Alles meeschalen met de breedte van het venster: smaller venster = kleinere knoppen
    // (tekst, icoontjes en ruimtes schalen mee), breder venster = iets grotere knoppen.
    const int inhoud = std::max ({ eind1, eind2, eind3, eind4 }) + 10;
    // Past de balk niet, dan schaalt hij mee naar beneden. Bij het minimumformaat (660 px)
    // komt dat nu net goed uit (~0,51); de ondergrens van 0,3 is een vangnet voor als een balk
    // breder wordt, zodat de rechterkant er dan niet uit valt.
    const float schaalBalk = juce::jmin (1.25f, juce::jmax (0.3f, (float) getWidth() / (float) inhoud));
    const int balkW = juce::roundToInt (std::ceil ((float) getWidth() / schaalBalk));
    balken.setTransform ({});
    balken.setBounds (0, 0, balkW, rij4Onder);
    balken.setTransform (juce::AffineTransform::scale (schaalBalk));
    // de statusregel vult de rest van de bovenste rij
    statusLabel.setSize (juce::jmax (260, balkW - 10 - statusLabel.getX()), statusLabel.getHeight());

    auto r = getLocalBounds();
    r.removeFromTop (juce::roundToInt (std::ceil ((float) rij4Onder * schaalBalk)));

    // live-strook: kleiner of weg als het venster laag is
    const int liveH = getHeight() >= 640 ? 96 : (getHeight() >= 500 ? 66 : 0);
    live.setVisible (liveH > 0);
    if (liveH > 0) live.setBounds (r.removeFromBottom (liveH));
    canvas.setBounds (r);
    golf.ververs();
    repaint();
}

// Een knop die uit staat reageert niet. Zeg dan waarom, in plaats van dat er niets gebeurt.
void OGVPitchEditor::mouseDown (const juce::MouseEvent& e)
{
    auto* c = e.eventComponent;
    if (c == nullptr || c == this || c->isEnabled() || ! balken.isParentOf (c)) return;
    const auto st = proc.getStatus();
    if (c == &samenKnop && st == OGVPitchProcessor::Status::Klaar)
        melding = "Selecteer eerst twee of meer noten (Shift-klik), dan samenvoegen";
    else if (st == OGVPitchProcessor::Status::Analyseren)
        melding = "Even wachten: OGV Pitch zoekt nog de noten";
    else if (st == OGVPitchProcessor::Status::Opnemen)
        melding = "Eerst stoppen met opnemen (stop FL of klik Stop)";
    else if (proc.getCapturedLength() <= 0)
        melding = "Eerst zang erin: sleep een audiobestand hierin, klik Openen, of speel de vocal in FL af";
    else
        melding = "Dit kan nu niet";
    meldingTot = juce::Time::getMillisecondCounter() + 5000;
    werkKnoppenBij();
}

void OGVPitchEditor::werkKnoppenBij()
{
    const auto st = proc.getStatus();
    const bool rec = st == OGVPitchProcessor::Status::Opnemen || st == OGVPitchProcessor::Status::KlaarOmOpTeNemen;
    opnemen.setButtonText (rec ? "   Stop" : (st == OGVPitchProcessor::Status::Klaar ? "   Nieuwe opname" : "   Opnemen"));
    opnemen.setColour (juce::TextButton::buttonColourId, rec ? kleur::opname.withAlpha (0.25f) : kleur::paneelLicht);
    afspeelKnop.setButtonText (proc.isAanHetAfspelen() ? "    Stop" : "    Afspelen");
    afspeelKnop.setEnabled (! rec && proc.getCapturedLength() > 0);

    const juce::String punt (juce::CharPointer_UTF8 ("  \xc2\xb7  "));
    juce::String s;
    switch (st)
    {
        case OGVPitchProcessor::Status::Leeg:             s = "Uit"; break;
        case OGVPitchProcessor::Status::KlaarOmOpTeNemen: s = "Luistert mee zodra FL speelt"; break;
        case OGVPitchProcessor::Status::Opnemen:
            s = "Opnemen  " + juce::String (proc.getCapturedLength() / juce::jmax (1.0, proc.getSampleRateOfCapture()), 1) + " s";
            break;
        case OGVPitchProcessor::Status::Analyseren:
            s = proc.getFase() == 2 ? "Bewerking uitrekenen..." : "Noten zoeken...";
            break;
        case OGVPitchProcessor::Status::Klaar:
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
    if (melding.isNotEmpty() && juce::Time::getMillisecondCounter() < meldingTot)
        s = melding;
    statusLabel.setText (s, juce::dontSendNotification);

    const bool heeftNoten = st == OGVPitchProcessor::Status::Klaar;
    for (juce::Component* c : { (juce::Component*) &opToon, (juce::Component*) &autoKnop, (juce::Component*) &sterkte,
                                (juce::Component*) &recht, (juce::Component*) &overgang,
                                (juce::Component*) &formant, (juce::Component*) &vibrato,
                                (juce::Component*) &volume, (juce::Component*) &fadeIn, (juce::Component*) &fadeUit,
                                (juce::Component*) &macroToon, (juce::Component*) &macroDrift,
                                (juce::Component*) &passendKnop, (juce::Component*) &midiKnop,
                                (juce::Component*) &audioKnop, (juce::Component*) &golf })
    {
        c->setEnabled (heeftNoten);
        c->setAlpha (heeftNoten ? 1.0f : 0.35f);   // goed zien dat hij (nog) uit staat
    }
    for (juce::Component* c : { (juce::Component*) &sterkteLabel, (juce::Component*) &rechtLabel, (juce::Component*) &overgangLabel,
                                (juce::Component*) &formantLabel, (juce::Component*) &vibratoLabel,
                                (juce::Component*) &volumeLabel, (juce::Component*) &fadeInLabel, (juce::Component*) &fadeUitLabel,
                                (juce::Component*) &macroLabel, (juce::Component*) &macroToonLabel, (juce::Component*) &macroDriftLabel })
        c->setAlpha (heeftNoten ? 1.0f : 0.35f);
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

void OGVPitchEditor::timerCallback()
{
    werkKnoppenBij();
    if (schuivenVerversen) { werkSchuivenBij(); schuivenVerversen = false; }
    opnemen.repaint();
    afspeelKnop.repaint();
    golf.ververs();
    golf.repaint();   // voor het knipperen na een klik
}

bool OGVPitchEditor::keyPressed (const juce::KeyPress& k)
{
    // Zelfde regel als in het notenscherm: in FL is de spatiebalk van FL (FL pakt hem toch),
    // in de losse app bedient hij ▶ Afspelen. Knoppen pakken geen focus, dus de spatiebalk
    // "klikt" nooit meer op de laatst aangeklikte knop.
    if (k.getKeyCode() == juce::KeyPress::spaceKey && proc.wrapperType == juce::AudioProcessor::wrapperType_Standalone)
    {
        if (proc.isAanHetAfspelen()) proc.stopAfspelen(); else proc.startAfspelen();
        werkKnoppenBij();
        return true;
    }
    return false;
}
