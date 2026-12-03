// Het grote scherm met de noten: verslepen, knippen, timing, rechttrekken, zoomen.
#pragma once

#include "PluginProcessor.h"
#include "Theme.h"
#include "Instellingen.h"

class NoteCanvas : public juce::Component,
                   private juce::Timer
{
public:
    explicit NoteCanvas (ToonvormProcessor&);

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
    enum class Eigenschap { Rechttrekken, Overgang, Formant };
    void schuifStart();
    void schuifWaarde (Eigenschap, float waarde);   // 0..1 / ms / halve tonen
    void schuifEind();
    float waardeVanSelectie (Eigenschap) const;

    // Vastklikken op het raster (zoals Snap in de FL-playlist). Alt = tijdelijk vrij.
    enum class Snap { Geen = 1, Stap, HalveTel, Tel, Maat };
    void zetSnap (Snap s) { snap = s; }
    Snap getSnap() const { return snap; }

    void allesOpToon();
    bool samenvoegen();       // geselecteerde noten (aaneengesloten) samenvoegen
    void passend();
    int aantalGeselecteerd() const { return (int) selectie.size(); }

    std::function<void()> onSelectieVeranderd;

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

    ToonvormProcessor& proc;

    // Kopie van het model om te tekenen
    juce::uint32 gezieneVersie = 0xffffffff;
    pc::Analysis analysis;
    std::vector<pc::Note> notes;
    std::vector<float> doelMidi;   // pitch na bewerking, per bron-frame
    ToonvormProcessor::Status laatsteStatus = ToonvormProcessor::Status::Leeg;

    // Beeld
    double viewStart = 0.0;    // seconden links in beeld
    double pxPerSec = 120.0;
    float topMidi = 84.0f;     // bovenste noot in beeld
    float pxPerSemi = 16.0f;
    bool volgAfspeelkop = true;

    Gereedschap gereedschap = Gereedschap::Pitch;
    Snap snap = Snap::Stap;

    struct Zoom { double start, pps; float top, semi; };
    std::vector<Zoom> zoomGeschiedenis;
    juce::Range<double> tijdSelectie;     // Cmd+slepen in de lineaal

    // Uitleg-vak: kruisje = voor nu weg, "Niet meer tonen" = voorgoed (alle projecten)
    GedeeldeInstellingen instellingen;
    bool uitlegWeg = false;
    juce::Rectangle<float> uitlegVak, uitlegSluit, uitlegNooit;
    juce::Point<float> muis { -1.0f, -1.0f };

    // Selectie en slepen
    std::vector<int> selectie;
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
