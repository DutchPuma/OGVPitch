// Test-harnas: draait de echte OGVPitchProcessor (zonder FL) en meet de geluidskwaliteit.
// Bouwen: zie tests/bouw_harness.sh
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_dsp/juce_dsp.h>
#include <random>
#include <cstdio>
#include <cmath>
#include <map>
#include <optional>
#include <functional>
#include <vector>
#include <algorithm>
#include <numeric>
#include <limits>
#include <cstdint>
#include <atomic>
#include <memory>

#define private public
#define protected public
#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include "../Source/NoteCanvas.h"
#undef private
#undef protected

static int fouten = 0;
static void check (bool ok, const char* wat, const juce::String& info = {})
{
    std::printf ("  %s: %s %s\n", ok ? "ok  " : "FOUT", wat, info.toRawUTF8());
    if (! ok) ++fouten;
}

// ---------------------------------------------------------------------------
// Synthetische zang: harmonische bron -> drie formanten, vibrato, s-klanken
// ---------------------------------------------------------------------------
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void bandpass (double sr, double f, double bw)
    {
        const double w = 2 * M_PI * f / sr, q = f / bw, al = std::sin (w) / (2 * q), a0 = 1 + al;
        b0 = al / a0; b1 = 0; b2 = -al / a0; a1 = -2 * std::cos (w) / a0; a2 = (1 - al) / a0;
    }
    double p (double x) { const double y = b0 * x + z1; z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y; return y; }
};

struct NootDef { double start, dur, hz; bool vibrato; };
static double bwFac = 1.0;
static double harmGrens = 0.45;   // hoogste boventoon (deel van de sample rate)   // "breed": bredere formanten (gladdere klankkleur), voor de volumetest

static std::vector<float> maakZang (double sr, const std::vector<NootDef>& noten, double totaal, unsigned seed = 1,
                                    double toonFactor = 1.0, double formantFactor = 1.0)
{
    const int n = (int) (totaal * sr);
    std::vector<double> bron ((size_t) n, 0.0);
    std::mt19937 rng (seed);
    std::normal_distribution<double> ruis (0.0, 1.0);
    for (const auto& nd : noten)
    {
        const int s0 = (int) (nd.start * sr), len = (int) (nd.dur * sr);
        double fase = 0.0;
        for (int i = 0; i < len && s0 + i < n; ++i)
        {
            const double t = i / sr;
            double f = nd.hz * toonFactor;
            if (nd.vibrato && t > 0.15) f *= std::pow (2.0, 0.35 / 12.0 * std::sin (2 * M_PI * 5.5 * t));
            fase += 2 * M_PI * f / sr;
            double v = 0.0;
            const int H = (int) (harmGrens * sr / f);
            for (int k = 1; k <= H; ++k) v += std::sin (k * fase) / k;
            const double env = std::min ({ 1.0, t / 0.02, (nd.dur - t) / 0.03 });
            bron[(size_t) (s0 + i)] += 0.35 * v * std::max (0.0, env);
        }
    }
    std::vector<float> uit ((size_t) n, 0.0f);
    Biquad f1, f2, f3, fs;
    f1.bandpass (sr, 750 * formantFactor, 90 * bwFac * formantFactor); f2.bandpass (sr, 1150 * formantFactor, 110 * bwFac * formantFactor);
    f3.bandpass (sr, 2800 * formantFactor, 160 * bwFac * formantFactor);
    fs.bandpass (sr, 6500, 2500);
    for (int i = 0; i < n; ++i)
    {
        const double x = bron[(size_t) i];
        uit[(size_t) i] = (float) (1.6 * f1.p (x) + 1.0 * f2.p (x) + 0.5 * f3.p (x));
    }
    // s-klanken tussen sommige noten
    for (size_t j = 0; j + 1 < noten.size(); ++j)
    {
        const double gs = noten[j].start + noten[j].dur, ge = noten[j + 1].start;
        if (ge - gs < 0.05) continue;
        const int a = (int) ((gs + 0.01) * sr), b = (int) ((ge - 0.01) * sr);
        for (int i = a; i < b && i < n; ++i)
        {
            const double t = (double) (i - a) / (b - a);
            uit[(size_t) i] += (float) (0.12 * fs.p (ruis (rng)) * std::sin (M_PI * t));
        }
    }
    return uit;
}

static void schrijfWav (const juce::File& f, const std::vector<float>& x, double sr, int kanalen = 1,
                        const std::vector<float>* rechts = nullptr)
{
    f.deleteFile();
    std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (f);
    juce::WavAudioFormat wav;
    auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}.withSampleRate (sr)
                                       .withNumChannels (kanalen).withBitsPerSample (24));
    const float* ch[] = { x.data(), rechts ? rechts->data() : x.data() };
    w->writeFromFloatArrays (ch, kanalen, (int) x.size());
}

static std::vector<std::vector<float>> leesWav (const juce::File& f, double& sr)
{
    juce::AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    std::vector<std::vector<float>> uit;
    if (r == nullptr) return uit;
    sr = r->sampleRate;
    juce::AudioBuffer<float> b ((int) r->numChannels, (int) r->lengthInSamples);
    r->read (&b, 0, (int) r->lengthInSamples, 0, true, true);
    for (int c = 0; c < b.getNumChannels(); ++c)
        uit.emplace_back (b.getReadPointer (c), b.getReadPointer (c) + b.getNumSamples());
    return uit;
}

// ---------------------------------------------------------------------------
// Metingen
// ---------------------------------------------------------------------------
static double rms (const float* x, int a, int b)
{
    double s = 0; for (int i = a; i < b; ++i) s += (double) x[i] * x[i];
    return std::sqrt (s / std::max (1, b - a));
}
static double db (double v) { return 20.0 * std::log10 (std::max (1e-12, v)); }

// mediaan-pitch (midi) in [a,b) samples, met de eigen analyse
static double mediaanMidi (const std::vector<float>& x, double sr, int a, int b)
{
    auto an = pc::analyse (x.data() + a, b - a, sr, 256, 60.0f, 1900.0f);
    std::vector<float> m;
    for (int i = 0; i < (int) an.frames.size(); ++i) if (an.isVoiced (i)) m.push_back (an.midi (i));
    if (m.empty()) return -1;
    std::sort (m.begin(), m.end());
    return m[m.size() / 2];
}

// precieze toonhoogte (Hz) rond een verwachte waarde: autocorrelatie + parabool
static double preciezeHz (const std::vector<float>& x, double sr, int a, int b, double verwacht)
{
    const double T = sr / verwacht;
    const int lo = (int) std::floor (T * 0.93), hi = (int) std::ceil (T * 1.07);
    std::vector<double> ac ((size_t) (hi + 2), 0.0);
    for (int lag = lo - 1; lag <= hi + 1; ++lag)
    {
        double xy = 0, xx = 0, yy = 0;
        for (int i = a; i + lag < b; ++i) { const double p = x[(size_t) i], q = x[(size_t) (i + lag)]; xy += p * q; xx += p * p; yy += q * q; }
        ac[(size_t) lag] = xy / std::sqrt (xx * yy + 1e-20);
    }
    int best = lo; for (int lag = lo; lag <= hi; ++lag) if (ac[(size_t) lag] > ac[(size_t) best]) best = lag;
    const double y0 = ac[(size_t) best - 1], y1 = ac[(size_t) best], y2 = ac[(size_t) best + 1];
    const double d = 0.5 * (y0 - y2) / (y0 - 2 * y1 + y2);
    return sr / (best + d);
}

// gemiddeld spectrum (dB) van [a,b)
static std::vector<double> spectrum (const std::vector<float>& x, int a, int b)
{
    constexpr int order = 11, N = 1 << order;
    juce::dsp::FFT fft (order);
    std::vector<double> som ((size_t) N / 2, 0.0);
    std::vector<float> buf ((size_t) N * 2);
    int cnt = 0;
    for (int s = a; s + N <= b; s += N / 4)
    {
        for (int i = 0; i < N; ++i) buf[(size_t) i] = x[(size_t) (s + i)] * (0.5f - 0.5f * std::cos (2.0f * 3.14159265f * i / N));
        std::fill (buf.begin() + N, buf.end(), 0.0f);
        fft.performFrequencyOnlyForwardTransform (buf.data());
        for (int k = 0; k < N / 2; ++k) som[(size_t) k] += (double) buf[(size_t) k] * buf[(size_t) k];
        ++cnt;
    }
    for (auto& v : som) v = 10.0 * std::log10 (v / std::max (1, cnt) + 1e-12);
    return som;
}

// spectrale afstand (dB) tussen twee signalen, 80 Hz - 8 kHz, alleen waar er energie is
static double spectraleAfstand (const std::vector<float>& x, const std::vector<float>& y, double sr, int a, int b)
{
    auto X = spectrum (x, a, b), Y = spectrum (y, a, b);
    const int N = (int) X.size() * 2;
    // klankkleur los van het volume: het gemiddelde niveauverschil telt niet mee
    double piek = -1e9; for (double v : X) piek = std::max (piek, v); for (double v : Y) piek = std::max (piek, v);
    const int k0 = (int) (80.0 * N / sr), k1 = std::min ((int) X.size(), (int) (8000.0 * N / sr));
    std::vector<double> d;
    for (int k = k0; k < k1; ++k)
        d.push_back (std::max (X[(size_t) k], piek - 60.0) - std::max (Y[(size_t) k], piek - 60.0));
    double gem = 0; for (double v : d) gem += v / (double) d.size();
    double s = 0; int c = 0;
    for (double v : d) { s += (v - gem) * (v - gem); ++c; }
    return std::sqrt (s / std::max (1, c));
}

// periodiciteit: genormaliseerde autocorrelatie bij de periode (1 = perfect periodiek)
static double periodiciteit (const std::vector<float>& x, double sr, int a, int b, double hz)
{
    const int T = (int) std::lround (sr / hz), W = 1024;
    double tot = 0; int cnt = 0;
    for (int s = a; s + W + T + 8 < b; s += W / 2)
    {
        double best = 0;
        for (int lag = T - 6; lag <= T + 6; ++lag)
        {
            double xy = 0, xx = 0, yy = 0;
            for (int i = 0; i < W; ++i) { const double p = x[(size_t) (s + i)], q = x[(size_t) (s + i + lag)]; xy += p * q; xx += p * p; yy += q * q; }
            best = std::max (best, xy / std::sqrt (xx * yy + 1e-20));
        }
        tot += best; ++cnt;
    }
    return cnt ? tot / cnt : 0;
}


// Hese stem: toon plus adem (ruis door dezelfde klankkast), en een "s" midden in een noot.
// De ruis hangt niet af van de toonhoogte, dus het ideaal op een andere toon heeft precies dezelfde ruis.
static std::vector<float> maakHees (double sr, double hz, double dur, double adem, bool sInNoot, unsigned seed = 7, bool gepulst = false)
{
    const int n = (int) (dur * sr);
    std::vector<float> uit ((size_t) n, 0.0f);
    std::mt19937 rng (seed); std::normal_distribution<double> nz (0.0, 1.0);
    Biquad f1, f2, f3, g1, g2, g3, fs;
    f1.bandpass (sr, 750, 90); f2.bandpass (sr, 1150, 110); f3.bandpass (sr, 2800, 160);
    g1.bandpass (sr, 750, 90); g2.bandpass (sr, 1150, 110); g3.bandpass (sr, 2800, 160);
    fs.bandpass (sr, 6500, 2500);
    double fase = 0;
    for (int i = 0; i < n; ++i)
    {
        const double t = i / sr;
        fase += 2 * M_PI * hz / sr;
        double v = 0; const int H = (int) (3500.0 / hz);   // hese stem: boventonen tot ~3,5 kHz, daarboven alleen adem
        for (int k = 1; k <= H; ++k) v += std::sin (k * fase) / k;
        const double env = std::min ({ 1.0, t / 0.03, (dur - t) / 0.03 });
        const double r = nz (rng);
        double y = 0.35 * v * env;
        y = 1.6 * f1.p (y) + 1.0 * f2.p (y) + 0.5 * f3.p (y);
        // echte adem wordt door de stembanden in pulsjes geknipt (één per trilling)
        const double puls = gepulst ? std::pow (0.5 + 0.5 * std::cos (fase), 4.0) * 2.8 : 1.0;
        const double ruis = adem * env * r * puls;
        y += 1.6 * g1.p (ruis) + 1.0 * g2.p (ruis) + 0.5 * g3.p (ruis) + 0.6 * adem * env * nz (rng) * puls;   // adem: klankkast + breed sissen
        if (sInNoot && t > dur * 0.45 && t < dur * 0.60)
            y += 0.25 * fs.p (nz (rng)) * std::sin (M_PI * (t - dur * 0.45) / (dur * 0.15));
        uit[(size_t) i] = (float) y;
    }
    return uit;
}

