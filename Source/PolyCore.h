// PolyCore — meerdere grondtonen tegelijk vinden (akkoorden).
//
// Dit is de meetkant van polyfoon werken: per frame hoeveel stemmen er klinken en
// welke grondtoon elk heeft. Melodyne noemt de bewerkbare variant "DNA"; dat is
// spectrale resynthese per noot en dat is een eigen implementatie (en patent van
// Celemony), dus dat zit hier bewust niet in. Wat hier wel in zit, is de stap die
// daarvoor nodig is en die los te testen is: weten welke noten er in een akkoord
// zitten, ook als ze door één kabel naar buiten komen.
//
// Nog niet aangesloten op de editor of de render: dit is de detectielaag, met eigen
// test (cmake --build build --target ogvpitch_poly_test).
//
// Aanpak: STFT, spectrale pieken zoeken, elk kandidaat-grondtoon beoordelen op de
// som van zijn harmonischen (lage harmonischen wegen zwaarder), de winnaar als stem
// opnemen en opnieuw zoeken met dezelfde kandidatenlijst. Er wordt NIET wegge-
// streept: bij een kwint ligt de grondtoon van de ene noot 1 Hz van een boventoon
// van de andere (C4 x3 = 785, G4 = 784), dus wegstrepen haalt de noot weg die je
// zoekt. In plaats daarvan verwerpt de kandidatenlijst alles wat een boventoon of
// een octaaf/deler van een gevonden stem is.
//
// Beperkingen (gemeten, niet weggeschreven):
//
// 1. Een echte octaafverdubbeling (C4 + C5) levert één stem op. C5's grondtoon is
//    C4's tweede harmonische en dus niet te scheiden zonder de klank per noot te
//    kennen. Dat is inherent aan deze aanpak, geen instelfout.
// 2. Een laag akkoord met maxStemmen boven het echte aantal stemmen levert extra
//    stemmen op: E2 G2 B2 met maxStemmen = 6 gaf gemiddeld 5,4 stemmen, met 35,8
//    en 54,1 Hz als verzonnen noten (die passen op de flanken van de echte
//    grondtonen). Zet maxStemmen dus op het aantal stemmen dat je verwacht; met
//    maxStemmen = 3 klopt datzelfde akkoord wel.
// 3. Een noot met een zwakke grondtoon kan wegvallen naast een sterkere noot.
//    Strenger filteren op de grondtoon hielp wel tegen (2), maar gooide echte
//    noten weg (B4 naast C4's octaaf, A3 in F groot), dus dat is het niet waard.
#pragma once

#include <vector>

namespace pc
{

struct PolyStem
{
    float f0 = 0.0f;        // grondtoon in Hz
    float midi = 0.0f;      // dezelfde, als nootnummer
    float sterkte = 0.0f;   // 0..1, hoeveel van het spectrum deze stem verklaart
};

struct PolyFrame
{
    int aantal = 0;                 // hoeveel stemmen gevonden (0 = stilte/ruis)
    PolyStem stemmen[6];
    double tijd = 0.0;              // seconde
};

struct PolyAnalysis
{
    double sampleRate = 44100.0;
    int hop = 512;
    std::vector<PolyFrame> frames;

    // Noten die over meerdere frames stabiel zijn, per stem gesorteerd op sterkte.
    // (Eén regel per klinkend akkoord: van tijd tot tijd welke noten.)
    struct Blok
    {
        double begin = 0.0, eind = 0.0;       // seconden
        int aantal = 0;
        float midi[6] = {};
        float sterkte[6] = {};
    };
    std::vector<Blok> blokken;
};

// maxStemmen: hoeveel noten er maximaal in één frame gezocht worden (3 is genoeg
// voor een drieklank, 4 à 5 voor piano-akkoorden).
PolyAnalysis analysePolyfoon (const float* x, int numSamples, double sampleRate,
                              int hop = 512, int maxStemmen = 4,
                              float minHz = 60.0f, float maxHz = 1400.0f);

} // namespace pc
