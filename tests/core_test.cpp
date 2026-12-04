// Test van PitchCore met een nagemaakte "stem" (pulsen door formant-filters).
#include "../Source/PitchCore.h"
#include <chrono>
#include <cstdio>
#include <cmath>
#include <random>
#include <vector>
#include <algorithm>
#include <complex>
#include <array>

static const double SR = 44100.0;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { ++fails; std::printf ("  FAIL: " __VA_ARGS__); std::printf ("\n"); } else { std::printf ("  ok: " __VA_ARGS__); std::printf ("\n"); } } while (0)

// Resonator (2-pool) als formant
struct Reso {
    double b0, a1, a2, y1 = 0, y2 = 0;
    Reso (double f, double bw) {
        double r = std::exp (-M_PI * bw / SR), th = 2 * M_PI * f / SR;
        a1 = -2 * r * std::cos (th); a2 = r * r; b0 = 1 - r;
    }
    double p (double x) { double y = b0 * x - a1 * y1 - a2 * y2; y2 = y1; y1 = y; return y; }
};

// stem: lijst van (midi, duur s, vibrato-diepte halve tonen); midi<0 = stilte
std::vector<float> maakStem (const std::vector<std::array<double,3>>& delen)
// Vaste teststem voor de bestaande tests: formanten 700/1220/2600 met gewichten
// 0,6/0,3. Dat is precies waar Henv/envErr op zijn gekalibreerd, dus deze blijft los
// van maakToon hieronder, dat juist andere formanten en gewichten nodig heeft.
{
    std::vector<float> out;
    Reso f1 (700, 90), f2 (1220, 110), f3 (2600, 160);
    double phase = 0; std::mt19937 rng (1); std::normal_distribution<double> nz (0, 1);
    for (auto& d : delen) {
        int n = (int) (d[1] * SR);
        for (int i = 0; i < n; ++i) {
            double x = 0;
            if (d[0] > 0) {
                double t = i / SR;
                double midi = d[0] + d[2] * std::sin (2 * M_PI * 5.5 * t);
                double f = 440 * std::pow (2, (midi - 69) / 12);
                phase += f / SR;
                if (phase >= 1) { phase -= 1; x = 1.0; }   // glottale puls
                x += 0.002 * nz (rng);
            } else x = 0.0005 * nz (rng);
            double y = f1.p (x) + 0.6 * f2.p (x) + 0.3 * f3.p (x);
            out.push_back ((float) y);
        }
    }
    float mx = 0; for (float v : out) mx = std::max (mx, std::abs (v));
    for (float& v : out) v = v / mx * 0.5f;
    return out;
}

// Hoe goed volgen de boventonen de echte klankkleur (formant-filter)? Fout in dB.
double Henv (double f)
{
    auto R = [&] (double fc, double bw) {
        double r = std::exp (-M_PI * bw / SR), th = 2 * M_PI * fc / SR;
        std::complex<double> z = std::polar (1.0, -2 * M_PI * f / SR);
        return std::complex<double> (1 - r) / (1.0 + (-2 * r * std::cos (th)) * z + r * r * z * z);
    };
    return std::abs (R (700, 90) + 0.6 * R (1220, 110) + 0.3 * R (2600, 160));
}
double envErr (const std::vector<float>& y, int st, int len, double f0)
{
    std::vector<double> e;
    for (int k = 1; k * f0 < 3000; ++k) {
        double f = k * f0; std::complex<double> s = 0;
        for (int i = 0; i < len; ++i) { double w = 0.5 - 0.5 * std::cos (2 * M_PI * i / (len - 1)); s += w * (double) y[st + i] * std::polar (1.0, -2 * M_PI * f * i / SR); }
        e.push_back (20 * std::log10 (std::abs (s) + 1e-12) - 20 * std::log10 (Henv (f)));
    }
    double m = 0; for (double v : e) m += v; m /= e.size();
    double err = 0; for (double v : e) err += std::abs (v - m); return err / e.size();
}

float medianPitch (const pc::Analysis& a, int f0, int f1)
{
    std::vector<float> v;
    for (int i = f0; i < f1; ++i) if (a.isVoiced (i)) v.push_back (a.midi (i));
    if (v.empty()) return -1;
    std::sort (v.begin(), v.end());
    return v[v.size() / 2];
}

