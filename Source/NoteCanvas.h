// Het grote scherm met de noten: verslepen, knippen, timing, rechttrekken, zoomen.
#pragma once

#include "PluginProcessor.h"
#include "Theme.h"
#include "Instellingen.h"
#include <optional>

class NoteCanvas : public juce::Component,
                   private juce::Timer
{
public:
    explicit NoteCanvas (OGVPitchProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override {}

    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMagnify (const juce::MouseEvent&, float scale) override;
    bool keyPressed (const juce::KeyPress&) override;

    // Gereedschap
    enum class Gereedschap { Pitch, Tijd, Knip };
    void zetGereedschap (Gereedschap g);
    Gereedschap getGereedschap() const { return gereedschap; }
    std::function<void()> onGereedschapVeranderd;

    // Schuiven bovenin (werken op de selectie, of op alles als niets geselecteerd is)
    enum class Eigenschap { Rechttrekken, Overgang, Formant, Vibrato, Volume, FadeIn, FadeUit };
    void schuifStart();
    void schuifWaarde (Eigenschap, float waarde);   // 0..1 / ms / halve tonen
    void schuifEind();
    float waardeVanSelectie (Eigenschap) const;

    // Vastklikken op het raster (zoals Snap in de FL-playlist). Alt = tijdelijk vrij.
    enum class Snap { Geen = 1, Stap, HalveTel, Tel, Maat };
    void zetSnap (Snap s) { snap = s; }
    Snap getSnap() const { return snap; }

    void allesOpToon();

    // Auto-correctie: toonsoort herkennen uit alle noten, en corrigeren met een sterkte (0..1).
    // autoZet werkt op de selectie (of alles) en gaat steeds uit van de gemeten toon.
    pc::Toonsoort herkenToonsoort() const;
    void autoZet (float sterkte);
    // Macro (zoals Melodyne): toon 0..1 = naar de toon in de schaal, drift 0..1 = wiebelen rechttrekken.
    void macroZet (float toon, float drift);
    bool samenvoegen();       // geselecteerde noten (aaneengesloten) samenvoegen
    void passend();
    int aantalGeselecteerd() const { return (int) selectie.size(); }

    std::function<void()> onSelectieVeranderd;
    std::function<void()> onToonsoortVeranderd;   // toonsoort/schaal gekozen in het menu
    std::function<void()> onSnapVeranderd;        // snap gekozen in het menu
    std::function<void()> onExportAudio, onExportMidi;
    std::function<void()> onLusVeranderd;          // gehighlight stuk (lus) veranderd

    // Bewerkingen uit het menu
    void kopieerBewerking();      // instellingen van de (eerste) geselecteerde noot onthouden
    void plakBewerking();         // en op de selectie zetten
    void dempWissel();            // geselecteerde noten dempen of weer laten klinken
    void kwantiseerSelectie();    // tijd op het raster (snap)

private:
    void timerCallback() override;
    void haalModelOp();

    // Coördinaten
    static constexpr int toetsBreedte = 52;
    static constexpr int scrollHoogte = 16;          // schuif/zoombalk helemaal bovenaan
    static constexpr int linealHoogte = 16 + 24;     // schuifbalk + lineaal met maten
    double tijdPerTel() const;
    double snapTijd (double sec, bool vrij) const;
    double totaleDuur() const;
    void zoomRond (double factor, float x);
    void zoomNaar (double t0, double t1, float mLo, float mHi);
    void bewaarZoom();
    void tekenScrollbalk (juce::Graphics&);
    float xVoorTijd (double sec) const;
    double tijdVoorX (float x) const;
    float yVoorMidi (float midi) const;
    float midiVoorY (float y) const;
    double frameTijd (double frame) const;
    double fps() const;
    juce::Rectangle<float> nootRect (const pc::Note&) const;
    int nootOnder (juce::Point<float>) const;   // index of -1

    void tekenRaster (juce::Graphics&, juce::Rectangle<int> area);
    void tekenToetsen (juce::Graphics&);
    void tekenLineaal (juce::Graphics&);
    void tekenNoten (juce::Graphics&);
    void tekenCurves (juce::Graphics&);
    void tekenUitleg (juce::Graphics&);

    // Bewerken (op de echte noten in de processor)
    template <typename Fn> void bewerkSelectie (Fn&& fn, bool undo = true);
    template <typename Fn> void bewerkLijst (Fn&& fn);   // hele lijst (knippen, samenvoegen, tijd)
    void verschuifSelectie (float semis);
    void toonMenu (int nootIndex, juce::Point<float> waar);
    void selecteer (int idx, bool toevoegen);
    void knipOp (int idx, float x);
    void updateCursor (juce::Point<float>);

    OGVPitchProcessor& proc;

    // Kopie van het model om te tekenen
    juce::uint32 gezieneVersie = 0xffffffff;
    pc::Analysis analysis;
    std::vector<pc::Note> notes;
    std::vector<float> doelMidi;   // pitch na bewerking, per bron-frame
    OGVPitchProcessor::Status laatsteStatus = OGVPitchProcessor::Status::Leeg;

    // Beeld
    double viewStart = 0.0;    // seconden links in beeld
    double pxPerSec = 120.0;
    float topMidi = 84.0f;     // bovenste noot in beeld
    float pxPerSemi = 16.0f;
    bool volgAfspeelkop = true;
    bool speeldeVorige = false;

    Gereedschap gereedschap = Gereedschap::Pitch;
    Snap snap = Snap::Stap;

    struct Zoom { double start, pps; float top, semi; };
    std::vector<Zoom> zoomGeschiedenis;
    juce::Range<double> tijdSelectie;     // slepen in de lineaal: het gehighlighte stuk (= lus)
    void zetTijdSelectie (juce::Range<double>);

    // Uitleg-vak: kruisje = voor nu weg, "Niet meer tonen" = voorgoed (alle projecten)
    GedeeldeInstellingen instellingen;
    bool uitlegWeg = false;
    juce::Rectangle<float> uitlegVak, uitlegSluit, uitlegNooit;
    juce::Point<float> muis { -1.0f, -1.0f };

    // Selectie en slepen
    std::vector<int> selectie;
    std::optional<pc::Note> kopieBewerkingNoot;
    enum class Sleep { Geen, Pitch, Verplaats, RandLinks, RandRechts, Vak,
                       Pan, ZoomVak, Positie, TijdSelectie, ScrollGreep, ScrollLinks, ScrollRechts };
    Sleep sleep = Sleep::Geen;
    int sleepNoot = -1;
    juce::Point<float> sleepStart;
    std::vector<float> sleepStartShift;
    std::vector<pc::Note> sleepKopie;
    bool aanHetSlepen = false;
    juce::Rectangle<float> rubberRect;
    double sleepViewStart = 0.0, sleepPps = 0.0;
    float sleepTop = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (NoteCanvas)
};
