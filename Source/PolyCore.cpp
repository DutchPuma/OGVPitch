// PolyCore — meerdere grondtonen per frame (zie PolyCore.h).
// Los van JUCE en los van PitchCore, zodat het apart te testen is.
#include "PolyCore.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace pc
{
namespace
{

constexpr double kPi = 3.14159265358979323846;

// Drempels van de stemkeuze, bij elkaar zodat je ze in één keer kunt bijstellen.
// Ze zijn afgesteld op synthetische akkoorden (zie tests/poly_test.cpp); op echte
// opnames is dit het eerste dat je opnieuw moet ijken.
constexpr double kZelfdeNootSemis    = 0.6;    // dichterbij dan dit = dezelfde noot
constexpr double kBoventoonSemis     = 0.45;   // boventoon of deler van een gevonden stem
constexpr double kMinAandeelVolgende = 0.25;   // t.o.v. de sterkste stem
constexpr double kMinSterkteEerste   = 0.03;   // absolute vloer voor de eerste stem
constexpr double kMaxScoreVerlies    = 6.0;    // log-som; een zwakkere kandidaat telt niet

int nextPow2 (int v) { int p = 1; while (p < v) p <<= 1; return p; }

// Radix-2 FFT (in-place).
void fft (std::vector<double>& re, std::vector<double>& im)
{
    const int n = (int) re.size();
    for (int i = 1, j = 0; i < n; ++i)
    {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) { std::swap (re[(size_t) i], re[(size_t) j]); std::swap (im[(size_t) i], im[(size_t) j]); }
    }
    for (int len = 2; len <= n; len <<= 1)
    {
        const double ang = -2.0 * kPi / len;
        for (int i = 0; i < n; i += len)
            for (int k = 0; k < len / 2; ++k)
            {
                const double wr = std::cos (ang * k), wi = std::sin (ang * k);
                const double ur = re[(size_t) (i + k)], ui = im[(size_t) (i + k)];
                const double vr = re[(size_t) (i + k + len / 2)] * wr - im[(size_t) (i + k + len / 2)] * wi;
                const double vi = re[(size_t) (i + k + len / 2)] * wi + im[(size_t) (i + k + len / 2)] * wr;
                re[(size_t) (i + k)] = ur + vr;  im[(size_t) (i + k)] = ui + vi;
                re[(size_t) (i + k + len / 2)] = ur - vr;  im[(size_t) (i + k + len / 2)] = ui - vi;
            }
    }
}

struct Spectrum
{
    int N = 4096;
    double sr = 44100.0;
    std::vector<double> mag;
    double piek = 0.0;

    double hz (int k) const { return k * sr / N; }

    // magnitude met parabolische interpolatie, 0 buiten de band
    double op (double f) const
    {
        const double pos = f * N / sr;
        const int k = (int) pos;
        if (k < 1 || k + 1 >= (int) mag.size()) return 0.0;
        const double t = pos - k;
        return (1.0 - t) * mag[(size_t) k] + t * mag[(size_t) (k + 1)];
    }
};

// Hoe goed past grondtoon f0 op het (nog niet verklaarde) spectrum?
// Log-som, zodat een kandidaat die een harmonische mist zwaar verliest: een
// subharmonische (f0/2) heeft geen oneven harmonischen en valt daardoor af.
double harmonicScore (const Spectrum& s, double f0, double eps)
{
    double score = 0.0;
    int gebruikt = 0;
    for (int h = 1; h <= 12; ++h)
    {
        const double f = f0 * h;
        if (f > 9000.0 || f >= s.sr * 0.5) break;
        // Lage harmonischen zeggen meer over de grondtoon dan hoge: weeg ze zwaarder.
        score += std::log (s.op (f) + eps) / std::sqrt ((double) h);
        ++gebruikt;
    }
    if (gebruikt < 2) return -1e9;

    // Bonus als de grondtoon (of zijn octaaf erboven) echt in het spectrum staat. Zonder
    // dit wint een subharmonische die toevallig op boventonen valt van de echte noot.
    const double grond = s.op (f0), octaaf = s.op (f0 * 2.0);
    if (std::max (grond, octaaf) > 0.05 * s.piek) score += 1.2;
    return score;
}

} // namespace