// "Zoem" in ruis: hoe periodiek de omhullende van een ruisband is bij de (nieuwe) toonhoogte.
// Echte adem is niet periodiek (~0). Als PSOLA adem in korrels knipt, gaat hij op de toon
// mee-pulseren (zoemen, "robot-adem"): dan loopt deze maat op.
static double zoem (const std::vector<float>& x, double sr, int a, int b, double hz, double lo, double hi)
{
    Biquad f1, f2; f1.bandpass (sr, 0.5 * (lo + hi), hi - lo); f2.bandpass (sr, 0.5 * (lo + hi), hi - lo);
    std::vector<double> e; e.reserve ((size_t) (b - a));
    const int L = std::max (4, (int) (sr / 2000.0));   // 0,5 ms gladmaken
    std::vector<double> y;
    for (int i = std::max (0, a - 2000); i < b; ++i) { const double v = f2.p (f1.p (x[(size_t) i])); if (i >= a) y.push_back (v * v); }
    double som = 0;
    for (size_t i = 0; i < y.size(); ++i) { som += y[i]; if (i >= (size_t) L) som -= y[i - (size_t) L]; e.push_back (som / L); }
    double gem = 0; for (double v : e) gem += v / (double) e.size();
    for (auto& v : e) v -= gem;
    const double T = sr / hz; double best = 0;
    for (int lag = (int) T - 3; lag <= (int) T + 3; ++lag)
    {
        double xy = 0, xx = 0, yy = 0;
        for (size_t i = 0; i + (size_t) lag < e.size(); ++i) { xy += e[i] * e[i + (size_t) lag]; xx += e[i] * e[i]; yy += e[i + (size_t) lag] * e[i + (size_t) lag]; }
        best = std::max (best, xy / std::sqrt (xx * yy + 1e-30));
    }
    return best;
}

// grootste "klik": tweede afgeleide, t.o.v. de typische waarde in het signaal
static double klikMaat (const std::vector<float>& x, int a, int b)
{
    std::vector<double> d;
    for (int i = std::max (2, a); i < b; ++i) d.push_back (std::abs ((double) x[(size_t) i] - 2 * x[(size_t) i - 1] + x[(size_t) i - 2]));
    if (d.empty()) return 0;
    auto s = d; std::sort (s.begin(), s.end());
    const double p99 = s[(size_t) (s.size() * 0.99)];
    return s.back() / std::max (1e-9, p99);
}

// ---------------------------------------------------------------------------
// Processor besturen
// ---------------------------------------------------------------------------
struct NepPlayhead : juce::AudioPlayHead
{
    bool speelt = false; juce::int64 t = 0; double bpm = 120;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p; p.setIsPlaying (speelt); p.setTimeInSamples (t); p.setBpm (bpm);
        p.setTimeInSeconds ((double) t / 44100.0);
        return p;
    }
};

static bool wachtOp (std::function<bool()> f, int ms = 60000)
{
    const auto eind = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
    while (juce::Time::getMillisecondCounter() < eind)
    {
        if (f()) return true;
        juce::Thread::sleep (10);
    }
    return false;
}

using Zang = OGVPitchProcessor::Zang;
// wacht tot er een nieuwe render is; geeft het mid-kanaal (bij mono = het signaal)
static std::shared_ptr<const std::vector<float>> wachtOpRender (OGVPitchProcessor& p, std::shared_ptr<const std::vector<float>> oud)
{
    std::shared_ptr<const Zang> z;
    const void* oudPtr = oud.get();
    wachtOp ([&] { z = std::atomic_load (&p.rendered); return z != nullptr && (const void*) &z->m != oudPtr && ! p.renderRequested.load(); });
    juce::Thread::sleep (50);
    z = std::atomic_load (&p.rendered);
    return std::shared_ptr<const std::vector<float>> (z, &z->m);
}
static std::shared_ptr<const std::vector<float>> huidigeRender (OGVPitchProcessor& p)
{
    auto z = std::atomic_load (&p.rendered);
    return z ? std::shared_ptr<const std::vector<float>> (z, &z->m) : nullptr;
}

static void blokken (OGVPitchProcessor& p, NepPlayhead& ph, int aantal, int n, std::vector<float>* uit = nullptr,
                     const std::vector<float>* in = nullptr)
{
    juce::AudioBuffer<float> b (2, n);
    juce::MidiBuffer m;
    for (int k = 0; k < aantal; ++k)
    {
        b.clear();
        if (in != nullptr)
            for (int i = 0; i < n; ++i)
            {
                const juce::int64 idx = ph.t + i;
                const float v = (idx >= 0 && idx < (juce::int64) in->size()) ? (*in)[(size_t) idx] : 0.0f;
                b.setSample (0, i, v); b.setSample (1, i, v);
            }
        p.processBlock (b, m);
        if (uit) for (int i = 0; i < n; ++i) uit->push_back (b.getSample (0, i));
        if (ph.speelt) ph.t += n;
    }
}

