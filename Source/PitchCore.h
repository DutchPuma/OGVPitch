// PitchCore — de rekenkern van OGV Pitch.
// Los van JUCE (alleen standaard C++), zodat hij apart te testen is.
//
//  1. analyse()      : pitch per frame meten (YIN, via FFT)
//  2. segmenteer()   : pitch-frames opknippen in noten
//  3. render()       : gecorrigeerde audio maken met PSOLA (formanten blijven behouden)
#pragma once

#include <vector>
#include <cstdint>
#include <cmath>
#include <memory>

namespace pc
{

// Eén meting van de pitch, elke `hop` samples.
struct PitchFrame
{
    float f0 = 0.0f;          // grondtoon in Hz (0 = geen toon / ruis)
    float confidence = 0.0f;  // 0..1, hoe zeker de meting is
    float rms = 0.0f;         // volume van dit stukje
};

struct Analysis
{
    double sampleRate = 44100.0;
    int hop = 256;
    float gate = 0.0f;                    // onder dit volume telt iets niet als toon
    std::vector<PitchFrame> frames;

    bool isVoiced (int i) const;          // telt dit frame als gezongen toon?
    float midi (int i) const;             // pitch als MIDI-nootnummer (float)
    double frameTime (int i) const { return (double) i * hop / sampleRate; }
};

// Een gezongen noot, zoals de editor hem laat zien.
// startFrame/endFrame = waar de noot in de opname staat (bron).
// outStart/outEnd     = waar hij na tijd-bewerking klinkt (in frames, mag een kommagetal zijn).
struct Note
{
    int startFrame = 0;          // eerste frame (incl.)
    int endFrame = 0;            // laatste frame (excl.)
    float detected = 60.0f;      // gemeten middenpitch (MIDI, float)
    float shift = 0.0f;          // verschuiving door de gebruiker, in halve tonen
    float drift = 0.0f;          // 0..1: hoeveel van het "wiebelen" wordt rechtgetrokken
    float formant = 0.0f;        // formant-verschuiving in halve tonen (+ = lichter, - = donkerder)
    float overgang = 0.0f;       // glijden vanaf de vorige noot, in milliseconden (0 = kort/natuurlijk)
    float vibrato = 1.0f;        // vibrato apart: 0 = weg, 1 = zoals gezongen, 2 = dubbel zo breed
    bool gedempt = false;        // "verwijderd": dit stuk klinkt niet meer
    float gain = 0.0f;           // volume van deze noot in dB (0 = zoals gezongen)
    float fadeIn = 0.0f;         // in- en uitfaden, in milliseconden (0 = geen fade)
    float fadeOut = 0.0f;
    double outStart = 0.0;
    double outEnd = 0.0;

