// Test van PolyCore: hoe goed worden de noten van een akkoord gevonden?
#include "../Source/PolyCore.h"
#include <cstdio>
#include <cmath>
#include <vector>
#include <algorithm>
#include <random>

static const double SR = 44100.0;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf ("  FAIL: " __VA_ARGS__); } else { std::printf ("  ok: " __VA_ARGS__); } std::printf ("\n"); } while (0)

struct Reso
{
    double b0, a1, a2, y1 = 0, y2 = 0;
    Reso (double f, double bw) { const double r = std::exp (-M_PI * bw / SR), th = 2 * M_PI * f / SR;
        a1 = -2 * r * std::cos (th); a2 = r * r; b0 = 1 - r; }
    double p (double x) { const double y = b0 * x - a1 * y1 - a2 * y2; y2 = y1; y1 = y; return y; }
};

// Akkoord: meerdere pulstreinen door dezelfde formanten, elk met eigen fase.
static std::vector<float> akkoord (const std::vector<double>& midis, double sec)
{
    std::vector<float> out;
    std::vector<Reso> f1, f2, f3;
    for (size_t i = 0; i < midis.size(); ++i)
    {
        // elke noot een tikje andere formanten (andere klinker), zoals echte instrumenten
        f1.emplace_back (620 + 90 * (double) i, 90);
        f2.emplace_back (1500 + 200 * (double) i, 110);
        f3.emplace_back (2500 + 150 * (double) i, 160);
    }
    std::vector<double> phase (midis.size(), 0.0);
    std::mt19937 rng (3);
    std::normal_distribution<double> nz (0, 1);
    const int n = (int) (sec * SR);
    for (int i = 0; i < n; ++i)
    {
        double x = 0;
        for (size_t v = 0; v < midis.size(); ++v)
        {
            const double f = 440.0 * std::pow (2.0, (midis[v] - 69.0) / 12.0);
            phase[v] += f / SR;
            double p = 0;
            if (phase[v] >= 1) { phase[v] -= 1; p = 1; }
            p += 0.002 * nz (rng);
            x += f1[v].p (p) + 0.55 * f2[v].p (p) + 0.25 * f3[v].p (p);
        }
        out.push_back ((float) x);
    }
    double mx = 0; for (float v : out) mx = std::max (mx, (double) std::abs (v));
    for (float& v : out) v = (float) (v / (mx + 1e-12) * 0.5);
    return out;
}

struct Uitslag { int aantalFrames = 0; int goedAantal = 0; std::vector<int> gevonden; };

static Uitslag meet (const std::vector<float>& x, const std::vector<double>& verwacht)
{
    auto a = pc::analysePolyfoon (x.data(), (int) x.size(), SR, 512, 5);
    Uitslag u;
    u.gevonden.assign (verwacht.size(), 0);
    for (const auto& f : a.frames)
    {
        if (f.aantal == 0) continue;
        ++u.aantalFrames;
        if (f.aantal == (int) verwacht.size()) ++u.goedAantal;
        for (size_t e = 0; e < verwacht.size(); ++e)
        {
            bool raak = false;
            for (int v = 0; v < f.aantal; ++v)
                if (std::abs (f.stemmen[v].midi - verwacht[e]) < 0.35f) raak = true;
            if (raak) ++u.gevonden[e];
        }
    }
    return u;
}

static void test (const char* naam, const std::vector<double>& midis)
{
    auto x = akkoord (midis, 1.5);
    auto u = meet (x, midis);
    const int n = std::max (1, u.aantalFrames);
    std::printf ("\n%s (%zu noten) — %d klinkende frames\n", naam, midis.size(), u.aantalFrames);
    CHECK (u.aantalFrames > 50, "er zijn frames met inhoud (%d)", u.aantalFrames);
    CHECK (u.goedAantal > 0.75 * n, "aantal stemmen klopt in %d%% van de frames",
           (int) (100.0 * u.goedAantal / n));
    for (size_t e = 0; e < midis.size(); ++e)
        CHECK (u.gevonden[e] > 0.75 * n, "noot %.1f gevonden in %d%% van de frames",
               midis[e], (int) (100.0 * u.gevonden[e] / n));
}

int main()
{
    std::printf ("=== PolyCore: noten in een akkoord ===\n");
    test ("grote drieklank C4 E4 G4", { 60, 64, 67 });
    test ("mineur C4 Eb4 G4",         { 60, 63, 67 });
    test ("kwint C4 G4",              { 60, 67 });
    test ("enkele noot A3",           { 57 });
    test ("vierklank C4 E4 G4 B4",    { 60, 64, 67, 71 });

    // Nieuwe gevallen, niet gebruikt om de drempels af te stellen: andere ligging,
    // andere toonhoogte. Zo blijkt of het echt werkt of alleen op de voorbeeldjes.
    test ("drieklank een octaaf hoger C5 E5 G5", { 72, 76, 79 });
    test ("F groot F3 A3 C4",                    { 53, 57, 60 });
    test ("dicht bij elkaar C4 D4 E4",           { 60, 62, 64 });

    // De bloklaag: aaneengesloten frames met dezelfde noten worden één akkoord.
    {
        auto x = akkoord ({ 60, 64, 67 }, 1.5);
        auto a = pc::analysePolyfoon (x.data(), (int) x.size(), SR, 512, 5);
        CHECK (! a.blokken.empty(), "blokken: minstens één akkoord gevonden (%zu)", a.blokken.size());
        if (! a.blokken.empty())
        {
            const auto& b = a.blokken[0];
            CHECK (b.aantal == 3, "blok: 3 stemmen (%d)", b.aantal);
            CHECK (b.eind - b.begin > 0.5, "blok: duurt langer dan een halve seconde (%.2f s)", b.eind - b.begin);
            int raak = 0;
            for (double m : { 60.0, 64.0, 67.0 })
                for (int e = 0; e < b.aantal; ++e)
                    if (std::abs (b.midi[e] - (float) m) < 0.35f) { ++raak; break; }
            CHECK (raak == 3, "blok: noten 60/64/67 (%.0f van 3)", (double) raak);
        }
    }

    // stilte: geen stemmen
    {
        std::vector<float> stil (44100, 0.0f);
        auto a = pc::analysePolyfoon (stil.data(), (int) stil.size(), SR, 512, 5);
        int met = 0;
        for (const auto& f : a.frames) if (f.aantal > 0) ++met;
        CHECK (met == 0, "stilte levert geen stemmen op (%d frames met inhoud)", met);
    }

    std::printf ("\n%s (%d fouten)\n", fails ? "MISLUKT" : "ALLES OK", fails);
    return fails ? 1 : 0;
}