// --- octaaf-regressies ------------------------------------------------------
// Toon met eigen formanten. F1 op 2 x f0 is precies de situatie waarin een
// klassieke YIN-detector ("eerste dip onder een drempel") een octaaf te hoog gaat.
// Met glijdtNaar schuift het LAATSTE segment van zijn eigen toon naar die waarde.
// (Bewust niet alle segmenten: anders zou een tweedelig loopje stilletjes naar één
// toon toe glijden.)
std::vector<float> maakToon (const std::vector<std::array<double,3>>& delen,
                             double ff1, double ff2, double ff3, double glijdtNaar = -1.0)
{
    std::vector<float> out;
    Reso f1 (ff1, 90), f2 (ff2, 110), f3 (ff3, 160);
    double phase = 0; std::mt19937 rng (4); std::normal_distribution<double> nz (0, 1);
    for (size_t seg = 0; seg < delen.size(); ++seg)
    {
        const auto& d = delen[seg];
        const int n = (int) (d[1] * SR);
        const bool laatste = seg + 1 == delen.size();
        const double doel = (glijdtNaar >= 0.0 && laatste) ? glijdtNaar : d[0];
        for (int i = 0; i < n; ++i)
        {
            double x = 0;
            if (d[0] > 0)
            {
                const double t = i / SR;
                const double midi = d[0] + (doel - d[0]) * ((double) i / n)
                                    + d[2] * std::sin (2 * M_PI * 5.5 * t);
                const double f = 440 * std::pow (2, (midi - 69) / 12);
                phase += f / SR;
                if (phase >= 1) { phase -= 1; x = 1; }
                x += 0.002 * nz (rng);
            }
            else x = 0.0005 * nz (rng);
            out.push_back ((float) (f1.p (x) + 0.55 * f2.p (x) + 0.25 * f3.p (x)));
        }
    }
    float mx = 0; for (float v : out) mx = std::max (mx, std::abs (v));
    for (float& v : out) v = v / mx * 0.5f;
    return out;
}

// Onafhankelijke toonhoogtemeting: de KORTSTE periode met een periodiciteit van
// minstens 0,99. Een octaafverschuiving valt daarmee op (dan is de halve periode
// immers ook periodiek), terwijl een gewone autocorrelatie-piek dat niet ziet.
// De piek wordt met een parabool verfijnd: één sample is bij A4 al ~17 cent, en
// zonder die verfijning zou een correctie van 35 cent onzichtbaar blijven.
// De 0,99-drempel heeft ruimte nodig: bij een signaal met een sterke tweede
// harmonische is rho(T) ~0,999 en rho(T/2) ~0,95. Komt T/2 boven 0,99, dan meldt
// deze meter het octaaf -- dat is dan ook echt de kortste periode van het signaal.
float meetPeriode (const std::vector<float>& x, int van, int len)
{
    if (van < 0 || len < 1024 || van + len > (int) x.size()) return 0.0f;
    double mean = 0; for (int i = 0; i < len; ++i) mean += x[(size_t) (van + i)];
    mean /= len;
    std::vector<double> d ((size_t) len);
    for (int i = 0; i < len; ++i) d[(size_t) i] = x[(size_t) (van + i)] - mean;

    auto rho = [&] (int lag) -> double
    {
        double s = 0, e1 = 0, e2 = 0;
        for (int i = 0; i + lag < len; ++i)
        {
            s += d[(size_t) i] * d[(size_t) (i + lag)];
            e1 += d[(size_t) i] * d[(size_t) i];
            e2 += d[(size_t) (i + lag)] * d[(size_t) (i + lag)];
        }
        return (e1 > 1e-9 && e2 > 1e-9) ? s / std::sqrt (e1 * e2) : 0.0;
    };

    const int lo = (int) (SR / 1400.0), hi = (int) (SR / 60.0);
    for (int lag = lo; lag <= hi; ++lag)
    {
        if (rho (lag) < 0.99) continue;
        double tau = lag;
        if (lag > lo && lag + 1 <= hi)
        {
            const double a = rho (lag - 1), b = rho (lag), c = rho (lag + 1);
            const double den = a - 2.0 * b + c;
            if (den < -1e-12) tau = lag + std::clamp (0.5 * (a - c) / den, -0.5, 0.5);
        }
        return (float) (SR / tau);
    }
    return 0.0f;
}