    float target() const { return detected + shift; }
    bool tijdBewerkt() const { return std::abs (outStart - startFrame) > 0.01 || std::abs (outEnd - endFrame) > 0.01; }
    // bron-frame bij een uitgangs-frame binnen deze noot (en andersom)
    double bronVoorUit (double f) const;
    double uitVoorBron (double f) const;
};

// Verband tussen uitgangstijd en brontijd (in frames), opgebouwd uit de noten.
// Zonder tijd-bewerkingen is dit gewoon 1-op-1.
struct TijdKaart
{
    std::vector<std::pair<double, double>> punten;   // (bron, uit), oplopend
    double bronVoorUit (double uitFrame) const;
    double uitVoorBron (double bronFrame) const;
    bool isRecht() const;
};

// --- 1. Analyse ------------------------------------------------------------
// Meet de pitch van een mono-signaal. minHz/maxHz: zangbereik.
Analysis analyse (const float* x, int numSamples, double sampleRate,
                  int hop = 256, float minHz = 60.0f, float maxHz = 1400.0f);

// Stap-voor-stap analyse, voor tijdens het opnemen: geef steeds de hele buffer
// tot nu toe; hij rekent alleen de nieuwe frames uit. isEnd = true bij het laatste stuk.
class Analyser
{
public:
    Analyser (double sampleRate, int hop = 256, float minHz = 60.0f, float maxHz = 1400.0f);
    ~Analyser();
    int process (const float* x, int numSamplesSoFar, bool isEnd);  // geeft aantal nieuwe frames
    Analysis result;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    float maxRms = 0.0f;
};

// Meetfouten opruimen: octaaffouten terugzetten, losse uitschieters (medeklinkers,
// adem) en piepkleine stukjes "toon" weghalen. Wordt aan het eind van de analyse gedaan.
void schoonOp (Analysis& a);

// Snelle losse meting (voor de live pitch-grafiek). Geeft 0 bij geen toon.
float detectPitchOnce (const float* x, int numSamples, double sampleRate,
                       float minHz = 60.0f, float maxHz = 1400.0f,
                       float* confidenceOut = nullptr);

// --- 2. Noten --------------------------------------------------------------
std::vector<Note> segmenteer (const Analysis& a);

// Een noot maken voor een stuk van de opname (meet zelf de middenpitch).
Note maakNoot (const Analysis& a, int startFrame, int endFrame);

// Knippen: noot `index` in tweeën bij bron-frame `frame`. Geeft false als het niet kan.
bool knip (const Analysis& a, std::vector<Note>& notes, int index, int frame);

// Samenvoegen: noot first t/m last (aaneengesloten indexen) worden één noot.
bool voegSamen (const Analysis& a, std::vector<Note>& notes, int first, int last);

// Tijd van een noot zetten (in uitgangs-frames). Wordt begrensd zodat noten
// niet over elkaar heen gaan en niet extreem kort/lang worden.
void zetTijd (std::vector<Note>& notes, int index, double nieuwStart, double nieuwEind, int numFrames);

TijdKaart bouwTijdKaart (const std::vector<Note>& notes, int numFrames);

// --- Auto-correctie ----------------------------------------------------------
struct Toonsoort
{
    int grondtoon = 0;      // 0 = C ... 11 = B
    bool mineur = false;
    float zekerheid = 0.0f; // 0..1: hoe duidelijk de toonsoort is
};

// Raadt de toonsoort uit de gezongen noten (lange noten tellen zwaarder).
Toonsoort herkenToonsoort (const std::vector<Note>& notes);

// Dichtstbijzijnde toon in een schaal. schaal: 0 = chromatisch, 1 = majeur, 2 = mineur.
float naarSchaal (float midi, int grondtoon, int schaal);

// Corrigeert noten automatisch: naar de dichtstbijzijnde toon in de schaal, plus wat
// rechttrekken. sterkte 0..1: 0 = niets, ~0.6 = natuurlijk, 1 = hard (robot-sound).
// Gaat altijd uit van de gemeten toon, dus opnieuw aanroepen met een andere sterkte stapelt niet.
void autoCorrectie (std::vector<Note>& notes, int grondtoon, int schaal, float sterkte);

// Macro zoals "Correct Pitch" in Melodyne, met twee losse knoppen:
// naarToon 0..1 = hoeveel het midden van elke noot naar de dichtstbijzijnde toon in de schaal gaat,
// drift 0..1    = hoeveel het langzame wiebelen binnen de noot wordt rechtgetrokken.
// Gaat uit van de gemeten toon (niet stapelen); vibrato en overgangen blijven zoals ze zijn.
void macroCorrectie (std::vector<Note>& notes, int grondtoon, int schaal, float naarToon, float drift);

// Correctie per bron-frame: pitch-factor (1 = niets doen) en formant-factor (1 = niets doen).
void bouwCorrectie (const Analysis& a, const std::vector<Note>& notes,
                    std::vector<float>& ratioOut, std::vector<float>* formantOut = nullptr,
                    std::vector<float>* targetMidiOut = nullptr, std::vector<float>* volumeOut = nullptr);

// Noten op het raster zetten: begin (en eind) naar de dichtstbijzijnde rasterlijn.
// rasterFrames = afstand tussen rasterlijnen in frames.
void kwantiseer (std::vector<Note>& notes, const std::vector<int>& welke, double rasterFrames, int numFrames);

// --- 3. Render -------------------------------------------------------------
// TD-PSOLA: verschuift pitch en timing zonder de klankkleur te veranderen
// (tenzij je de formant bewust verschuift).
// markerBron: signaal waarop de pitch-markers worden gezocht (standaard x zelf). Geef bij
// stereo voor het side-kanaal het mid-kanaal mee, dan blijven links en rechts precies in fase.
// Toon/ruis-scheiding van één signaal, bewaard tussen renders (de render rekent alleen uit wat
// hij nodig heeft; bij een andere opname of analyse begint hij vanzelf opnieuw).
class ToonScheiding
{
public:
    ToonScheiding();
    ~ToonScheiding();
    void zorgVoor (const float* x, int n, const Analysis& a, int van, int tot);   // samples [van, tot)
    const float* toon() const;   // wat door PSOLA moet (x waar nog niet uitgerekend), of nullptr
    void wis();
private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

std::vector<float> render (const float* x, int numSamples, const Analysis& a,
                           const std::vector<float>& ratio,
                           const std::vector<float>* formant = nullptr,
                           const TijdKaart* kaart = nullptr,
                           const std::vector<float>* volume = nullptr,
                           const float* markerBron = nullptr,
                           ToonScheiding* scheiding = nullptr,
                           bool ruisApart = true);   // false: geen toon/ruis-scheiding voor dit signaal

// Adem en sisklanken binnen noten apart houden (standaard aan): alleen het toon-deel wordt
// verschoven, de ruis blijft zoals hij was. Uitzetten is er voor vergelijken en testen.
void zetToonRuisScheiding (bool aan);
bool toonRuisScheiding();

// Andere sample rate (band-begrensd, zonder aliasing). Geeft floor(n * srUit / srIn) samples.
std::vector<float> herbemonster (const float* x, int n, double srIn, double srUit);

// Hulpjes
inline float hzNaarMidi (float hz)   { return 69.0f + 12.0f * std::log2 (hz / 440.0f); }
inline float midiNaarHz (float midi) { return 440.0f * std::pow (2.0f, (midi - 69.0f) / 12.0f); }

} // namespace pc