int main (int argc, char** argv)
{
    if (std::getenv ("OGV_ZONDER_SCHEIDING")) pc::zetToonRuisScheiding (false);   // vergelijken: oude manier
    juce::ScopedJuceInitialiser_GUI gui;
    const double sr = 44100.0;
    const bool alleenZoom = argc > 1 && juce::String (argv[1]) == "zoom";
    const bool breed = argc > 1 && juce::String (argv[1]) == "breed";
    if (breed) { bwFac = 3.0; std::printf ("Stem met brede formanten (volumetest)\n"); }

    std::vector<NootDef> noten {
        { 0.30, 0.60, 220.00, false }, { 1.00, 0.50, 261.63, false }, { 1.62, 0.90, 329.63, true },
        { 2.70, 0.50, 440.00, false }, { 3.35, 0.45, 587.33, false }, { 3.95, 0.40, 880.00, false },
        { 4.50, 0.70, 164.81, true } };
    const double totaal = 5.6;
    auto zang = maakZang (sr, noten, totaal);
    auto tmp = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("ogv_harnas");
    tmp.createDirectory();
    auto wavIn = tmp.getChildFile ("zang.wav");
    schrijfWav (wavIn, zang, sr);

    OGVPitchProcessor p;
    NepPlayhead ph;
    p.setPlayHead (&ph);
    p.setRateAndBufferSizeDetails (sr, 512);
    p.prepareToPlay (sr, 512);

    juce::String fout;
    check (p.laadBestand (wavIn, fout), "bestand laden", fout);
    check (wachtOp ([&] { return p.getStatus() == OGVPitchProcessor::Status::Klaar; }), "analyse klaar");
    int nNoten; { const juce::ScopedLock sl (p.modelLock); nNoten = (int) p.notes.size(); }
    check (nNoten == (int) noten.size(), "aantal noten", juce::String (nNoten) + " (verwacht " + juce::String ((int) noten.size()) + ")");

    std::vector<float> x;   // zoals de processor het heeft (na laden)
    x.assign (p.captureBuf.begin(), p.captureBuf.begin() + p.capturedLength.load());

    if (argc > 2 && juce::String (argv[1]) == "volume")
    {
        OGVPitchProcessor e; NepPlayhead eph; e.setPlayHead (&eph); e.setRateAndBufferSizeDetails (sr, 512); e.prepareToPlay (sr, 512);
        e.laadBestand (juce::File { juce::String (argv[2]) }, fout);
        wachtOp ([&] { return e.getStatus() == OGVPitchProcessor::Status::Klaar && std::atomic_load (&e.rendered) != nullptr; }, 240000);
        std::vector<pc::Note> ns; pc::Analysis an;
        { const juce::ScopedLock sl (e.modelLock); ns = e.notes; an = e.analysis; }
        const int len = e.capturedLength.load();
        std::vector<float> x (e.captureBuf.begin(), e.captureBuf.begin() + len);
        juce::String regel;
        for (float st : { -7.0f, -3.0f, -1.0f, 1.0f, 3.0f, 7.0f })
        {
            { const juce::ScopedLock sl (e.modelLock); for (auto& n : e.notes) { n.shift = st; n.drift = 0; } ++e.modelVersion; }
            auto oud = huidigeRender (e); e.vraagRender(); auto r = wachtOpRender (e, oud);
            // luidheid: energie over alle noten samen (zoals je het hoort), niet per noot gemiddeld
            double ex = 0, ey = 0;
            for (const auto& n : ns) { const int a = n.startFrame * an.hop, b = std::min (len, n.endFrame * an.hop); for (int i = a; i < b; ++i) { ex += (double) x[(size_t) i] * x[(size_t) i]; ey += (double) (*r)[(size_t) i] * (*r)[(size_t) i]; } }
            regel << juce::String (st, 0) << ": " << juce::String (10 * std::log10 (ey / ex), 2) << "  ";
        }
        std::printf ("   volume na verschuiven | %s\n", regel.toRawUTF8());
        return 0;
    }

    if (argc > 2 && juce::String (argv[1]) == "echt")
    {
        // echte zang: analyse, noten, op toon, verschuiven, en wat er met s-klanken/adem gebeurt
        const juce::File bron { juce::String (argv[2]) };
        const juce::String naam = bron.getFileNameWithoutExtension();
        OGVPitchProcessor e; NepPlayhead eph; e.setPlayHead (&eph); e.setRateAndBufferSizeDetails (sr, 512); e.prepareToPlay (sr, 512);
        const auto t0 = juce::Time::getMillisecondCounterHiRes();
        check (e.laadBestand (bron, fout), "laden", fout);
        const bool klaar = wachtOp ([&] { return e.getStatus() == OGVPitchProcessor::Status::Klaar && std::atomic_load (&e.rendered) != nullptr; }, 240000);
        const double sec = (juce::Time::getMillisecondCounterHiRes() - t0) / 1000.0;
        std::vector<pc::Note> ns; pc::Analysis an;
        { const juce::ScopedLock sl (e.modelLock); ns = e.notes; an = e.analysis; }
        check (klaar, "analyse klaar (niet blijven hangen)", juce::String (sec, 1) + " s, status " + juce::String ((int) e.getStatus()));
        const int len = e.capturedLength.load();
        std::vector<float> x (e.captureBuf.begin(), e.captureBuf.begin() + len);
        // noten-statistiek
        int kort = 0, octaaf = 0; double totDur = 0;
        for (size_t i = 0; i < ns.size(); ++i)
        {
            const double d = (ns[i].endFrame - ns[i].startFrame) * an.hop / sr;
            totDur += d; if (d < 0.06) ++kort;
            if (i > 0 && (ns[i].startFrame - ns[i - 1].endFrame) * an.hop / sr < 0.08 && std::abs (ns[i].detected - ns[i - 1].detected) > 9.0f) ++octaaf;
        }
        int stem = 0; for (int i = 0; i < (int) an.frames.size(); ++i) if (an.isVoiced (i)) ++stem;
        std::printf ("   %s: %.0f s audio, %zu noten (%.0f%% van de tijd in noten), %d heel kort (<60 ms), %d sprongen >9 halve tonen tussen aansluitende noten, side %s\n",
                     naam.toRawUTF8(), len / sr, ns.size(), 100.0 * totDur / (len / sr), kort, octaaf, e.heeftSide.load() ? "ja" : "nee");
        if (std::getenv ("OGV_SPRONGEN"))
            for (size_t i = 1; i < ns.size(); ++i)
                if ((ns[i].startFrame - ns[i - 1].endFrame) * an.hop / sr < 0.08 && std::abs (ns[i].detected - ns[i - 1].detected) > 9.0f)
                    std::printf ("   sprong %.2f s: %.1f -> %.1f (%+.1f), noten %.0f ms / %.0f ms\n", ns[i].startFrame * an.hop / sr,
                                 ns[i - 1].detected, ns[i].detected, ns[i].detected - ns[i - 1].detected,
                                 (ns[i - 1].endFrame - ns[i - 1].startFrame) * an.hop / sr * 1000, (ns[i].endFrame - ns[i].startFrame) * an.hop / sr * 1000);
        if (const char* v = std::getenv ("OGV_DUMP"))   // OGV_DUMP="van,tot" in seconden: noten en stem-frames in dat stuk
        {
            const double van = std::atof (v), tot = std::atof (std::strchr (v, ',') ? std::strchr (v, ',') + 1 : v);
            for (const auto& n : ns)
                if (n.endFrame * an.hop / sr > van && n.startFrame * an.hop / sr < tot)
                    std::printf ("   noot %.2f-%.2f s  midi %.2f\n", n.startFrame * an.hop / sr, n.endFrame * an.hop / sr, n.detected);
            std::string s;
            for (int i = (int) (van * sr / an.hop); i < (int) (tot * sr / an.hop) && i < (int) an.frames.size(); ++i)
                s += an.isVoiced (i) ? (an.frames[(size_t) i].confidence > 0.8f ? '#' : '+') : '.';
            std::printf ("   stem: %s\n", s.c_str());
        }

        auto renderMet = [&] (std::function<void (std::vector<pc::Note>&)> f)
        {
            e.bewaarVoorUndo();
            { const juce::ScopedLock sl (e.modelLock); f (e.notes); ++e.modelVersion; }
            auto oud = huidigeRender (e);
            const auto r0 = juce::Time::getMillisecondCounterHiRes();
            e.vraagRender();
            auto r = wachtOpRender (e, oud);
            std::printf ("   render %.1f s\n", (juce::Time::getMillisecondCounterHiRes() - r0) / 1000.0);
            return r;
        };
        // hoe goed landen de noten waar ze moeten? (mediaan in het midden van elke noot, t.o.v. het doel)
        auto meetDoel = [&] (const std::vector<float>& y, const char* wat)
        {
            std::vector<pc::Note> doel; { const juce::ScopedLock sl (e.modelLock); doel = e.notes; }
            auto ay = pc::analyse (y.data(), (int) y.size(), sr, an.hop);
            std::vector<double> afw; int octaafFout = 0;
            for (const auto& n : doel)
            {
                const int a = n.startFrame + (n.endFrame - n.startFrame) / 4, b = n.endFrame - (n.endFrame - n.startFrame) / 4;
                if (b - a < 6) continue;
                std::vector<float> m; for (int i = a; i < b && i < (int) ay.frames.size(); ++i) if (ay.isVoiced (i)) m.push_back (ay.midi (i));
                std::vector<float> mi; for (int i = a; i < b; ++i) if (an.isVoiced (i)) mi.push_back (an.midi (i));
                if (m.size() < 4 || mi.size() < 4) continue;
                std::sort (m.begin(), m.end()); std::sort (mi.begin(), mi.end());
                const double d = (m[m.size() / 2] - mi[mi.size() / 2]) - n.shift;   // gemeten verschuiving min gevraagde
                if (std::abs (d) > 6) { ++octaafFout; continue; }
                afw.push_back (std::abs (d) * 100.0);
            }
            // per frame: waar wijkt het af?
            {
                std::vector<std::pair<double, int>> slecht;
                std::vector<double> fr;
                for (const auto& n : doel)
                {
                    for (int i = n.startFrame + 3; i < n.endFrame - 3 && i < (int) ay.frames.size(); ++i)
                    {
                        if (! ay.isVoiced (i) || ! an.isVoiced (i)) continue;
                        const double d = (ay.midi (i) - an.midi (i)) - n.shift;
                        if (std::abs (d) > 6) continue;
                        fr.push_back (std::abs (d) * 100);
                        if (std::abs (d) > 0.3) slecht.push_back ({ i * an.hop / sr, (int) std::lround (d * 100) });
                    }
                }
                std::sort (fr.begin(), fr.end());
                if (! fr.empty())
                    std::printf ("   per frame: mediaan %.1f, 90%% < %.1f, 99%% < %.1f cent (%zu frames); >30 cent: %zu frames, bv:",
                                 fr[fr.size() / 2], fr[fr.size() * 9 / 10], fr[fr.size() * 99 / 100], fr.size(), slecht.size());
                for (size_t k = 0; k < slecht.size() && k < 400; k += std::max<size_t> (1, slecht.size() / 12))
                    std::printf (" %.2fs:%+d", slecht[k].first, slecht[k].second);
                std::printf ("\n");
                // betrouwbaarheid van die frames
                double cGoed = 0, cSlecht = 0; int nG = 0, nS = 0;
                for (const auto& n : doel)
                    for (int i = n.startFrame + 3; i < n.endFrame - 3 && i < (int) ay.frames.size(); ++i)
                    {
                        if (! ay.isVoiced (i) || ! an.isVoiced (i)) continue;
                        const double d = std::abs ((ay.midi (i) - an.midi (i)) - n.shift);
                        if (d > 6) continue;
                        if (d > 0.3) { cSlecht += an.frames[(size_t) i].confidence; ++nS; } else { cGoed += an.frames[(size_t) i].confidence; ++nG; }
                    }
                std::printf ("   zekerheid analyse: goede frames %.2f, slechte frames %.2f\n", cGoed / std::max (1, nG), cSlecht / std::max (1, nS));
            }
            std::sort (afw.begin(), afw.end());
            if (afw.empty()) return;
            std::printf ("   %-22s noten gemeten %zu: afwijking mediaan %.1f cent, 90%% < %.1f cent, 99%% < %.1f cent, misgemeten %d\n", wat, afw.size(),
                         afw[afw.size() / 2], afw[afw.size() * 9 / 10], afw[std::min (afw.size() - 1, afw.size() * 99 / 100)], octaafFout);
        };
        // s-klanken/adem: hoge band (> 4 kHz) buiten de noten moet hetzelfde blijven
        auto hoogBuiten = [&] (const std::vector<float>& y)
        {
            std::vector<char> inNoot (an.frames.size(), 0);
            for (const auto& n : ns) for (int i = n.startFrame; i < n.endFrame && i < (int) inNoot.size(); ++i) inNoot[(size_t) i] = 1;
            double ex = 0, ey = 0, dxy = 0; float px = 0, py = 0;
            for (int i = 1; i < len; ++i)
            {
                const int f = std::min ((int) inNoot.size() - 1, i / an.hop);
                const float hx = x[(size_t) i] - x[(size_t) i - 1], hy = y[(size_t) i] - y[(size_t) i - 1];   // ruwe hoogdoorlaat
                if (inNoot[(size_t) f]) continue;
                ex += hx * hx; ey += hy * hy; dxy += (hx - hy) * (hx - hy);
                juce::ignoreUnused (px, py);
            }
            return std::make_pair (10 * std::log10 (ey / std::max (1e-20, ex)), 10 * std::log10 (ex / std::max (1e-20, dxy)));
        };
        auto schrijfStuk = [&] (const std::vector<float>& y, const juce::String& achter)
        {
            const int a = (int) (30 * sr), b = std::min (len, (int) (75 * sr));
            std::vector<float> st (y.begin() + a, y.begin() + b);
            schrijfWav (tmp.getChildFile (naam.substring (0, 12) + "_" + achter + ".wav"), st, sr);
        };
        schrijfStuk (x, "origineel");

        auto r1 = renderMet ([] (std::vector<pc::Note>& v) { pc::autoCorrectie (v, 0, 0, 1.0f); });
        meetDoel (*r1, "Op toon (100%):");
        { auto [lvl, snr] = hoogBuiten (*r1); std::printf ("   s-klanken/adem buiten noten: niveau %+.2f dB, gelijk aan origineel tot %.0f dB\n", lvl, snr); }
        std::printf ("   klik-maat t.o.v. origineel: %.2fx\n", klikMaat (*r1, 0, len) / klikMaat (x, 0, len));
        schrijfStuk (*r1, "optoon");

        for (float st : { 0.01f, 3.0f, -5.0f })
        {
            auto r = renderMet ([st] (std::vector<pc::Note>& v) { for (auto& n : v) { n.shift = st; n.drift = 0; } });
            meetDoel (*r, st > 1 ? "Alles +3:" : st > 0 ? "Alles +0.01 (ijkpunt):" : "Alles -5:");
            double dl = 0; int cnt = 0;
            for (const auto& n : ns)
            {
                const int a = n.startFrame * an.hop, b = n.endFrame * an.hop;
                if (b - a < 4000) continue;
                dl += db (rms (r->data(), a, b)) - db (rms (x.data(), a, b)); ++cnt;
            }
            std::printf ("   volume in de noten gemiddeld %+.2f dB\n", dl / std::max (1, cnt));
            schrijfStuk (*r, st > 0 ? "plus3" : "min5");
        }
        return 0;
    }

    if (argc > 1 && juce::String (argv[1]) == "opname")
    {
        // opnemen zoals in FL: stereo, terugspringen (PAT/loop), stoppen, nog eens
        OGVPitchProcessor c; NepPlayhead q; c.setPlayHead (&q); c.setRateAndBufferSizeDetails (sr, 512); c.prepareToPlay (sr, 512);
        wachtOp ([&] { return c.getStatus() == OGVPitchProcessor::Status::KlaarOmOpTeNemen; }, 3000);
        std::printf ("status na start: %d\n", (int) c.getStatus());
        std::vector<float> rr (zang.size()); for (size_t i = 0; i < zang.size(); ++i) rr[i] = 0.6f * zang[i];
        auto speel = [&] (double van, double tot)
        {
            q.speelt = true; q.t = (juce::int64) (van * sr);
            juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m;
            while (q.t < (juce::int64) (tot * sr))
            {
                for (int i = 0; i < 512; ++i)
                {
                    const auto k = (size_t) (q.t + i);
                    b.setSample (0, i, k < zang.size() ? zang[k] : 0.0f);
                    b.setSample (1, i, k < rr.size() ? rr[k] : 0.0f);
                }
                c.processBlock (b, m); q.t += 512;
            }
        };
        speel (0.0, 2.0); speel (0.0, 2.0); speel (0.0, 5.5);   // PAT-lus: twee keer terug naar het begin
        q.speelt = false; blokken (c, q, 40, 512);
        const bool klaar = wachtOp ([&] { return c.getStatus() == OGVPitchProcessor::Status::Klaar; }, 30000);
        int nn; { const juce::ScopedLock sl (c.modelLock); nn = (int) c.notes.size(); }
        check (klaar, "na opnemen: klaar", "status " + juce::String ((int) c.getStatus()) + ", noten " + juce::String (nn));
        auto ex = tmp.getChildFile ("opname_export.wav");
        check (c.schrijfAudio (ex), "exporteren na opnemen");
        // vangnet: blijft hij ooit op "Noten zoeken" staan zonder werk, dan herstelt hij zich
        c.status.store (OGVPitchProcessor::Status::Analyseren);
        check (wachtOp ([&] { return c.getStatus() == OGVPitchProcessor::Status::Klaar; }, 3000), "vastgelopen 'Noten zoeken': herstelt zich");
        c.status.store (OGVPitchProcessor::Status::Analyseren);
        std::atomic_store (&c.rendered, std::shared_ptr<const OGVPitchProcessor::Zang>());
        check (wachtOp ([&] { return c.getStatus() == OGVPitchProcessor::Status::Klaar && std::atomic_load (&c.rendered) != nullptr; }, 5000),
               "vastgelopen zonder audio: rekent opnieuw uit");
        return 0;
    }

    if (argc > 1 && juce::String (argv[1]) == "knoppen")
    {
        {
            // zonder audio: klikken op een uitgeschakelde knop moet uitleg geven
            OGVPitchProcessor leeg; NepPlayhead lph; leeg.setPlayHead (&lph); leeg.setRateAndBufferSizeDetails (sr, 512); leeg.prepareToPlay (sr, 512);
            std::unique_ptr<juce::AudioProcessorEditor> le (leeg.createEditor());
            auto* l = dynamic_cast<OGVPitchEditor*> (le.get());
            le->setSize (1360, 780); le->addToDesktop (0); le->setVisible (true);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
            auto* lp = le->getPeer();
            const auto pos = le->getLocalPoint (&l->audioKnop, l->audioKnop.getLocalBounds().toFloat().getCentre());
            const auto t0 = (juce::int64) juce::Time::getMillisecondCounter();
            lp->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, pos, juce::ModifierKeys::leftButtonModifier, 0.0f, 0.0f, t0);
            lp->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, pos, juce::ModifierKeys(), 0.0f, 0.0f, t0 + 80);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (100);
            check (! l->audioKnop.isEnabled() && l->statusLabel.getText().contains ("Eerst zang"), "zonder audio: Export legt uit wat je moet doen",
                   l->statusLabel.getText());
            check (l->audioKnop.getAlpha() < 0.5f, "zonder audio: Export ziet er uitgeschakeld uit");
            le->removeFromDesktop();
        }

        // echte muisklikken via het venster (zoals op de Mac), op elke knop in de balken
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* e = dynamic_cast<OGVPitchEditor*> (ed.get());
        for (int w : { 1360, 900 })
        {
            ed->setSize (w, 780);
            ed->addToDesktop (0);
            ed->setVisible (true);
            juce::MessageManager::getInstance()->runDispatchLoopUntil (200);
            auto* peer = ed->getPeer();
            std::printf ("\nVenster %d breed (peer %s)\n", w, peer ? "ja" : "nee");
            if (const char* map = std::getenv ("OGV_SCHERMAFDRUK"))
            {
                auto img = ed->createComponentSnapshot (ed->getLocalBounds());
                juce::File f (juce::String (map) + "/ogv_" + juce::String (w) + ".png");
                f.deleteFile(); juce::FileOutputStream fo (f); juce::PNGImageFormat png; png.writeImageToStream (img, fo);
            }
            struct Teller : juce::Button::Listener { std::map<juce::Button*, int> n; void buttonClicked (juce::Button* b) override { ++n[b]; } } tel;
            std::vector<std::pair<juce::Component*, const char*>> lijst {
                { &e->opToon, "Op toon" }, { &e->autoKnop, "Auto" }, { &e->undoKnop, "Ongedaan" }, { &e->redoKnop, "Opnieuw" },
                { &e->passendKnop, "Passend" }, { &e->pitchKnop, "Pitch" }, { &e->tijdKnop, "Tijd" }, { &e->knipKnop, "Knip" },
                { &e->samenKnop, "Samenvoegen" }, { &e->afspeelKnop, "Afspelen" }, { &e->audioKnop, "Export naar playlist" },
                { &e->golf, "golfvorm" }, { &e->snapKeuze, "Snap" }, { &e->schaal, "Schaal" }, { &e->recht, "Rechttrekken" },
                { &e->volume, "Volume" }, { &e->fadeUit, "Fade uit" }, { &e->macroToon, "Macro op toon" }, { &e->macroDrift, "Macro drift" } };
            for (auto& [c, naam] : lijst) if (auto* b = dynamic_cast<juce::Button*> (c)) b->addListener (&tel);
            juce::uint32 tijd = juce::Time::getMillisecondCounter();
            for (auto& [c, naam] : lijst)
            {
                const auto pos = ed->getLocalPoint (c, c->getLocalBounds().toFloat().getCentre());
                auto* geraakt = ed->getComponentAt (pos.toInt());
                const auto flitsVoor = e->golf.flitsTot;
                peer->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, pos, juce::ModifierKeys::leftButtonModifier,
                                        0.0f, 0.0f, (juce::int64) (tijd += 500));
                juce::MessageManager::getInstance()->runDispatchLoopUntil (30);
                peer->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, pos, juce::ModifierKeys(),
                                        0.0f, 0.0f, (juce::int64) (tijd += 80));
                juce::MessageManager::getInstance()->runDispatchLoopUntil (60);
                juce::String info = "geraakt: " + (geraakt ? geraakt->getName() + " [" + juce::String (typeid (*geraakt).name()) + "]" : juce::String ("niets"))
                                    + (c->isEnabled() ? "" : "  (UIT)") + "  zichtbaar=" + juce::String ((int) c->isShowing());
                bool ok = geraakt == c || (geraakt != nullptr && c->isParentOf (geraakt));
                if (auto* b = dynamic_cast<juce::Button*> (c)) { info << "  klikken=" << tel.n[b]; ok = ok && (tel.n[b] > 0 || ! c->isEnabled()); }
                if (c == &e->golf) { ok = ok && e->golf.flitsTot != flitsVoor; info << "  flits=" << (int) (e->golf.flitsTot != flitsVoor); }
                check (ok, naam, info);
                juce::PopupMenu::dismissAllActiveMenus();
                juce::MessageManager::getInstance()->runDispatchLoopUntil (30);
            }
            // spatiebalk in de plugin: gaat naar FL (niet opgevangen), start OGV Pitch niet zelf
            // (FL pakt hem toch; anders lopen er twee dingen tegelijk), en klikt geen knop
            {
                if (p.isAanHetAfspelen()) p.stopAfspelen();
                const auto pos = ed->getLocalPoint (&e->passendKnop, e->passendKnop.getLocalBounds().toFloat().getCentre());
                peer->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, pos, juce::ModifierKeys::leftButtonModifier, 0.0f, 0.0f, (juce::int64) (tijd += 500));
                peer->handleMouseEvent (juce::MouseInputSource::InputSourceType::mouse, pos, juce::ModifierKeys(), 0.0f, 0.0f, (juce::int64) (tijd += 80));
                juce::MessageManager::getInstance()->runDispatchLoopUntil (60);
                const int naKlik = tel.n[&e->passendKnop];
                const bool opgevangen = peer->handleKeyPress (juce::KeyPress (juce::KeyPress::spaceKey));
                juce::MessageManager::getInstance()->runDispatchLoopUntil (60);
                check (! opgevangen && ! p.isAanHetAfspelen() && tel.n[&e->passendKnop] == naKlik,
                       "spatiebalk gaat naar FL (geen dubbel afspelen, geen knopklik)",
                       juce::String ("opgevangen ") + (opgevangen ? "ja" : "nee") + ", speelt zelf " + (p.isAanHetAfspelen() ? "ja" : "nee")
                       + ", extra knopklikken " + juce::String (tel.n[&e->passendKnop] - naKlik));
            }
            for (auto& [c, naam] : lijst) if (auto* b = dynamic_cast<juce::Button*> (c)) b->removeListener (&tel);
            ed->removeFromDesktop();
        }
        ed.reset();
        std::printf ("\n%s (%d fouten)\n", fouten == 0 ? "ALLES OK" : "ER ZIJN FOUTEN", fouten);
        return 0;
    }

    if (argc > 1 && juce::String (argv[1]) == "debug")
    {
        const juce::ScopedLock sl (p.modelLock);
        for (size_t j = 0; j < noten.size(); ++j)
        {
            const auto& nd = noten[j];
            std::vector<float> f;
            const int f0 = (int) ((nd.start + nd.dur * 0.25) * sr / p.analysis.hop), f1 = (int) ((nd.start + nd.dur * 0.75) * sr / p.analysis.hop);
            for (int i = f0; i < f1; ++i) if (p.analysis.isVoiced (i)) f.push_back (p.analysis.frames[(size_t) i].f0);
            std::sort (f.begin(), f.end());
            const auto& n = p.notes[j];
            std::printf ("noot %zu: echt %.2f Hz, analyse mediaan %.3f Hz (%.2f cent), min %.2f max %.2f, noot.detected %.3f midi (%.2f cent)\n", j, nd.hz,
                         f.empty() ? 0.0 : f[f.size() / 2], f.empty() ? 0.0 : 1200 * std::log2 (f[f.size() / 2] / nd.hz),
                         f.empty() ? 0.0 : f.front(), f.empty() ? 0.0 : f.back(),
                         n.detected, (n.detected - (69 + 12 * std::log2 (nd.hz / 440.0))) * 100.0);
        }
        return 0;
    }

    // ---------------------------------------------------------------- 1. onbewerkt = origineel
    if (! alleenZoom)
    {
        std::printf ("\n1. Onbewerkt moet bit-exact het origineel zijn\n");
        p.vraagRender();
        auto r = wachtOpRender (p, nullptr);
        double maxd = 0; for (size_t i = 0; i < x.size(); ++i) maxd = std::max (maxd, (double) std::abs ((*r)[i] - x[i]));
        check (r && maxd == 0.0, "verschil", juce::String (maxd));
    }

    // ---------------------------------------------------------------- 2. alle noten verschuiven
    auto allesVerschuiven = [&] (float st, float formant)
    {
        p.bewaarVoorUndo();
        { const juce::ScopedLock sl (p.modelLock); for (auto& n : p.notes) { n.shift = st; n.formant = formant; n.drift = 0; } }
        auto oud = huidigeRender (p);
        p.vraagRender();
        return wachtOpRender (p, oud);
    };

    if (! alleenZoom)
    {
        std::printf ("\n2. Toonhoogte verschuiven (alle noten): nauwkeurigheid, volume, ruwheid, klikken\n");
        std::printf ("   Vergeleken met dezelfde stem echt op de nieuwe toon gezongen (ideaal).\n");
        std::printf ("   %4s | %-34s | %-34s | %-34s | %s\n", "st", "afwijking (cent) per noot", "volume t.o.v. ideaal (dB)", "spectrale afstand t.o.v. ideaal", "klik");
        for (float st : { -12.0f, -7.0f, -3.0f, -1.0f, 1.0f, 2.0f, 4.0f, 7.0f, 12.0f })
        {
            auto r = allesVerschuiven (st, 0.0f);
            const double fac = std::pow (2.0, st / 12.0);
            auto ideaal = maakZang (sr, noten, totaal, 1, fac, 1.0);
            juce::String cents, dbs, lsds; double ergsteCent = 0, ergsteDb = 0, ergsteLsd = 0, lsdRef = 0;
            for (const auto& nd : noten)
            {
                const int a = (int) ((nd.start + nd.dur * 0.25) * sr), b = (int) ((nd.start + nd.dur * 0.75) * sr);
                const double d = db (rms (r->data(), a, b)) - db (rms (ideaal.data(), a, b));
                const double l = spectraleAfstand (*r, ideaal, sr, a, b);
                dbs << juce::String (d, 1) << " "; lsds << juce::String (l, 1) << " ";
                if (nd.hz < 400) { ergsteDb = std::max (ergsteDb, std::abs (d)); if (! nd.vibrato) ergsteLsd = std::max (ergsteLsd, l); }
                lsdRef = std::max (lsdRef, spectraleAfstand (x, maakZang (sr, noten, totaal, 1, 1.0, 1.0), sr, a, b));
                if (nd.vibrato) { cents << "vib "; continue; }
                const double doel = nd.hz * fac;
                const double c = 1200.0 * std::log2 (preciezeHz (*r, sr, a, b, doel) / doel);
                cents << juce::String (c, 1) << " ";
                ergsteCent = std::max (ergsteCent, std::abs (c));
            }
            // vibrato: diepte en snelheid moeten mee verschuiven (zelfde in cents)
            {
                auto diepte = [&] (const std::vector<float>& v, const NootDef& nd)
                {
                    const int a = (int) ((nd.start + 0.25) * sr), b = (int) ((nd.start + nd.dur - 0.05) * sr);
                    auto an = pc::analyse (v.data() + a, b - a, sr, 128, 60.0f, 1900.0f);
                    std::vector<double> m; for (int i = 0; i < (int) an.frames.size(); ++i) if (an.isVoiced (i)) m.push_back (an.midi (i));
                    double gem = 0; for (double q : m) gem += q / m.size();
                    double var = 0; for (double q : m) var += (q - gem) * (q - gem) / m.size();
                    return std::sqrt (var) * 100.0;   // cent
                };
                for (const auto& nd : noten) if (nd.vibrato)
                {
                    const double di = diepte (ideaal, nd), dr = diepte (*r, nd);
                    check (std::abs (dr - di) < 3.0, ("  vibrato blijft (" + juce::String (nd.hz, 0) + " Hz)").toRawUTF8(),
                           juce::String (dr, 1) + " cent t.o.v. ideaal " + juce::String (di, 1) + " cent");
                }
            }
            const double klik = klikMaat (*r, 0, (int) r->size()) / klikMaat (x, 0, (int) x.size());
            std::printf ("   %+4.0f | %-34s | %-34s | %-34s | %.1fx\n", st, cents.toRawUTF8(), dbs.toRawUTF8(), lsds.toRawUTF8(), klik);
            check (ergsteCent < 5.0, "  toonhoogte klopt (< 5 cent)", juce::String (ergsteCent, 1));
            {
                // volume: een pitch-editor hoort het volume gelijk te laten (zoals het origineel)
                double ergsteOrig = 0;
                for (const auto& nd : noten)
                {
                    const int a = (int) ((nd.start + nd.dur * 0.25) * sr), b = (int) ((nd.start + nd.dur * 0.75) * sr);
                    ergsteOrig = std::max (ergsteOrig, std::abs (db (rms (r->data(), a, b)) - db (rms (x.data(), a, b))));
                }
                check (ergsteOrig < 1.0, "  volume blijft gelijk aan het origineel (< 1 dB)", juce::String (ergsteOrig, 2));
            }
            check (ergsteLsd < 3.5, "  klankkleur zoals ideaal, vaste noten < 400 Hz (afstand < 3.5 dB)", juce::String (ergsteLsd, 1));
            schrijfWav (tmp.getChildFile ("shift_" + juce::String ((int) st) + ".wav"), *r, sr);
            schrijfWav (tmp.getChildFile ("ideaal_" + juce::String ((int) st) + ".wav"), ideaal, sr);
        }
        {
            // ijkpunt: de eigen meting op het origineel
            double c = 0; for (const auto& nd : noten) if (! nd.vibrato)
            {
                const int a = (int) ((nd.start + nd.dur * 0.25) * sr), b = (int) ((nd.start + nd.dur * 0.75) * sr);
                c = std::max (c, std::abs (1200.0 * std::log2 (preciezeHz (x, sr, a, b, nd.hz) / nd.hz)));
            }
            std::printf ("   (ijkpunt: meetfout op het origineel %.2f cent)\n", c);
        }

        std::printf ("\n3. Formant (toon blijft gelijk)\n");
        for (float fo : { -3.0f, 3.0f })
        {
            auto r = allesVerschuiven (0.0f, fo);
            auto ideaal = maakZang (sr, noten, totaal, 1, 1.0, std::pow (2.0, fo / 12.0));
            double ergsteDb = 0, ergsteCent = 0, ergsteLsd = 0, lsdNiets = 0;
            for (const auto& nd : noten)
            {
                const int a = (int) ((nd.start + nd.dur * 0.25) * sr), b = (int) ((nd.start + nd.dur * 0.75) * sr);
                if (nd.hz >= 400) continue;   // hoge noten: te weinig informatie over de klankkleur
                ergsteDb = std::max (ergsteDb, std::abs (db (rms (r->data(), a, b)) - db (rms (x.data(), a, b))));
                ergsteLsd = std::max (ergsteLsd, spectraleAfstand (*r, ideaal, sr, a, b));
                lsdNiets = std::max (lsdNiets, spectraleAfstand (x, ideaal, sr, a, b));
                if (! nd.vibrato) ergsteCent = std::max (ergsteCent, std::abs (1200.0 * std::log2 (preciezeHz (*r, sr, a, b, nd.hz) / nd.hz)));
            }
            {
                juce::String det;
                for (const auto& nd : noten)
                {
                    const int a = (int) ((nd.start + nd.dur * 0.25) * sr), b = (int) ((nd.start + nd.dur * 0.75) * sr);
                    det << juce::String (db (rms (r->data(), a, b)) - db (rms (ideaal.data(), a, b)), 1) << "/"
                        << juce::String (spectraleAfstand (*r, ideaal, sr, a, b), 1) << "/" << juce::String (spectraleAfstand (x, ideaal, sr, a, b), 1) << "  ";
                }
                std::printf ("   formant %+.0f per noot (volume dB / afstand / afstand onbewerkt): %s\n", fo, det.toRawUTF8());
            }
            const juce::String f = "formant " + juce::String (fo, 0) + ": ";
            check (ergsteCent < 5.0, (f + "toon blijft gelijk").toRawUTF8(), juce::String (ergsteCent, 1) + " cent");
            check (ergsteDb < 1.0, (f + "volume blijft gelijk aan het origineel").toRawUTF8(), juce::String (ergsteDb, 2) + " dB");
            check (ergsteLsd < lsdNiets, (f + "klankkleur dichter bij ideaal dan onbewerkt").toRawUTF8(),
                   juce::String (ergsteLsd, 1) + " dB (onbewerkt: " + juce::String (lsdNiets, 1) + " dB)");
            schrijfWav (tmp.getChildFile ("formant_" + juce::String ((int) fo) + ".wav"), *r, sr);
        }

        std::printf ("\n4. Eén noot bewerken: overgangen naar het origineel\n");
        allesVerschuiven (0.0f, 0.0f);
        {
            p.bewaarVoorUndo();
            { const juce::ScopedLock sl (p.modelLock); p.notes[2].shift = 2.0f; }
            auto oud = huidigeRender (p);
            p.vraagRender();
            auto r = wachtOpRender (p, oud);
            const int a = (int) (noten[2].start * sr) - 4000, b = (int) ((noten[2].start + noten[2].dur) * sr) + 4000;
            double buitenMax = 0;
            for (int i = 0; i < (int) x.size(); ++i)
                if (i < a - 2000 || i > b + 2000) buitenMax = std::max (buitenMax, (double) std::abs ((*r)[(size_t) i] - x[(size_t) i]));
            check (buitenMax == 0.0, "rest blijft bit-exact", juce::String (buitenMax));
            const double k = klikMaat (*r, a, b) / klikMaat (x, a, b);
            check (k < 2.0, "geen klikken bij de overgangen", juce::String (k, 2) + "x");
            schrijfWav (tmp.getChildFile ("een_noot.wav"), *r, sr);
        }

        std::printf ("\n4a. Dempen haalt ook de medeklinker vóór de noot weg\n");
        {
            auto an = pc::analyse (x.data(), (int) x.size(), sr);
            auto ns = pc::segmenteer (an);
            int doel = -1; double gs = 0, ge = 0;
            for (size_t j = 0; j + 1 < noten.size(); ++j)
                if (noten[j + 1].start - (noten[j].start + noten[j].dur) > 0.08) { gs = noten[j].start + noten[j].dur; ge = noten[j + 1].start; doel = (int) j + 1; break; }
            int k = -1;
            for (size_t i = 0; doel > 0 && i < ns.size(); ++i)
                if (std::abs (ns[i].startFrame * an.hop / sr - noten[(size_t) doel].start) < 0.08) { k = (int) i; break; }
            if (doel > 0 && k >= 0)
            {
                ns[(size_t) k].gedempt = true;
                std::vector<float> ratio, form, tgt, vol;
                pc::bouwCorrectie (an, ns, ratio, &form, &tgt, &vol);
                auto y = pc::render (x.data(), (int) x.size(), an, ratio, &form, nullptr, &vol);
                const int a = (int) ((ge - (ge - gs) * 0.5) * sr), b = (int) ((ge - 0.01) * sr);
                const double voor = db (rms (y.data(), a, b)) - db (rms (x.data(), a, b));
                const int pa = (int) ((noten[(size_t) doel - 1].start + 0.05) * sr), pb = (int) ((gs - 0.03) * sr);
                const double vorige = db (rms (y.data(), pa, pb)) - db (rms (x.data(), pa, pb));
                check (voor < -40.0, "s-klank vlak voor de gedempte noot is ook weg", juce::String (voor, 1) + " dB");
                check (std::abs (vorige) < 0.1, "de noot ervoor blijft zoals hij was", juce::String (vorige, 2) + " dB");
            }
            else check (false, "testopzet: gat met s-klank gevonden", "");
        }

        std::printf ("\n4b. Volume en fades per noot, macro\n");
        allesVerschuiven (0.0f, 0.0f);
        {
            p.bewaarVoorUndo();
            {
                const juce::ScopedLock sl (p.modelLock);
                p.notes[2].gain = -6.0f; p.notes[2].fadeIn = 200.0f;
                p.notes[3].gain = 4.0f;  p.notes[3].fadeOut = 150.0f;
            }
            auto oud = huidigeRender (p);
            p.vraagRender();
            auto r = wachtOpRender (p, oud);
            auto verschil = [&] (int k, double t0, double t1)   // in seconden vanaf het begin van de noot
            {
                const int a = (int) ((noten[(size_t) k].start + t0) * sr), b = (int) ((noten[(size_t) k].start + t1) * sr);
                return db (rms (r->data(), a, b)) - db (rms (x.data(), a, b));
            };
            const double d2 = verschil (2, noten[2].dur * 0.4, noten[2].dur * 0.75);
            const double d3 = verschil (3, noten[3].dur * 0.25, noten[3].dur * 0.6);
            const double in2 = verschil (2, 0.0, 0.03);
            const double uit3 = verschil (3, noten[3].dur - 0.04, noten[3].dur - 0.01);
            check (std::abs (d2 + 6.0) < 0.3, "noot -6 dB", juce::String (d2, 2) + " dB");
            check (std::abs (d3 - 4.0) < 0.3, "noot +4 dB", juce::String (d3, 2) + " dB");
            check (in2 < -6.0 - 10.0, "fade in: begin van de noot zacht", juce::String (in2, 1) + " dB");
            check (uit3 < 4.0 - 10.0, "fade uit: eind van de noot zacht", juce::String (uit3, 1) + " dB");
            const int a = (int) (noten[2].start * sr) - 4000, b = (int) ((noten[3].start + noten[3].dur) * sr) + 4000;
            double buitenMax = 0;
            for (int i = 0; i < (int) x.size(); ++i)
                if (i < a - 2000 || i > b + 2000) buitenMax = std::max (buitenMax, (double) std::abs ((*r)[(size_t) i] - x[(size_t) i]));
            check (buitenMax == 0.0, "andere noten blijven bit-exact", juce::String (buitenMax));
            const double k = klikMaat (*r, a, b) / klikMaat (x, a, b);
            check (k < 2.0, "geen klikken door volume of fades", juce::String (k, 2) + "x");
            // opslaan en openen houdt het volume vast
            juce::MemoryBlock mb; p.getStateInformation (mb);
            OGVPitchProcessor q; NepPlayhead pq; q.setPlayHead (&pq); q.setRateAndBufferSizeDetails (sr, 512); q.prepareToPlay (sr, 512);
            q.setStateInformation (mb.getData(), (int) mb.getSize());
            wachtOp ([&] { return q.getStatus() == OGVPitchProcessor::Status::Klaar; }, 20000);
            float g2 = 0, f2 = 0, g3 = 0, f3 = 0;
            { const juce::ScopedLock sl (q.modelLock); if (q.notes.size() > 3) { g2 = q.notes[2].gain; f2 = q.notes[2].fadeIn; g3 = q.notes[3].gain; f3 = q.notes[3].fadeOut; } }
            check (g2 == -6.0f && f2 == 200.0f && g3 == 4.0f && f3 == 150.0f, "volume en fades blijven bewaard bij opslaan/openen",
                   juce::String (g2) + " " + juce::String (f2) + " " + juce::String (g3) + " " + juce::String (f3));
            schrijfWav (tmp.getChildFile ("volume_fades.wav"), *r, sr);
            // macro: 100 % op toon = precies op de toon in de schaal, 50 % = halverwege
            {
                std::vector<pc::Note> v; { const juce::ScopedLock sl (p.modelLock); v = p.notes; }
                pc::macroCorrectie (v, 0, 1, 1.0f, 0.3f);
                double erg = 0; for (const auto& n : v) erg = std::max (erg, (double) std::abs (n.target() - pc::naarSchaal (n.detected, 0, 1)));
                check (erg < 1e-4 && v[0].drift == 0.3f, "macro 100 %: precies op toon", juce::String (erg * 100, 3) + " cent");
                pc::macroCorrectie (v, 0, 1, 0.5f, 0.0f);
                erg = 0; for (const auto& n : v) erg = std::max (erg, (double) std::abs (n.shift - 0.5f * (pc::naarSchaal (n.detected, 0, 1) - n.detected)));
                check (erg < 1e-4, "macro 50 %: halverwege (stapelt niet)", juce::String (erg * 100, 3) + " cent");
            }
            p.bewaarVoorUndo();
            { const juce::ScopedLock sl (p.modelLock); for (auto& n : p.notes) n.gain = n.fadeIn = n.fadeOut = 0.0f; }
        }
    }

    // ---------------------------------------------------------------- 13. hese stem: adem en "s" binnen een noot
    if (! alleenZoom)
    {
        std::printf ("\n13. Hese stem en een s binnen de noot: alleen de toon mag verschuiven, de ruis niet\n");
        std::printf ("   %5s | %-9s | %-24s | %-26s | %-26s\n", "st", "scheiding", "afstand tot ideaal (dB)", "zoem in adem (ideaal)", "zoem in s (ideaal)");
        const double hz = 220.0, dur = 1.6;
        for (float st : { -5.0f, -12.0f, 7.0f })
        {
            const double fac = std::pow (2.0, st / 12.0);
            auto org = maakHees (sr, hz, dur, 0.03, true);
            auto ideaal = maakHees (sr, hz * fac, dur, 0.03, true);
            auto an = pc::analyse (org.data(), (int) org.size(), sr);
            auto ns = pc::segmenteer (an);
            for (auto& nt : ns) { nt.shift = st; nt.drift = 0; }
            check (! ns.empty(), "  hese stem: noten gevonden", juce::String ((int) ns.size()));
            std::vector<float> ratio, form, tgt, vol;
            pc::bouwCorrectie (an, ns, ratio, &form, &tgt, &vol);
            const int a = (int) (0.15 * sr), b = (int) (dur * 0.42 * sr);          // stuk zonder s
            const int sa = (int) (dur * 0.48 * sr), sb = (int) (dur * 0.57 * sr);   // midden van de s
            const double tIdeaal = zoem (ideaal, sr, a, b, hz * fac, 4500, 9000);
            const double sIdeaal = zoem (ideaal, sr, sa, sb, hz * fac, 5000, 9000);
            double afst[2], tr[2], sr2[2];
            for (int m = 0; m < 2; ++m)
            {
                pc::zetToonRuisScheiding (m == 1);
                auto y = pc::render (org.data(), (int) org.size(), an, ratio, &form, nullptr, &vol);
                afst[m] = spectraleAfstand (y, ideaal, sr, a, b);
                tr[m] = zoem (y, sr, a, b, hz * fac, 4500, 9000);
                sr2[m] = zoem (y, sr, sa, sb, hz * fac, 5000, 9000);
                if (m == 1) schrijfWav (tmp.getChildFile ("hees_" + juce::String ((int) st) + ".wav"), y, sr);
                else        schrijfWav (tmp.getChildFile ("hees_" + juce::String ((int) st) + "_oud.wav"), y, sr);
                std::printf ("   %+5.0f | %-9s | %-24.2f | %5.2f (%5.2f)%13s | %5.2f (%5.2f)\n", st, m ? "aan" : "uit", afst[m], tr[m], tIdeaal, "", sr2[m], sIdeaal);
            }
            pc::zetToonRuisScheiding (std::getenv ("OGV_ZONDER_SCHEIDING") == nullptr);
            schrijfWav (tmp.getChildFile ("hees_" + juce::String ((int) st) + "_ideaal.wav"), ideaal, sr);
            check (afst[1] <= afst[0] + 0.1, "  scheiding: klankkleur minstens zo dicht bij ideaal", juce::String (afst[1], 2) + " vs " + juce::String (afst[0], 2));
            check (tr[1] < 0.12 && tr[1] < tr[0] * 0.5, "  scheiding: adem blijft adem (zoemt niet mee op de toon)",
                   juce::String (tr[1], 2) + " vs zonder " + juce::String (tr[0], 2) + ", ideaal " + juce::String (tIdeaal, 2));
            check (sr2[1] < sIdeaal + 0.05, "  scheiding: s-klank in de noot blijft een s",
                   juce::String (sr2[1], 2) + " vs zonder " + juce::String (sr2[0], 2) + ", ideaal " + juce::String (sIdeaal, 2));
        }
    }

    if (! alleenZoom)
    {
        std::printf ("\n13b. Adem die op de stem meepulseert (zoals bij echte zang) moet mee met de nieuwe toon\n");
        const double hz = 220.0, dur = 1.6;
        for (float st : { -5.0f, 7.0f })
        {
            const double fac = std::pow (2.0, st / 12.0);
            auto org = maakHees (sr, hz, dur, 0.03, false, 7, true);
            auto an = pc::analyse (org.data(), (int) org.size(), sr);
            auto ns = pc::segmenteer (an);
            for (auto& nt : ns) { nt.shift = st; nt.drift = 0; }
            std::vector<float> ratio, form, tgt, vol;
            pc::bouwCorrectie (an, ns, ratio, &form, &tgt, &vol);
            auto y = pc::render (org.data(), (int) org.size(), an, ratio, &form, nullptr, &vol);
            const int a = (int) (0.15 * sr), b = (int) (dur * 0.85 * sr);
            const double nieuw = zoem (y, sr, a, b, hz * fac, 4500, 9000), oud = zoem (y, sr, a, b, hz, 4500, 9000);
            const double eigen = zoem (org, sr, a, b, hz, 4500, 9000);
            std::printf ("   %+3.0f: pulseert op nieuwe toon %.2f, op oude toon %.2f (origineel op eigen toon %.2f)\n", st, nieuw, oud, eigen);
            check (nieuw > 0.5 * eigen && oud < 0.5 * nieuw, "  adem pulseert op de nieuwe toon, niet op de oude",
                   juce::String (nieuw, 2) + " / " + juce::String (oud, 2));
            schrijfWav (tmp.getChildFile ("gepulst_" + juce::String ((int) st) + ".wav"), y, sr);
        }
    }

    if (! alleenZoom)
    {
        std::printf ("\n13c. Hoofdstem volgen: een kort stuk achtergrondstem een octaaf hoger mag geen losse noot worden\n");
        // hoofdstem 220 Hz, met midden erin 150 ms waarin een tweede stem een octaaf hoger harder is
        std::vector<NootDef> hoofd { { 0.1, 1.6, 220.0, false } };
        auto x1 = maakZang (sr, hoofd, 1.9);
        std::vector<NootDef> achter { { 0.80, 0.15, 440.0, false } };
        auto x2 = maakZang (sr, achter, 1.9, 3);
        for (int i = (int) (0.80 * sr); i < (int) (0.95 * sr); ++i) x1[(size_t) i] = 0.15f * x1[(size_t) i] + 1.2f * x2[(size_t) i];
        auto an = pc::analyse (x1.data(), (int) x1.size(), sr);
        auto ns = pc::segmenteer (an);
        int sprongen = 0; float hoogste = 0;
        for (size_t i = 0; i < ns.size(); ++i)
        {
            hoogste = std::max (hoogste, ns[i].detected);
            if (i > 0 && std::abs (ns[i].detected - ns[i - 1].detected) > 9.0f) ++sprongen;
        }
        if (std::getenv ("OGV_DEBUG13C"))
        {
            for (auto& nt : ns) std::printf ("   noot %.3f-%.3f midi %.2f\n", nt.startFrame * an.hop / sr, nt.endFrame * an.hop / sr, nt.detected);
            for (double t : { 0.6, 0.9, 1.0, 1.2, 1.5 })
            {
                float c = 0; const float f = pc::detectPitchOnce (x1.data() + (int) (t * sr), 4096, sr, 60.0f, 1400.0f, &c);
                std::printf ("   los gemeten %.2f s: %.1f Hz (c %.2f)\n", t, f, c);
            }
            for (int i = (int) (0.7 * sr / an.hop); i < (int) (1.05 * sr / an.hop); i += 2)
                std::printf ("   %.3f: %.1f Hz c%.2f %s\n", i * an.hop / sr, an.frames[(size_t) i].f0, an.frames[(size_t) i].confidence, an.isVoiced (i) ? "" : "(geen)");
        }
        check (sprongen == 0 && hoogste < 60.0f, "geen noot een octaaf boven de hoofdstem",
               juce::String ((int) ns.size()) + " noten, hoogste midi " + juce::String (hoogste, 1));
    }

    if (! alleenZoom)
    {
        std::printf ("\n13d. Gescheiden zangspoor: stem met sterke 3e boventoon + restje bas eronder\n");
        // stem op 252 Hz (B3) met de 3e boventoon het sterkst (F1 rond 750 Hz), en een basrestje
        // op 110 Hz plus wat ruis: zo klinkt een stem die uit een mix is gehaald
        const double dur = 2.0; const int n = (int) (dur * sr);
        std::vector<float> x ((size_t) n);
        std::mt19937 rng (5); std::normal_distribution<double> nz (0.0, 1.0);
        double fs = 0, fb = 0;
        for (int i = 0; i < n; ++i)
        {
            const double t = i / sr, env = std::min ({ 1.0, t / 0.05, (dur - t) / 0.05 });
            fs += 2 * M_PI * 252.0 * (1.0 + 0.004 * std::sin (2 * M_PI * 5.5 * t)) / sr;
            fb += 2 * M_PI * 110.0 / sr;
            double v = 0.30 * std::sin (fs) + 0.25 * std::sin (2 * fs) + 0.70 * std::sin (3 * fs) + 0.20 * std::sin (4 * fs) + 0.12 * std::sin (5 * fs);
            v += 0.25 * std::sin (fb) + 0.04 * nz (rng);
            x[(size_t) i] = (float) (0.3 * env * v);
        }
        auto an = pc::analyse (x.data(), n, sr);
        int stem = 0, goed = 0, tel = 0;
        for (int i = (int) (0.2 * sr / an.hop); i < (int) ((dur - 0.2) * sr / an.hop); ++i)
        {
            ++tel;
            if (an.isVoiced (i)) { ++stem; if (std::abs (an.midi (i) - pc::hzNaarMidi (252.0f)) < 0.5f) ++goed; }
        }
        { std::vector<float> mm; for (int i = (int) (0.2 * sr / an.hop); i < (int) ((dur - 0.2) * sr / an.hop); ++i) if (an.isVoiced (i)) mm.push_back (an.midi (i));
          std::sort (mm.begin(), mm.end()); std::printf ("   mediaan midi %.2f (moet %.2f)\n", mm.empty() ? 0.f : mm[mm.size() / 2], pc::hzNaarMidi (252.0f)); }
        std::printf ("   stem in %d%% van de frames, daarvan %d%% op de goede toon\n", 100 * stem / tel, stem ? 100 * goed / stem : 0);
        check (stem > tel * 8 / 10 && goed > stem * 9 / 10, "stem wordt gevonden, op de goede toon (niet 3x te hoog)",
               juce::String (100 * stem / tel) + "% / " + juce::String (stem ? 100 * goed / stem : 0) + "%");
    }

    // ---------------------------------------------------------------- 5. afspelen en transport
    if (! alleenZoom)
    {
        std::printf ("\n5. Afspelen in FL (ingesleept bestand) en transport\n");
        auto r = huidigeRender (p);
        p.zetAfspeelPositie (1.0);
        ph.speelt = true; ph.t = 0;
        std::vector<float> uit;
        blokken (p, ph, 40, 512, &uit);
        const int start = (int) (1.0 * sr);
        double maxd = 0; for (size_t i = 0; i < uit.size(); ++i) maxd = std::max (maxd, (double) std::abs (uit[i] - (*r)[(size_t) start + i]));
        check (maxd == 0.0, "FL speelt: precies de bewerkte zang vanaf de marker", juce::String (maxd));
        // pauze -> positie terug naar 1.0 s
        ph.speelt = false;
        blokken (p, ph, 12, 512);
        check (std::abs (p.getPlayheadSeconds() - 1.0) < 0.001, "na pauze terug naar de startpositie", juce::String (p.getPlayheadSeconds(), 3));
        // snel weer play: begint weer bij 1.0
        ph.speelt = true;
        uit.clear(); blokken (p, ph, 4, 512, &uit);
        maxd = 0; for (size_t i = 0; i < uit.size(); ++i) maxd = std::max (maxd, (double) std::abs (uit[i] - (*r)[(size_t) start + i]));
        check (maxd == 0.0, "play na pauze begint weer bij de marker", juce::String (maxd));
        // FL-hikje (1 blok niet spelen): loopt gewoon door
        const double voor = p.getPlayheadSeconds();
        ph.speelt = false; blokken (p, ph, 1, 512); ph.speelt = true; blokken (p, ph, 2, 512);
        check (p.getPlayheadSeconds() > voor, "kort FL-hikje: speelt door (geen herstart)", juce::String (voor, 3) + " -> " + juce::String (p.getPlayheadSeconds(), 3));
        ph.speelt = false; blokken (p, ph, 12, 512);

        // bewerken terwijl FL speelt: de nieuwe versie komt binnen midden in een noot
        {
            p.zetAfspeelPositie (1.75);
            ph.speelt = true;
            std::vector<float> o; blokken (p, ph, 10, 512, &o);
            p.bewaarVoorUndo();
            { const juce::ScopedLock sl (p.modelLock); p.notes[2].shift = 2.0f; }
            auto oud = huidigeRender (p); p.vraagRender(); wachtOpRender (p, oud);
            const int wissel = (int) o.size();
            blokken (p, ph, 20, 512, &o);
            ph.speelt = false; blokken (p, ph, 12, 512);
            juce::ignoreUnused (wissel);
            p.bewaarVoorUndo();
            { const juce::ScopedLock sl (p.modelLock); p.notes[2].shift = 0.0f; }
            oud = huidigeRender (p); p.vraagRender(); r = wachtOpRender (p, oud);
        }

        // lus
        blokken (p, ph, 2, 512);   // eventuele overvloei van de vorige bewerking laten aflopen
        p.zetLus (2.0, 2.5);
        p.zetAfspeelPositie (2.0);
        ph.speelt = true; uit.clear(); blokken (p, ph, 120, 512, &uit);   // ~1.4 s
        ph.speelt = false; blokken (p, ph, 12, 512);
        bool lusGoed = true;
        const int L = (int) (0.5 * sr), s0 = (int) (2.0 * sr);
        for (size_t i = 0; i < uit.size(); ++i)
            if (uit[i] != (*r)[(size_t) (s0 + (int) (i % (size_t) L))]) { lusGoed = false; break; }
        check (lusGoed, "lus 2.0-2.5 s herhaalt precies");
        // export van de lus
        auto ex = tmp.getChildFile ("fragment.wav");
        check (p.schrijfAudio (ex), "fragment exporteren");
        double esr = 0; auto e = leesWav (ex, esr);
        check (! e.empty() && (int) e[0].size() == L, "fragment is precies de lus", juce::String (e.empty() ? 0 : (int) e[0].size()) + " samples");
        p.zetLus (0, 0);
    }

    // ---------------------------------------------------------------- 7. stereo, sample rate, opslaan
    if (! alleenZoom && ! breed)
    {
        std::printf ("\n7. Stereo blijft stereo\n");
        // links = zang, rechts = zang * 0.5 (naar links gepand) + een beetje eigen ruis
        std::vector<float> L = zang, R (zang.size());
        std::mt19937 rng (7); std::normal_distribution<float> nz (0.0f, 0.002f);
        for (size_t i = 0; i < zang.size(); ++i) R[i] = 0.5f * zang[i];
        auto wavSt = tmp.getChildFile ("stereo.wav");
        schrijfWav (wavSt, L, sr, 2, &R);
        OGVPitchProcessor q; NepPlayhead qph; q.setPlayHead (&qph); q.setRateAndBufferSizeDetails (sr, 512); q.prepareToPlay (sr, 512);
        check (q.laadBestand (wavSt, fout), "stereo bestand laden", fout);
        wachtOp ([&] { return q.getStatus() == OGVPitchProcessor::Status::Klaar; });
        check (q.heeftSide.load(), "herkend als stereo");
        // onbewerkt: links/rechts terug zoals ze waren
        q.vraagRender(); wachtOpRender (q, nullptr);
        std::vector<float> l, rr; bool st = false;
        q.maakKanalen (0, q.capturedLength.load(), l, rr, st);
        double dl = 0, dr = 0;
        for (size_t i = 0; i < l.size(); ++i) { dl = std::max (dl, (double) std::abs (l[i] - L[i])); dr = std::max (dr, (double) std::abs (rr[i] - R[i])); }
        check (st && dl < 1e-6 && dr < 1e-6, "onbewerkt: links en rechts precies als het origineel", juce::String (dl) + " / " + juce::String (dr));
        // alles 3 halve tonen omhoog: het stereobeeld (rechts = halve links) moet blijven
        q.bewaarVoorUndo();
        { const juce::ScopedLock sl (q.modelLock); for (auto& n : q.notes) n.shift = 3.0f; }
        auto oud = huidigeRender (q); q.vraagRender(); wachtOpRender (q, oud);
        q.maakKanalen (0, q.capturedLength.load(), l, rr, st);
        double fout2 = 0, sig = 0;
        for (const auto& nd : noten)
        {
            const int a = (int) ((nd.start + 0.1) * sr), b = (int) ((nd.start + nd.dur - 0.1) * sr);
            for (int i = a; i < b; ++i) { fout2 += std::pow (rr[(size_t) i] - 0.5 * l[(size_t) i], 2.0); sig += std::pow (0.5 * l[(size_t) i], 2.0); }
        }
        const double beeld = 10 * std::log10 (sig / std::max (1e-20, fout2));
        check (beeld > 30.0, "na verschuiven: stereobeeld blijft (rechts = halve links)", juce::String (beeld, 1) + " dB scheiding");
        auto ex = tmp.getChildFile ("stereo_export.wav");
        check (q.schrijfAudio (ex), "stereo exporteren");
        double esr = 0; auto e = leesWav (ex, esr);
        check (e.size() == 2, "export is stereo", juce::String ((int) e.size()) + " kanalen");

        std::printf ("\n8. Ander sample rate inladen (48 kHz bestand in 44.1 kHz project)\n");
        {
            const double sr48 = 48000.0; const int n48 = (int) (sr48 * 2.0);
            std::vector<float> t ((size_t) n48);
            for (int i = 0; i < n48; ++i)
                t[(size_t) i] = (float) (0.25 * std::sin (2 * M_PI * 1000.0 * i / sr48) + 0.25 * std::sin (2 * M_PI * 15000.0 * i / sr48)
                                         + 0.25 * std::sin (2 * M_PI * 23000.0 * i / sr48));
            auto w48 = tmp.getChildFile ("toon48.wav");
            schrijfWav (w48, t, sr48);
            OGVPitchProcessor s48; NepPlayhead ph48; s48.setPlayHead (&ph48); s48.setRateAndBufferSizeDetails (sr, 512); s48.prepareToPlay (sr, 512);
            s48.laadBestand (w48, fout);
            std::vector<float> y (s48.captureBuf.begin(), s48.captureBuf.begin() + s48.capturedLength.load());
            auto sp = spectrum (y, 4096, (int) y.size() - 4096);
            const int N = (int) sp.size() * 2;
            auto piekBij = [&] (double hz) { const int k = (int) std::lround (hz * N / sr); double m = -300; for (int d = -3; d <= 3; ++d) m = std::max (m, sp[(size_t) (k + d)]); return m; };
            const double p1 = piekBij (1000.0), p15 = piekBij (15000.0), alias = piekBij (sr - 23000.0);
            check (std::abs (p15 - p1) < 0.3, "hoogte blijft (15 kHz even hard als 1 kHz)", juce::String (p15 - p1, 2) + " dB");
            check (alias - p1 < -70.0, "geen aliasing (23 kHz mag niet terugvouwen naar 21.1 kHz)", juce::String (alias - p1, 1) + " dB");
            check (std::abs ((double) y.size() - 2.0 * sr) < 2, "lengte klopt", juce::String ((int) y.size()));
        }

        std::printf ("\n9. Project opslaan en openen (zang boven 0 dBFS)\n");
        {
            std::vector<float> hard = L, hardR = R;
            for (auto& v : hard) v *= 6.0f;
            for (auto& v : hardR) v *= 6.0f;
            float pk = 0; for (float v : hard) pk = std::max (pk, std::abs (v));
            auto wh = tmp.getChildFile ("hard.wav");
            // als float wegschrijven, anders kapt WAV het zelf al af
            {
                wh.deleteFile();
                std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (wh);
                juce::WavAudioFormat wav;
                auto w = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}.withSampleRate (sr).withNumChannels (2).withBitsPerSample (32)
                                                   .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
                const float* ch[] = { hard.data(), hardR.data() };
                w->writeFromFloatArrays (ch, 2, (int) hard.size());
            }
            OGVPitchProcessor a1; NepPlayhead pa; a1.setPlayHead (&pa); a1.setRateAndBufferSizeDetails (sr, 512); a1.prepareToPlay (sr, 512);
            a1.laadBestand (wh, fout);
            wachtOp ([&] { return a1.getStatus() == OGVPitchProcessor::Status::Klaar; });
            juce::MemoryBlock mb; a1.getStateInformation (mb);
            OGVPitchProcessor a2; NepPlayhead pb; a2.setPlayHead (&pb); a2.setRateAndBufferSizeDetails (sr, 512); a2.prepareToPlay (sr, 512);
            a2.setStateInformation (mb.getData(), (int) mb.getSize());
            {
                int vorige = -1; const auto eind = juce::Time::getMillisecondCounter() + 8000;
                while (juce::Time::getMillisecondCounter() < eind)
                {
                    const int st = (int) a2.getStatus();
                    if (st != vorige) { std::printf ("   [%u ms] status %d, renderRequested %d, herstel %d, finish %d, armed %d\n", juce::Time::getMillisecondCounter() % 100000, st,
                                                     (int) a2.renderRequested.load(), (int) a2.herstelNaLaden.load(), (int) a2.finishRequested.load(), (int) a2.armed.load()); vorige = st; }
                    juce::Thread::sleep (2);
                }
            }
            check (wachtOp ([&] { return a2.getStatus() == OGVPitchProcessor::Status::Klaar; }, 20000), "na openen: klaar (niet blijven hangen op Noten zoeken)",
                   "status " + juce::String ((int) a2.getStatus()));
            std::vector<float> l1, r1, l2, r2; bool s1 = false, s2 = false;
            a1.maakKanalen (0, a1.capturedLength.load(), l1, r1, s1);
            a2.maakKanalen (0, a2.capturedLength.load(), l2, r2, s2);
            double mx = 0, pk2 = 0;
            for (size_t i = 0; i < l1.size() && i < l2.size(); ++i) { mx = std::max (mx, (double) std::abs (l1[i] - l2[i])); pk2 = std::max (pk2, (double) std::abs (l2[i])); }
            check (s2 && l1.size() == l2.size(), "na openen nog stereo en even lang");
            check (std::abs (pk2 - pk) < 0.01 && mx < pk * 2e-6, ("niets afgekapt (piek " + juce::String (pk, 2) + ")").toRawUTF8(),
                   "piek na openen " + juce::String (pk2, 3) + ", grootste verschil " + juce::String (mx, 7));
        }

        std::printf ("\n10. Opslaan in het origineel (48 kHz stereo in 44.1 kHz project)\n");
        {
            const double sr48 = 48000.0;
            harmGrens = 0.37;   // tot ~17.7 kHz: wat na 48 -> 44.1 -> 48 kHz hoorbaar overblijft
            auto z48 = maakZang (sr48, noten, totaal, 3);
            harmGrens = 0.45;
            std::vector<float> z48r (z48.size()); for (size_t i = 0; i < z48.size(); ++i) z48r[i] = 0.7f * z48[i];
            auto w = tmp.getChildFile ("origineel48.wav");
            tmp.getChildFile ("origineel48 (origineel).wav").deleteFile();
            schrijfWav (w, z48, sr48, 2, &z48r);
            OGVPitchProcessor o; NepPlayhead po; o.setPlayHead (&po); o.setRateAndBufferSizeDetails (sr, 512); o.prepareToPlay (sr, 512);
            o.laadBestand (w, fout);
            wachtOp ([&] { return o.getStatus() == OGVPitchProcessor::Status::Klaar; });
            o.vraagRender(); wachtOpRender (o, nullptr);
            juce::String m;
            check (o.slaOpInOrigineel (m), "opslaan", m.substring (0, 60));
            double rsr = 0; auto t = leesWav (w, rsr);
            check (rsr == sr48, "sample rate van het origineel", juce::String (rsr));
            check (t.size() == 2, "stereo", juce::String ((int) t.size()) + " kanalen");
            if (t.size() == 2)
            {
                // vergelijken tot ~19 kHz (daarboven zit niets meer na een 44.1 kHz project)
                auto lp = [] (const std::vector<float>& v) { return pc::herbemonster (v.data(), (int) v.size(), 48000.0, 40000.0); };
                const auto ta = lp (t[0]), za = lp (z48);
                double e = 0, sgn = 0;
                const int n = (int) std::min (ta.size(), za.size());
                for (int i = 2000; i < n - 2000; ++i) { e += std::pow (ta[(size_t) i] - za[(size_t) i], 2.0); sgn += std::pow (za[(size_t) i], 2.0); }
                check (10 * std::log10 (sgn / std::max (1e-20, e)) > 80.0, "onbewerkt: gelijk aan het origineel (tot 19 kHz)",
                       juce::String (10 * std::log10 (sgn / std::max (1e-20, e)), 1) + " dB signaal/verschil");
                check (std::abs ((double) t[0].size() - (double) z48.size()) < 3, "lengte klopt", juce::String ((int) t[0].size()) + " vs " + juce::String ((int) z48.size()));
            }
        }

        std::printf ("\n12. Bewerken terwijl het afspeelt (zachte stem, dan valt elke tik op)\n");
        {
            harmGrens = 0.05;   // alleen de laagste boventonen: een tik is dan duidelijk te meten
            auto zacht = maakZang (sr, noten, totaal, 5);
            harmGrens = 0.45;
            auto wz = tmp.getChildFile ("zacht.wav");
            schrijfWav (wz, zacht, sr);
            OGVPitchProcessor q; NepPlayhead qph; q.setPlayHead (&qph); q.setRateAndBufferSizeDetails (sr, 512); q.prepareToPlay (sr, 512);
            q.laadBestand (wz, fout);
            wachtOp ([&] { return q.getStatus() == OGVPitchProcessor::Status::Klaar; });
            q.vraagRender(); wachtOpRender (q, nullptr);
            q.zetAfspeelPositie (1.75);
            qph.speelt = true;
            std::vector<float> o; blokken (q, qph, 10, 512, &o);
            q.bewaarVoorUndo();
            { const juce::ScopedLock sl (q.modelLock); q.notes[2].shift = 2.0f; }
            auto oud = huidigeRender (q); q.vraagRender(); wachtOpRender (q, oud);
            const int wissel = (int) o.size();
            blokken (q, qph, 20, 512, &o);
            const double k = klikMaat (o, wissel - 200, wissel + 1200) / klikMaat (o, 0, wissel - 300);
            check (k < 1.5, "geen tik als de nieuwe versie binnenkomt", juce::String (k, 2) + "x");
        }

        std::printf ("\n11. Opnemen vanaf de playlist: wat niet is opgenomen moet gewoon doorklinken\n");
        {
            OGVPitchProcessor c; NepPlayhead pc_; c.setPlayHead (&pc_); c.setRateAndBufferSizeDetails (sr, 512); c.prepareToPlay (sr, 512);
            c.startOpname();
            pc_.speelt = true; pc_.t = (juce::int64) (2.0 * sr);   // halverwege beginnen
            blokken (c, pc_, (int) (2.0 * sr / 512), 512, nullptr, &zang);
            pc_.speelt = false; blokken (c, pc_, 30, 512, nullptr, &zang);
            check (wachtOp ([&] { return c.getStatus() == OGVPitchProcessor::Status::Klaar; }), "opname geanalyseerd");
            // alles bewerken, dan vanaf het begin afspelen
            c.bewaarVoorUndo();
            { const juce::ScopedLock sl (c.modelLock); for (auto& n : c.notes) n.shift = 2.0f; }
            auto oud = huidigeRender (c); c.vraagRender(); wachtOpRender (c, oud);
            pc_.speelt = true; pc_.t = 0;
            std::vector<float> uit; blokken (c, pc_, (int) (4.0 * sr / 512), 512, &uit, &zang);
            double voorFout = 0; for (int i = 0; i < (int) (1.9 * sr); ++i) voorFout = std::max (voorFout, (double) std::abs (uit[(size_t) i] - zang[(size_t) i]));
            check (voorFout == 0.0, "voor het opgenomen stuk: origineel klinkt door (niet stil)", juce::String (voorFout));
            double naRms = rms (uit.data(), (int) (2.75 * sr), (int) (3.2 * sr));
            check (naRms > 0.01, "in het opgenomen stuk: bewerkte zang", juce::String (naRms, 3));
        }
    }

    // ---------------------------------------------------------------- 6. zoomen met een lus
    {
        std::printf ("\n6. Zoomen terwijl er een stuk gehighlight is en de lus speelt\n");
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        ed->setSize (1360, 780);
        auto* edp = dynamic_cast<OGVPitchEditor*> (ed.get());
        auto& c = edp->canvas;
        c.timerCallback();
        c.zetTijdSelectie ({ 2.0, 2.5 });
        p.zetAfspeelPositie (2.0);
        p.startAfspelen();
        juce::AudioBuffer<float> b (2, 512); juce::MidiBuffer m;
        auto stap = [&] (int k) { for (int i = 0; i < k; ++i) { p.processBlock (b, m); c.timerCallback(); } };
        stap (5);
        c.volgAfspeelkop = true;
        {
            const juce::MouseEvent e0 (juce::Desktop::getInstance().getMainMouseSource(), { 700.0f, 300.0f }, juce::ModifierKeys(),
                                       0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), { 700.0f, 300.0f },
                                       juce::Time::getCurrentTime(), 0, false);
            c.mouseMagnify (e0, 2.5f);
            const double vs = c.viewStart, pps = c.pxPerSec;
            stap (60);
            check (std::abs (c.pxPerSec - pps) < 1e-9 && std::abs (c.viewStart - vs) < 1e-9,
                   "knijpen (eerst, terwijl de lus speelt): zoom blijft staan", "viewStart " + juce::String (vs, 2) + " -> " + juce::String (c.viewStart, 2));
            c.mouseMagnify (e0, 1.0f / 2.5f);
            c.volgAfspeelkop = true;
            stap (5);
        }
        const double ppsVoor = c.pxPerSec;
        const juce::MouseEvent e (juce::Desktop::getInstance().getMainMouseSource(), { 700.0f, 300.0f }, juce::ModifierKeys::commandModifier,
                                  0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, juce::Time::getCurrentTime(), { 700.0f, 300.0f },
                                  juce::Time::getCurrentTime(), 0, false);
        juce::MouseWheelDetails w; w.deltaX = 0; w.deltaY = 0.3f; w.isReversed = false; w.isSmooth = true; w.isInertial = false;
        c.mouseWheelMove (e, w);
        const double vsNaWiel = c.viewStart, ppsNaWiel = c.pxPerSec;
        stap (60);   // lus speelt een paar keer rond
        check (c.pxPerSec > ppsVoor * 1.2 && std::abs (c.viewStart - vsNaWiel) < 1e-9,
               "Cmd+scrollen: zoom blijft staan", "pps " + juce::String (ppsVoor, 0) + " -> " + juce::String (ppsNaWiel, 0)
               + " -> " + juce::String (c.pxPerSec, 0) + ", viewStart " + juce::String (vsNaWiel, 2) + " -> " + juce::String (c.viewStart, 2));
        c.mouseMagnify (e, 1.6f);
        const double vsNaKnijp = c.viewStart, ppsNaKnijp = c.pxPerSec;
        stap (60);
        check (std::abs (c.pxPerSec - ppsNaKnijp) < 1e-9 && std::abs (c.viewStart - vsNaKnijp) < 1e-9,
               "knijpen op trackpad: zoom blijft staan", "viewStart " + juce::String (vsNaKnijp, 2) + " -> " + juce::String (c.viewStart, 2));
        p.stopAfspelen();
        ed.reset();
    }

    std::printf ("\n%s (%d fouten)\nBestanden: %s\n", fouten == 0 ? "ALLES OK" : "ER ZIJN FOUTEN", fouten, tmp.getFullPathName().toRawUTF8());
    return fouten == 0 ? 0 : 1;
}