PolyAnalysis analysePolyfoon (const float* x, int numSamples, double sampleRate,
                              int hop, int maxStemmen, float minHz, float maxHz)
{
    PolyAnalysis out;
    out.sampleRate = sampleRate;
    out.hop = std::max (1, hop);
    hop = out.hop;
    if (numSamples <= 0 || sampleRate <= 0.0) return out;

    maxStemmen = std::clamp (maxStemmen, 1, 6);

    // Venster: lang genoeg voor lage noten (minstens ~4 perioden van minHz), niet zo
    // lang dat losse noten in elkaar schuiven.
    int N = nextPow2 (std::max (2048, (int) std::round (4.0 * sampleRate / minHz)));
    N = std::min (N, 16384);

    Spectrum s;
    s.N = N;
    s.sr = sampleRate;
    s.mag.assign ((size_t) (N / 2), 0.0);

    std::vector<double> re ((size_t) N), im ((size_t) N);
    std::vector<double> venster ((size_t) N);
    for (int i = 0; i < N; ++i)
        venster[(size_t) i] = 0.5 - 0.5 * std::cos (2.0 * kPi * i / (N - 1));

    const int aantalFrames = std::max (1, numSamples / hop);
    for (int f = 0; f < aantalFrames; ++f)
    {
        const int mid = f * hop;
        const int start = mid - N / 2;

        double rms = 0.0;
        for (int i = 0; i < N; ++i)
        {
            const int k = start + i;
            const double v = (k >= 0 && k < numSamples) ? x[k] : 0.0;
            re[(size_t) i] = v * venster[(size_t) i];
            im[(size_t) i] = 0.0;
            rms += v * v;
        }
        PolyFrame frame;
        frame.tijd = (double) mid / sampleRate;
        if (std::sqrt (rms / N) < 0.002) { out.frames.push_back (frame); continue; }

        fft (re, im);
        s.piek = 0.0;
        for (int k = 1; k < N / 2; ++k)
        {
            s.mag[(size_t) k] = std::sqrt (re[(size_t) k] * re[(size_t) k] + im[(size_t) k] * im[(size_t) k]);
            s.piek = std::max (s.piek, s.mag[(size_t) k]);
        }
        if (s.piek < 1e-6) { out.frames.push_back (frame); continue; }

        const double eps = s.piek * 1e-3;

        // Kandidaten: elke duidelijke spectrale piek, gedeeld door 1..8 (zo komen ook
        // noten met een zwakke grondtoon in beeld).
        std::vector<int> pieken;
        const int kMin = std::max (1, (int) (minHz * N / sampleRate));
        const int kMax = std::min (N / 2 - 2, (int) ((maxHz * 8.0) * N / sampleRate));
        for (int k = kMin; k <= kMax; ++k)
            if (s.mag[(size_t) k] > s.piek * 0.02
                && s.mag[(size_t) k] >= s.mag[(size_t) (k - 1)]
                && s.mag[(size_t) k] > s.mag[(size_t) (k + 1)])
                pieken.push_back (k);

        std::vector<double> kandidaten;
        for (int k : pieken)
            for (int d = 1; d <= 4; ++d)
            {
                const double f0 = s.hz (k) / d;
                if (f0 >= minHz && f0 <= maxHz) kandidaten.push_back (f0);
            }
        std::sort (kandidaten.begin(), kandidaten.end());
        kandidaten.erase (std::unique (kandidaten.begin(), kandidaten.end(),
                                       [] (double a, double b) { return std::abs (a - b) < 1.5; }),
                          kandidaten.end());

        double eersteScore = 0.0, eersteVerklaard = 0.0;
        for (int stem = 0; stem < maxStemmen; ++stem)
        {
            double besteF = 0.0, besteScore = -1e9;
            for (double f0 : kandidaten)
            {
                bool teDichtbij = false;
                for (int e = 0; e < frame.aantal; ++e)
                {
                    const double vorige = frame.stemmen[e].f0;
                    // Dezelfde noot (binnen een halve toon), of een boventoon van een noot
                    // die er al staat. Die tolerantie moet strak: een echte boventoon zit
                    // binnen een paar cent, terwijl buurnoten een halve toon uit elkaar
                    // liggen (B4 vs C4's octaaf scheelt er maar één).
                    if (std::abs (12.0 * std::log2 (f0 / vorige)) < kZelfdeNootSemis) { teDichtbij = true; break; }
                    for (int veelvoud = 2; veelvoud <= 6; ++veelvoud)
                        if (std::abs (12.0 * std::log2 (f0 / (vorige * veelvoud))) < kBoventoonSemis) { teDichtbij = true; break; }
                    if (teDichtbij) break;
                    // ... of een OCTAAF/DELER van een noot die er al staat. Zonder dit zet hij
                    // C3 en E3 als extra "noten" onder C4 en E4, en dan zijn de échte
                    // bovenstemmen (B4) nooit aan de beurt.
                    for (int deler = 2; deler <= 6; ++deler)
                        if (std::abs (12.0 * std::log2 ((f0 * deler) / vorige)) < kBoventoonSemis) { teDichtbij = true; break; }
                    if (teDichtbij) break;
                }
                if (teDichtbij) continue;

                double sc = harmonicScore (s, f0, eps);
                if (sc > besteScore) { besteScore = sc; besteF = f0; }
            }
            if (besteF <= 0.0) break;
            if (stem == 0) eersteScore = besteScore;
            // Volgende stemmen moeten echt iets toevoegen (anders is het een boventoon of
            // een meetfout). Deze score-grens is een tweede slot op de deur naast de
            // energie-toets hieronder: de energie-toets is strenger in de praktijk, maar
            // deze vangt een kandidaat die veel ruis meepakt zonder echt te passen.
            if (stem > 0 && besteScore < eersteScore - kMaxScoreVerlies) break;

            // Sterkte: welk deel van het spectrum deze stem verklaart.
            double verklaard = 0.0, totaalMag = 0.0;
            for (int h = 1; h <= 12; ++h)
            {
                const double f = besteF * h;
                if (f > 9000.0 || f >= s.sr * 0.5) break;
                verklaard += s.op (f);
            }
            for (int k = kMin; k <= std::min (kMax, N / 2 - 2); ++k) totaalMag += s.mag[(size_t) k];

            const double sterkte = std::clamp (totaalMag > 0 ? verklaard / totaalMag : 0.2, 0.0, 1.0);
            // Een volgende stem moet echt gewicht hebben ten opzichte van de sterkste stem.
            // Een vaste drempel werkt hier niet: in een vierklank verdeelt de energie zich
            // over vier noten, dus elke noot is dan vanzelf "zwak".
            if (stem == 0)
            {
                if (sterkte < kMinSterkteEerste) break;
                eersteVerklaard = verklaard;
            }
            else if (verklaard < kMinAandeelVolgende * eersteVerklaard)
                break;

            PolyStem ps;
            ps.f0 = (float) besteF;
            ps.midi = 69.0f + 12.0f * std::log2 ((float) besteF / 440.0f);
            ps.sterkte = (float) sterkte;
            frame.stemmen[frame.aantal++] = ps;

            // Geen harmonischen wegstrepen: bij een kwint ligt de grondtoon van de ene
            // noot 1 Hz van een boventoon van de andere (C4 x3 = 785, G4 = 784), dus
            // wegstrepen haalt precies de noot weg die je zoekt. In plaats daarvan
            // verhindert de kandidatenlijst hierboven dat een boventoon als eigen noot
            // wordt toegevoegd (zie de veelvoud-test).
        }

        // op sterkte sorteren (sterkste stem eerst)
        std::sort (frame.stemmen, frame.stemmen + frame.aantal,
                   [] (const PolyStem& a, const PolyStem& b) { return a.sterkte > b.sterkte; });
        out.frames.push_back (frame);
    }

    // Blokken: aaneengesloten frames met hetzelfde aantal stemmen en dezelfde noten.
    const double frameSec = (double) hop / sampleRate;
    size_t i = 0;
    while (i < out.frames.size())
    {
        if (out.frames[i].aantal == 0) { ++i; continue; }
        const size_t begin = i;
        size_t eind = i;
        while (eind + 1 < out.frames.size())
        {
            const PolyFrame& a = out.frames[eind];
            const PolyFrame& b = out.frames[eind + 1];
            if (b.aantal != a.aantal) break;
            bool gelijk = true;
            for (int e = 0; e < a.aantal; ++e)
                if (std::abs (12.0 * std::log2 (b.stemmen[e].f0 / a.stemmen[e].f0)) > 0.8) { gelijk = false; break; }
            if (! gelijk) break;
            ++eind;
        }

        if ((int) (eind - begin + 1) >= std::max (2, (int) std::round (0.08 / frameSec)))
        {
            PolyAnalysis::Blok blok;
            blok.begin = out.frames[begin].tijd;
            blok.eind = out.frames[eind].tijd + frameSec;
            // mediaan per stem over het blok (tegen losse meetfouten)
            const int aantal = out.frames[begin].aantal;
            blok.aantal = aantal;
            for (int e = 0; e < aantal; ++e)
            {
                std::vector<float> v;
                for (size_t k = begin; k <= eind; ++k) v.push_back (out.frames[k].stemmen[e].midi);
                std::sort (v.begin(), v.end());
                blok.midi[e] = v[v.size() / 2];
                blok.sterkte[e] = out.frames[begin].stemmen[e].sterkte;
            }
            out.blokken.push_back (blok);
        }
        i = eind + 1;
    }

    return out;
}

} // namespace pc