int main()
{
    // A3 iets te hoog (+0.3), stilte, C4 met vibrato, D4 direct erachter
    auto x = maakStem ({ {57.3, 0.8, 0.0}, {-1, 0.3, 0}, {60.0, 1.0, 0.35}, {62.0, 0.7, 0.05}, {-1, 0.3, 0} });
    std::printf ("Signaal: %.2f s\n", x.size() / SR);

    auto t0 = std::chrono::steady_clock::now();
    auto a = pc::analyse (x.data(), (int) x.size(), SR, 256);
    auto t1 = std::chrono::steady_clock::now();
    double ms = std::chrono::duration<double, std::milli> (t1 - t0).count();
    std::printf ("Analyse: %.1f ms (%.0fx sneller dan realtime)\n", ms, (x.size() / SR * 1000) / ms);

    auto notes = pc::segmenteer (a);
    std::printf ("Noten gevonden: %zu\n", notes.size());
    for (auto& n : notes)
        std::printf ("   %.3f-%.3f s  midi %.2f\n", a.frameTime (n.startFrame), a.frameTime (n.endFrame), n.detected);

    CHECK (notes.size() == 3, "3 noten (A3, C4 met vibrato, D4)");
    if (notes.size() == 3) {
        CHECK (std::abs (notes[0].detected - 57.3f) < 0.1f, "noot 1 = 57.3 (%.2f)", notes[0].detected);
        CHECK (std::abs (notes[1].detected - 60.0f) < 0.15f, "noot 2 = 60.0 (%.2f)", notes[1].detected);
        CHECK (std::abs (notes[2].detected - 62.0f) < 0.1f, "noot 3 = 62.0 (%.2f)", notes[2].detected);
    }

    // niets bewerkt => exact gelijk
    {
        std::vector<float> ratio;
        pc::bouwCorrectie (a, notes, ratio);
        auto y = pc::render (x.data(), (int) x.size(), a, ratio);
        bool same = std::equal (x.begin(), x.end(), y.begin());
        CHECK (same, "zonder bewerking komt het origineel er exact uit");
    }

    if (notes.size() == 3) {
        // noot 1: op toon trekken (57.3 -> 57) + 2 halve tonen omhoog => 59
        notes[0].shift = std::round (notes[0].detected) - notes[0].detected + 2.0f;
        // noot 2: vibrato volledig plat
        notes[1].drift = 1.0f;
        // noot 3: 3 halve tonen omlaag
        notes[2].shift = -3.0f;

        std::vector<float> ratio;
        pc::bouwCorrectie (a, notes, ratio);
        t0 = std::chrono::steady_clock::now();
        auto y = pc::render (x.data(), (int) x.size(), a, ratio);
        t1 = std::chrono::steady_clock::now();
        std::printf ("Render: %.1f ms\n", std::chrono::duration<double, std::milli> (t1 - t0).count());

        auto b = pc::analyse (y.data(), (int) y.size(), SR, 256);
        auto mid = [&] (const pc::Note& n) { int l = n.endFrame - n.startFrame; return std::pair<int,int> (n.startFrame + l / 4, n.endFrame - l / 4); };

        auto [s0, e0] = mid (notes[0]);
        float p0 = medianPitch (b, s0, e0);
        CHECK (std::abs (p0 - 59.0f) < 0.15f, "noot 1 na bewerking = 59.0 (%.2f)", p0);

        auto [s1, e1] = mid (notes[1]);
        std::vector<float> v; for (int i = s1; i < e1; ++i) if (b.isVoiced (i)) v.push_back (b.midi (i));
        std::vector<float> v0; for (int i = s1; i < e1; ++i) if (a.isVoiced (i)) v0.push_back (a.midi (i));
        auto pct = [] (std::vector<float> w, double q) { std::sort (w.begin(), w.end()); return w[(size_t) (q * (w.size() - 1))]; };
        float mn = pct (v, 0.05), mx = pct (v, 0.95), mn0 = pct (v0, 0.05), mx0 = pct (v0, 0.95);
        std::printf ("   vibrato-breedte voor %.2f, na %.2f halve tonen\n", mx0 - mn0, mx - mn);
        CHECK ((mx - mn) < 0.35f * (mx0 - mn0), "vibrato van noot 2 grotendeels weg");

        auto [s2, e2] = mid (notes[2]);
        float p2 = medianPitch (b, s2, e2);
        CHECK (std::abs (p2 - 59.0f) < 0.15f, "noot 3 na bewerking = 59.0 (%.2f)", p2);

        // stilte tussen noot 1 en 2 is onaangeraakt
        int q0 = (int) (0.92 * SR), q1 = (int) (1.0 * SR);
        bool still = true; for (int i = q0; i < q1; ++i) if (x[i] != y[i]) still = false;
        CHECK (still, "stilte tussen de noten blijft origineel");

        // geen klikken: grootste sample-sprong niet veel groter dan in origineel
        float jx = 0, jy = 0;
        for (size_t i = 1; i < x.size(); ++i) { jx = std::max (jx, std::abs (x[i] - x[i-1])); jy = std::max (jy, std::abs (y[i] - y[i-1])); }
        std::printf ("   grootste sprong: origineel %.3f, bewerkt %.3f\n", jx, jy);
        CHECK (jy < jx * 1.6f, "geen klikken");
    }

    // formanten: één lange noot 4 halve tonen omlaag en omhoog
    for (double sh : { -4.0, 4.0 })
    {
        auto st = maakStem ({ {62.0, 1.0, 0.0} });
        auto an = pc::analyse (st.data(), (int) st.size(), SR, 256);
        auto nn = pc::segmenteer (an);
        if (nn.size() != 1) { CHECK (false, "1 noot verwacht"); continue; }
        nn[0].shift = (float) sh;
        std::vector<float> r; pc::bouwCorrectie (an, nn, r);
        auto y = pc::render (st.data(), (int) st.size(), an, r);
        double fac = std::pow (2.0, sh / 12); std::vector<float> rs (st.size());
        for (size_t i = 0; i < rs.size(); ++i) { double p = i * fac; size_t k = (size_t) p; rs[i] = k + 1 < st.size() ? (float) ((1 - (p - k)) * st[k] + (p - k) * st[k + 1]) : 0; }
        double fn = pc::midiNaarHz ((float) (62 + sh));
        double eT = envErr (y, 15000, 8192, fn), eR = envErr (rs, 10000, 8192, fn);
        CHECK (eT < 0.5 * eR, "formanten blijven staan bij %+.0f (klankfout %.1f dB, gewoon resamplen %.1f dB)", sh, eT, eR);
    }

    // incrementeel analyseren = zelfde resultaat als in één keer
    {
        pc::Analyser an (SR, 256);
        for (int n = 1000; n < (int) x.size(); n += 1000) an.process (x.data(), n, false);
        an.process (x.data(), (int) x.size(), true);
        bool same = an.result.frames.size() >= a.frames.size();
        for (size_t i = 0; same && i < a.frames.size(); ++i) same = an.result.frames[i].f0 == a.frames[i].f0;
        CHECK (same, "stap-voor-stap analyse (tijdens opnemen) geeft hetzelfde");
    }

    // ---- Nieuwe functies -------------------------------------------------
    {
        auto st = maakStem ({ {-1, 0.2, 0}, {60.0, 0.6, 0.0}, {64.0, 0.6, 0.0}, {-1, 0.6, 0} });
        auto an = pc::analyse (st.data(), (int) st.size(), SR, 256);
        auto nn = pc::segmenteer (an);
        CHECK (nn.size() == 2, "2 noten voor knip/tijd-tests (%zu)", nn.size());
        if (nn.size() == 2)
        {
            const int nf = (int) an.frames.size();
            const double fps = SR / 256.0;

            // knippen en weer samenvoegen
            auto k = nn;
            const int mid = (k[0].startFrame + k[0].endFrame) / 2;
            CHECK (pc::knip (an, k, 0, mid) && k.size() == 3, "knippen maakt 3 noten");
            CHECK (std::abs (k[0].detected - 60.0f) < 0.1f && std::abs (k[1].detected - 60.0f) < 0.1f, "beide helften op C (60)");
            {
                std::vector<float> r; pc::bouwCorrectie (an, k, r);
                auto kaart = pc::bouwTijdKaart (k, nf);
                auto y = pc::render (st.data(), (int) st.size(), an, r, nullptr, &kaart);
                CHECK (std::equal (y.begin(), y.end(), st.begin()), "alleen knippen verandert niets aan het geluid");
            }
            CHECK (pc::voegSamen (an, k, 0, 1) && k.size() == 2 && k[0].startFrame == nn[0].startFrame && k[0].endFrame == nn[0].endFrame,
                   "samenvoegen maakt er weer één noot van");

            // noot 2 (E) 1 halve toon omlaag en 0.15 s later laten beginnen (noot 1 rekt mee? nee: er zit geen gat)
            auto t1 = nn;
            const double dt = 0.15 * fps;
            pc::zetTijd (t1, 1, t1[1].outStart + dt, t1[1].outEnd + dt, nf);
            std::printf ("   noot 2 verschoven: %.3f -> %.3f s\n", nn[1].outStart / fps, t1[1].outStart / fps);
            CHECK (t1[1].outStart > nn[1].outStart + dt * 0.9, "noot 2 schuift later");
            CHECK (std::abs (t1[0].outEnd - t1[1].outStart) < 0.01, "aangesloten noot 1 rekt mee");
            {
                std::vector<float> r; pc::bouwCorrectie (an, t1, r);
                auto kaart = pc::bouwTijdKaart (t1, nf);
                auto y = pc::render (st.data(), (int) st.size(), an, r, nullptr, &kaart);
                auto b = pc::analyse (y.data(), (int) y.size(), SR, 256);
                // vlak vóór de nieuwe start moet het nog C zijn, vlak erna E
                const int voor = (int) (t1[1].outStart - 0.04 * fps), na = (int) (t1[1].outStart + 0.08 * fps);
                const int oudNa = (int) (nn[1].startFrame + 0.05 * fps);
                std::printf ("   pitch rond nieuwe start: %.2f | %.2f   (op oude start+50ms: %.2f)\n", b.midi (voor), b.midi (na), b.midi (oudNa));
                CHECK (std::abs (b.midi (voor) - 60.0f) < 0.3f && std::abs (b.midi (na) - 64.0f) < 0.3f && std::abs (b.midi (oudNa) - 60.0f) < 0.3f,
                       "timing verschoven: E begint 0.15 s later, toonhoogte klopt");
            }

            // oprekken: noot 1 1.5x zo lang (eind verschuift)
            auto t2 = nn;
            const double len0 = t2[0].outEnd - t2[0].outStart;
            pc::zetTijd (t2, 0, t2[0].outStart, t2[0].outStart + len0 * 1.5, nf);
            {
                std::vector<float> r; pc::bouwCorrectie (an, t2, r);
                auto kaart = pc::bouwTijdKaart (t2, nf);
                auto y = pc::render (st.data(), (int) st.size(), an, r, nullptr, &kaart);
                auto b = pc::analyse (y.data(), (int) y.size(), SR, 256);
                int c = 0;
                for (int f = (int) t2[0].outStart; f < nf; ++f)
                {
                    if (b.isVoiced (f) && std::abs (b.midi (f) - 60.0f) < 0.4f) ++c;
                    else if (b.isVoiced (f) && std::abs (b.midi (f) - 64.0f) < 0.4f) break;
                }
                std::printf ("   C klinkt nu %.3f s (was %.3f s)\n", c / fps, len0 / fps);
                CHECK (c / fps > 1.35 * len0 / fps, "oprekken: noot 1 klinkt ~1.5x zo lang op dezelfde toon");
            }

            // overgang: E met 120 ms glijden vanaf C
            auto t3 = nn;
            t3[1].overgang = 120.0f;
            {
                std::vector<float> r, tgt; pc::bouwCorrectie (an, t3, r, nullptr, &tgt);
                const int f = t3[1].startFrame + (int) (0.06 * fps);   // halverwege de glijder
                std::printf ("   halverwege de overgang: doel %.2f\n", tgt[(size_t) f]);
                CHECK (tgt[(size_t) f] > 61.0f && tgt[(size_t) f] < 63.0f, "overgang: halverwege tussen C en E");
                auto y = pc::render (st.data(), (int) st.size(), an, r);
                auto b = pc::analyse (y.data(), (int) y.size(), SR, 256);
                CHECK (std::abs (b.midi (f) - tgt[(size_t) f]) < 0.4f, "glijder is echt te horen (%.2f)", b.midi (f));
            }

            // formant +4 en -4 op noot 1: de klankkleur moet meeschuiven, de toon niet
            for (double fs : { 4.0, -4.0 })
            {
                auto t4 = nn;
                t4[0].formant = (float) fs;
                std::vector<float> r, fo; pc::bouwCorrectie (an, t4, r, &fo);
                auto y = pc::render (st.data(), (int) st.size(), an, r, &fo);
                auto b = pc::analyse (y.data(), (int) y.size(), SR, 256);
                const int f = (t4[0].startFrame + t4[0].endFrame) / 2;
                const double fac = std::pow (2.0, fs / 12.0);
                const int st0 = f * 256 - 4096;
                // fout t.o.v. verschoven omhullende vs t.o.v. originele omhullende
                auto err = [&] (double scale) {
                    std::vector<double> e; const double f0 = pc::midiNaarHz (60);
                    for (int h = 1; h * f0 < 3000; ++h) { double fr = h * f0; std::complex<double> s = 0;
                        for (int i = 0; i < 8192; ++i) { double w = 0.5 - 0.5 * std::cos (2 * M_PI * i / 8191); s += w * (double) y[st0 + i] * std::polar (1.0, -2 * M_PI * fr * i / SR); }
                        e.push_back (20 * std::log10 (std::abs (s) + 1e-12) - 20 * std::log10 (Henv (fr / scale))); }
                    double m = 0; for (double v : e) m += v; m /= e.size(); double r2 = 0; for (double v : e) r2 += std::abs (v - m); return r2 / e.size(); };
                const double eNieuw = err (fac), eOud = err (1.0);
                std::printf ("   formant %+.0f: past bij verschoven klank %.1f dB, bij oude klank %.1f dB; toon %.2f\n", fs, eNieuw, eOud, b.midi (f));
                CHECK (eNieuw < eOud && std::abs (b.midi (f) - 60.0f) < 0.2f, "formant %+.0f verschuift de klank, toon blijft C", fs);
            }
        }
    }

    // meetfouten opruimen: octaaffouten en losse uitschieters
    {
        auto st = maakStem ({ {60.0, 1.0, 0.1} });
        pc::Analyser an (SR, 256);
        an.process (st.data(), (int) st.size(), false);   // nog niet opgeschoond
        auto a2 = an.result;
        const int nf = (int) a2.frames.size();
        int gezet = 0;
        for (int i = 20; i < nf - 20; i += 23)
        {
            if (! a2.isVoiced (i)) continue;
            a2.frames[(size_t) i].f0 *= (gezet % 2 ? 2.0f : 0.5f);              // octaaffout
            if (a2.isVoiced (i + 5)) a2.frames[(size_t) i + 5].f0 *= 1.6f;     // uitschieter (+8 halve tonen)
            ++gezet;
        }
        pc::schoonOp (a2);
        int slecht = 0;
        for (int i = 0; i < nf; ++i)
            if (a2.isVoiced (i) && std::abs (a2.midi (i) - 60.0f) > 1.0f) ++slecht;
        CHECK (gezet > 5 && slecht == 0, "%d nep-fouten opgeruimd, %d uitschieters over", gezet * 2, slecht);
        auto nn = pc::segmenteer (a2);
        CHECK (nn.size() == 1, "na opruimen nog steeds 1 noot (%zu)", nn.size());
    }

    // auto-correctie: melodie in A mineur, een paar noten vals
    {
        auto st = maakStem ({ {57.3, 0.5, 0.15}, {-1, 0.08, 0}, {60.0, 0.3, 0}, {-1, 0.08, 0}, {63.6, 0.3, 0},
                              {-1, 0.08, 0}, {62.0, 0.3, 0}, {-1, 0.08, 0}, {59.0, 0.3, 0}, {-1, 0.08, 0},
                              {56.6, 0.6, 0.15}, {-1, 0.08, 0}, {55.0, 0.3, 0}, {-1, 0.08, 0}, {57.0, 0.6, 0.1}, {-1, 0.2, 0} });
        auto an = pc::analyse (st.data(), (int) st.size(), SR, 256);
        auto nn = pc::segmenteer (an);
        auto ts = pc::herkenToonsoort (nn);
        const char* namen[] = { "C","C#","D","D#","E","F","F#","G","G#","A","A#","B" };
        std::printf ("   %zu noten, herkend: %s %s (zekerheid %.2f)\n", nn.size(), namen[ts.grondtoon], ts.mineur ? "mineur" : "majeur", ts.zekerheid);
        CHECK ((ts.grondtoon == 9 && ts.mineur) || (ts.grondtoon == 0 && ! ts.mineur), "toonsoort A mineur (of C majeur, dezelfde tonen)");
        CHECK (ts.grondtoon == 9 && ts.mineur, "precies A mineur");

        auto vol = nn;
        pc::autoCorrectie (vol, ts.grondtoon, ts.mineur ? 2 : 1, 1.0f);
        bool allesOpSchaal = true;
        for (auto& n : vol)
        {
            const float d = n.target();
            const int pcl = ((((int) std::lround (d)) - 9) % 12 + 12) % 12;
            const bool inAmin = pcl == 0 || pcl == 2 || pcl == 3 || pcl == 5 || pcl == 7 || pcl == 8 || pcl == 10;
            if (std::abs (d - std::round (d)) > 0.01f || ! inAmin) allesOpSchaal = false;
        }
        CHECK (allesOpSchaal, "sterkte 100%%: alle noten precies op een toon uit A mineur");

        auto zacht = nn;
        pc::autoCorrectie (zacht, ts.grondtoon, ts.mineur ? 2 : 1, 0.3f);
        float maxRest = 0.0f;
        for (size_t i = 0; i < zacht.size(); ++i)
            maxRest = std::max (maxRest, std::abs (zacht[i].target() - vol[i].target()));
        CHECK (maxRest > 0.05f && zacht[0].drift < 0.2f, "sterkte 30%%: half gecorrigeerd en vibrato blijft (rest %.2f)", maxRest);

        // opnieuw toepassen stapelt niet
        auto twee = vol;
        pc::autoCorrectie (twee, ts.grondtoon, ts.mineur ? 2 : 1, 1.0f);
        bool gelijk = true;
        for (size_t i = 0; i < twee.size(); ++i) if (twee[i].shift != vol[i].shift) gelijk = false;
        CHECK (gelijk, "twee keer Auto geeft hetzelfde (stapelt niet)");

        // en het klinkt ook zo: render en meet noot 1 (was 57.3 -> 57)
        std::vector<float> r; pc::bouwCorrectie (an, vol, r);
        auto y = pc::render (st.data(), (int) st.size(), an, r);
        auto b = pc::analyse (y.data(), (int) y.size(), SR, 256);
        const int l = vol[0].endFrame - vol[0].startFrame;
        float p = medianPitch (b, vol[0].startFrame + l / 4, vol[0].endFrame - l / 4);
        CHECK (std::abs (p - 57.0f) < 0.15f, "noot 1 klinkt nu op A (%.2f)", p);
    }

    // vibrato apart bewerken, dempen en kwantiseren
    {
        auto st = maakStem ({ {-1, 0.2, 0}, {60.0, 1.2, 0.4}, {-1, 0.3, 0} });
        auto an = pc::analyse (st.data(), (int) st.size(), SR, 256);
        auto nn = pc::segmenteer (an);
        if (nn.size() == 1)
        {
            auto breedte = [&] (float vib)
            {
                auto k = nn; k[0].vibrato = vib;
                std::vector<float> r, tgt; pc::bouwCorrectie (an, k, r, nullptr, &tgt);
                std::vector<float> v;
                const int l = k[0].endFrame - k[0].startFrame;
                for (int f = k[0].startFrame + l / 4; f < k[0].endFrame - l / 4; ++f) if (! std::isnan (tgt[(size_t) f])) v.push_back (tgt[(size_t) f]);
                std::sort (v.begin(), v.end());
                return v[v.size() * 95 / 100] - v[v.size() * 5 / 100];
            };
            const float b1 = breedte (1.0f), b0 = breedte (0.0f), b2 = breedte (2.0f);
            std::printf ("   vibrato-breedte: 0%% %.2f, 100%% %.2f, 200%% %.2f halve tonen\n", b0, b1, b2);
            CHECK (b0 < b1 * 0.35f && b2 > b1 * 1.6f, "vibrato apart: 0%% haalt weg, 200%% verdubbelt");

            auto d = nn; d[0].gedempt = true;
            std::vector<float> r, vol; pc::bouwCorrectie (an, d, r, nullptr, nullptr, &vol);
            auto y = pc::render (st.data(), (int) st.size(), an, r, nullptr, nullptr, &vol);
            const int mid = (d[0].startFrame + d[0].endFrame) / 2 * 256;
            float piek = 0; for (int i = mid - 2000; i < mid + 2000; ++i) piek = std::max (piek, std::abs (y[(size_t) i]));
            CHECK (piek < 1e-4f, "gedempte noot is stil (piek %.5f)", piek);

            auto q = nn;
            const double raster = 0.125 * SR / 256;   // 1/16 bij 120 bpm
            q[0].outStart += 3.3; q[0].outEnd += 3.3;
            pc::kwantiseer (q, { 0 }, raster, (int) an.frames.size());
            const double rest = std::fmod (q[0].outStart, raster);
            CHECK (rest < 1e-6 || raster - rest < 1e-6, "kwantiseren zet het begin op het raster");
        }
        else CHECK (false, "1 noot verwacht voor vibrato-test (%zu)", nn.size());
    }

    // ---- Octaafregressies ----------------------------------------------------
    {
        // 1. 440 Hz met F1 = 900: de tweede harmonische is hier 17 dB sterker dan de
        //    grondtoon. Een klassieke YIN zet deze noot een octaaf te hoog neer.
        auto s = maakToon ({ {69.0, 1.6, 0.0} }, 900, 2600, 3400);
        auto a = pc::analyse (s.data(), (int) s.size(), SR, 256);
        auto n = pc::segmenteer (a);
        CHECK (n.size() == 1, "H2 op F1: 1 noot (%zu)", n.size());
        if (! n.empty())
            CHECK (std::abs (n[0].detected - 69.0f) < 0.3f,
                   "H2 op F1: noot op A4, geen octaaffout (%.2f, moet 69.00)", n[0].detected);
    }

    {
        // 1b. E6 (1318 Hz) met F1 op 2 x f0: viel met maxHz = 1100 buiten het bereik en
        //     werd dan 81 (een octaaf te laag). Dit pint de verhoging naar 1400 Hz.
        auto s = maakToon ({ {88.0, 1.2, 0.0} }, 2636, 4000, 6000);
        auto a = pc::analyse (s.data(), (int) s.size(), SR, 256);
        auto n = pc::segmenteer (a);
        const float p = n.empty() ? -1.0f : n[0].detected;
        CHECK (std::abs (p - 88.0f) < 0.3f, "E6 met F1 op 2 x f0: geen octaaffout (%.2f, moet 88.00)", p);
    }

    {
        // 2. Glijder 220 -> 990 Hz met F1 = 800: geen enkel frame een octaaf ernaast.
        auto s = maakToon ({ {57.0, 2.0, 0.0} }, 800, 2400, 3200, 83.0);
        auto a = pc::analyse (s.data(), (int) s.size(), SR, 256);
        const int nf = (int) a.frames.size();
        int gemeten = 0, octaaf = 0; double som = 0;
        for (int i = nf / 8; i < nf * 7 / 8; ++i)          // randen overslaan
        {
            if (! a.isVoiced (i)) continue;
            const double waar = 57.0 + 26.0 * ((double) i * a.hop / s.size());
            const double fout = a.midi (i) - waar;
            ++gemeten; som += std::abs (fout);
            if (std::abs (std::abs (fout) - 12.0) < 1.0) ++octaaf;
        }
        const double gemiddeld = gemeten ? som / gemeten : 1e9;
        std::printf ("   glijder: %d frames, gemiddelde fout %.2f halve toon\n", gemeten, gemiddeld);
        CHECK (gemeten > 50, "glijder: genoeg frames gemeten (%d)", gemeten);
        CHECK (octaaf == 0, "glijder: geen octaaffouten (%d van %d)", octaaf, gemeten);
        CHECK (gemiddeld < 0.3, "glijder: gemiddeld binnen 0,3 halve toon (%.2f)", gemiddeld);
    }

    {
        // 3. Noot 35 cent te hoog met F1 = 900, Auto op 100%: de noot moet A4 worden en
        //    de audio moet op A4 staan. Met de oude detector werd de NOOT 81.00 (een
        //    octaaf te hoog). De audio kwam in beide gevallen rond A4 uit: de fout zit
        //    dan ook in het doel, dus de ratio heft hem op. De noot-check hierboven
        //    vangt de octaaffout, deze check bewaakt dat de take zelf op A4 landt.
        auto s = maakToon ({ {69.35, 1.6, 0.0} }, 900, 2600, 3400);
        auto a = pc::analyse (s.data(), (int) s.size(), SR, 256);
        auto n = pc::segmenteer (a);
        CHECK (n.size() == 1, "35 cent te hoog: 1 noot (%zu)", n.size());
        if (! n.empty())
        {
            pc::autoCorrectie (n, 0, 0, 1.0f);
            CHECK (std::abs (n[0].target() - 69.0f) < 0.3f, "35 cent te hoog: doel wordt 69 (%.2f)", n[0].target());
            std::vector<float> r;
            pc::bouwCorrectie (a, n, r);
            auto y = pc::render (s.data(), (int) s.size(), a, r);
            const float hz = meetPeriode (y, (int) (0.6 * SR), 8192);
            const float midi = hz > 0 ? pc::hzNaarMidi (hz) : -1.0f;
            CHECK (std::abs (midi - 69.0f) < 0.3f,
                   "35 cent te hoog: audio staat op A4, niet een octaaf hoger (%.2f)", midi);

            // De take zelf: de noot naar 71 slepen (2 halve tonen omhoog) moet de audio
            // ook naar 71 brengen. Met een octaaffout in de analyse werd dit 59,4 -- dat
            // is de transponeerfout die de gebruiker merkte.
            n[0].shift = 71.0f - n[0].detected;
            pc::bouwCorrectie (a, n, r);
            auto y2 = pc::render (s.data(), (int) s.size(), a, r);
            const float hz2 = meetPeriode (y2, (int) (0.6 * SR), 8192);
            const float midi2 = hz2 > 0 ? pc::hzNaarMidi (hz2) : -1.0f;
            CHECK (std::abs (midi2 - 71.0f) < 0.3f,
                   "35 cent te hoog: noot naar 71 slepen geeft audio op 71 (%.2f)", midi2);
        }
    }

    {
        // 4. maxHz = 1400 mag bij lage mannenstemmen geen nieuwe octaaffout geven.
        //    Voor elke toon twee klankkleuren: gewoon, en F1 pal op 2 x f0 (de octaafval).
        int laagFout = 0, laagTotaal = 0;
        for (double m : { 40.0, 42.0, 43.0, 45.0, 47.0, 48.0, 50.0, 52.0, 53.0 })
        {
            const double f0 = pc::midiNaarHz ((float) m);
            for (double ff1 : { 500.0, 2.0 * f0 })
            {
                auto s = maakToon ({ {m, 1.2, 0.03} }, ff1, 1500, 2500);
                auto a = pc::analyse (s.data(), (int) s.size(), SR, 256);
                auto n = pc::segmenteer (a);
                const float p = n.empty() ? -1.0f : n[0].detected;
                ++laagTotaal;
                if (std::abs (p - (float) m) >= 0.4f) ++laagFout;
                CHECK (std::abs (p - (float) m) < 0.4f,
                       "lage mannenstem %.0f Hz (F1 %.0f): geen octaaffout (%.2f)",
                       f0, ff1, p);
            }
        }
        CHECK (laagFout == 0, "lage mannenstemmen: %d van %d fout", laagFout, laagTotaal);
    }

    // live meting
    {
        auto s = maakStem ({ {64.0, 0.2, 0} });
        float conf = 0;
        float f = pc::detectPitchOnce (s.data() + 2000, 2048, SR, 60, 1100, &conf);
        CHECK (std::abs (pc::hzNaarMidi (f) - 64.0f) < 0.1f, "live meting E4 (%.2f, zekerheid %.2f)", f > 0 ? pc::hzNaarMidi (f) : -1, conf);
    }

    // snelheid voor 3 minuten
    {
        std::vector<float> lang; while (lang.size() < 180 * SR) lang.insert (lang.end(), x.begin(), x.end());
        auto t = std::chrono::steady_clock::now();
        auto al = pc::analyse (lang.data(), (int) lang.size(), SR, 256);
        auto nl = pc::segmenteer (al);
        for (auto& n : nl) n.shift = 1.0f;
        std::vector<float> r; pc::bouwCorrectie (al, nl, r);
        const auto t2 = std::chrono::steady_clock::now();
        auto yl = pc::render (lang.data(), (int) lang.size(), al, r);
        const auto t3 = std::chrono::steady_clock::now();
        double s = std::chrono::duration<double> (t3 - t).count();
        std::printf ("3 min vocal: analyse+noten+render in %.2f s (%zu noten), waarvan render (alles verschoven) %.2f s\n", s, nl.size(),
                     std::chrono::duration<double> (t3 - t2).count());
    }

    std::printf ("\n%s (%d fouten)\n", fails ? "MISLUKT" : "ALLES OK", fails);
    return fails ? 1 : 0;
}
