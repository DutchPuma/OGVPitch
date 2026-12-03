#include "PitchCore.h"

#include <algorithm>
#include <complex>
#include <limits>
#include <memory>
#include <numeric>

namespace pc
{

// ===========================================================================
// Kleine FFT (radix-2), genoeg voor de pitch-meting
// ===========================================================================
namespace
{
using cpx = std::complex<double>;

// FFT met vooraf berekende tabellen (één per venstergrootte)
struct FFT
{
    int n = 0;
    std::vector<int> rev;
    std::vector<cpx> tw;

    explicit FFT (int size) : n (size), rev ((size_t) size), tw ((size_t) size / 2)
    {
        int bits = 0; while ((1 << bits) < n) ++bits;
        for (int i = 0; i < n; ++i)
        {
            int r = 0;
            for (int b = 0; b < bits; ++b) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
            rev[(size_t) i] = r;
        }
        for (int k = 0; k < n / 2; ++k)
            tw[(size_t) k] = std::polar (1.0, -2.0 * 3.14159265358979323846 * k / n);
    }

    void run (std::vector<cpx>& a, bool inverse) const
    {
        for (int i = 0; i < n; ++i)
            if (i < rev[(size_t) i]) std::swap (a[(size_t) i], a[(size_t) rev[(size_t) i]]);
        for (int len = 2; len <= n; len <<= 1)
        {
            const int half = len / 2, step = n / len;
            for (int i = 0; i < n; i += len)
                for (int k = 0; k < half; ++k)
                {
                    const cpx w = inverse ? std::conj (tw[(size_t) (k * step)]) : tw[(size_t) (k * step)];
                    const cpx u = a[(size_t) (i + k)];
                    const cpx v = a[(size_t) (i + k + half)] * w;
                    a[(size_t) (i + k)] = u + v;
                    a[(size_t) (i + k + half)] = u - v;
                }
        }
        if (inverse)
        {
            const double inv = 1.0 / n;
            for (auto& v : a) v *= inv;
        }
    }
};

int nextPow2 (int v) { int p = 1; while (p < v) p <<= 1; return p; }

// Herbruikbare YIN-meter (houdt zijn buffers vast, dus geen allocaties per frame).
struct Yin
{
    int W = 1024, tauMin = 40, tauMax = 735, N = 4096;
    double sr = 44100.0;
    std::vector<cpx> Z, P;
    std::vector<double> d, cum;
    std::unique_ptr<FFT> fft;

    Yin (double sampleRate, float minHz, float maxHz, int window = 0)
    {
        sr = sampleRate;
        tauMin = std::max (2, (int) std::floor (sr / maxHz));
        tauMax = std::max (tauMin + 2, (int) std::ceil (sr / minHz));
        W = window > 0 ? window : nextPow2 ((int) (sr / minHz * 1.2));
        N = nextPow2 (2 * W + tauMax);
        Z.resize ((size_t) N); P.resize ((size_t) N);
        fft = std::make_unique<FFT> (N);
        d.resize ((size_t) tauMax + 2); cum.resize ((size_t) (W + tauMax + 1));
    }

    int span() const { return W + tauMax + 1; }

    // x moet span() samples bevatten. Geeft f0 (0 = geen toon).
    float measure (const float* x, float& confidence)
    {
        // cumulatieve energie voor E(tau)
        cum[0] = 0.0;
        for (int i = 0; i < W + tauMax; ++i)
            cum[(size_t) i + 1] = cum[(size_t) i] + (double) x[i] * x[i];

        const double e0 = cum[(size_t) W];
        if (e0 < 1e-9) { confidence = 0.0f; return 0.0f; }

        // Twee echte signalen in één complexe FFT: a (eerste W samples) en b (alles)
        std::fill (Z.begin(), Z.end(), cpx());
        for (int i = 0; i < W + tauMax; ++i)
            Z[(size_t) i] = cpx (i < W ? x[i] : 0.0, x[i]);
        fft->run (Z, false);
        for (int k = 0; k < N; ++k)
        {
            const cpx zk = Z[(size_t) k], zn = std::conj (Z[(size_t) ((N - k) % N)]);
            const cpx fa = 0.5 * (zk + zn);
            const cpx fb = cpx (0.0, -0.5) * (zk - zn);
            P[(size_t) k] = std::conj (fa) * fb;
        }
        fft->run (P, true);   // P[tau].real() = som x[j] * x[j+tau]
        const auto& A = P;

        // verschilfunctie + cumulatief genormaliseerd (YIN stap 2 en 3)
        d[0] = 1.0;
        double running = 0.0;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            const double et = cum[(size_t) (tau + W)] - cum[(size_t) tau];
            const double diff = std::max (0.0, e0 + et - 2.0 * A[(size_t) tau].real());
            running += diff;
            d[(size_t) tau] = running > 0.0 ? diff * tau / running : 1.0;
        }

        // eerste dal onder de drempel, anders het diepste dal.
        // De drempel ligt ook dicht bij het diepste dal, zodat een "half" dal
        // (een octaaf te hoog) niet wint van de echte periode.
        double globalMin = 1.0;
        for (int tau = tauMin; tau < tauMax; ++tau) globalMin = std::min (globalMin, d[(size_t) tau]);
        const double threshold = std::min (0.15, globalMin + 0.06);
        int best = -1;
        for (int tau = tauMin; tau < tauMax; ++tau)
        {
            if (d[(size_t) tau] < threshold)
            {
                while (tau + 1 < tauMax && d[(size_t) tau + 1] < d[(size_t) tau]) ++tau;
                best = tau;
                break;
            }
        }
        if (best < 0)
        {
            best = tauMin;
            for (int tau = tauMin; tau < tauMax; ++tau)
                if (d[(size_t) tau] < d[(size_t) best]) best = tau;
        }

        // parabolische interpolatie voor een preciezere waarde
        double tauF = best;
        if (best > tauMin && best < tauMax - 1)
        {
            const double a = d[(size_t) best - 1], b = d[(size_t) best], c = d[(size_t) best + 1];
            const double den = a - 2.0 * b + c;
            if (std::abs (den) > 1e-12) tauF = best + 0.5 * (a - c) / den;
        }

        confidence = (float) std::clamp (1.0 - d[(size_t) best], 0.0, 1.0);
        return tauF > 0.0 ? (float) (sr / tauF) : 0.0f;
    }
};

float median (std::vector<float> v)
{
    if (v.empty()) return 0.0f;
    const size_t m = v.size() / 2;
    std::nth_element (v.begin(), v.begin() + (long) m, v.end());
    return v[m];
}

constexpr float kMinConfidence = 0.72f;
} // namespace

// ===========================================================================
// Analysis-hulpjes
// ===========================================================================
bool Analysis::isVoiced (int i) const
{
    if (i < 0 || i >= (int) frames.size()) return false;
    const auto& f = frames[(size_t) i];
    return f.f0 > 0.0f && f.confidence >= kMinConfidence && f.rms >= gate;
}

float Analysis::midi (int i) const
{
    return isVoiced (i) ? hzNaarMidi (frames[(size_t) i].f0)
                        : std::numeric_limits<float>::quiet_NaN();
}

// ===========================================================================
// 1. Analyse
// ===========================================================================
struct Analyser::Impl
{
    Yin yin;
    std::vector<float> buf;
    Impl (double sr, float minHz, float maxHz) : yin (sr, minHz, maxHz), buf ((size_t) yin.span()) {}
};

Analyser::Analyser (double sampleRate, int hop, float minHz, float maxHz)
    : impl (std::make_unique<Impl> (sampleRate, minHz, maxHz))
{
    result.sampleRate = sampleRate;
    result.hop = hop;
}

Analyser::~Analyser() = default;

int Analyser::process (const float* x, int numSamples, bool isEnd)
{
    auto& yin = impl->yin;
    const int span = yin.span();
    const int hop = result.hop;
    int done = 0;

    for (;;)
    {
        const int i = (int) result.frames.size();
        const int centre = i * hop;
        const int start = centre - yin.W / 2;
        if (isEnd ? centre >= numSamples + hop : start + span > numSamples) break;

        for (int k = 0; k < span; ++k)
        {
            const int s = start + k;
            impl->buf[(size_t) k] = (s >= 0 && s < numSamples) ? x[s] : 0.0f;
        }

        PitchFrame f;
        double e = 0.0;
        for (int k = 0; k < yin.W; ++k) e += (double) impl->buf[(size_t) k] * impl->buf[(size_t) k];
        f.rms = (float) std::sqrt (e / yin.W);
        f.f0 = yin.measure (impl->buf.data(), f.confidence);

        maxRms = std::max (maxRms, f.rms);
        result.frames.push_back (f);
        ++done;
    }

    // stille stukken tellen niet als toon
    result.gate = std::max (0.0015f, maxRms * 0.04f);
    return done;
}

Analysis analyse (const float* x, int numSamples, double sampleRate, int hop, float minHz, float maxHz)
{
    Analyser an (sampleRate, hop, minHz, maxHz);
    if (numSamples > 0) an.process (x, numSamples, true);
    an.result.frames.resize ((size_t) (std::max (0, numSamples) / hop + 1));
    return an.result;
}

float detectPitchOnce (const float* x, int numSamples, double sampleRate,
                       float minHz, float maxHz, float* confidenceOut)
{
    // venster kiezen dat in de buffer past
    const int tauMax = (int) std::ceil (sampleRate / minHz);
    int window = 1;
    while (window * 2 + tauMax + 1 <= numSamples) window *= 2;
    if (window < 256) { if (confidenceOut) *confidenceOut = 0.0f; return 0.0f; }

    Yin yin (sampleRate, minHz, maxHz, window);
    const float* start = x + (numSamples - yin.span());

    double e = 0.0;
    for (int k = 0; k < yin.W; ++k) e += (double) start[k] * start[k];
    if (std::sqrt (e / yin.W) < 0.003) { if (confidenceOut) *confidenceOut = 0.0f; return 0.0f; }

    float conf = 0.0f;
    const float f0 = yin.measure (start, conf);
    if (confidenceOut) *confidenceOut = conf;
    return conf >= kMinConfidence ? f0 : 0.0f;
}


// ===========================================================================
// 2. Noten
// ===========================================================================
double Note::bronVoorUit (double f) const
{
    const double lenUit = outEnd - outStart;
    if (lenUit <= 1e-9) return startFrame;
    return startFrame + (f - outStart) * (endFrame - startFrame) / lenUit;
}

double Note::uitVoorBron (double f) const
{
    const double lenBron = endFrame - startFrame;
    if (lenBron <= 1e-9) return outStart;
    return outStart + (f - startFrame) * (outEnd - outStart) / lenBron;
}

Note maakNoot (const Analysis& a, int s, int e)
{
    Note note;
    note.startFrame = s;
    note.endFrame = e;
    note.outStart = s;
    note.outEnd = e;
    std::vector<float> v;
    for (int k = s; k < e; ++k)
        if (a.isVoiced (k)) v.push_back (a.midi (k));
    note.detected = v.empty() ? std::numeric_limits<float>::quiet_NaN() : median (v);
    return note;
}

std::vector<Note> segmenteer (const Analysis& a)
{
    const int n = (int) a.frames.size();
    std::vector<float> m ((size_t) n, std::numeric_limits<float>::quiet_NaN());

    // licht gladstrijken (mediaan van 5) zodat losse meetfoutjes niet splitsen
    for (int i = 0; i < n; ++i)
    {
        if (! a.isVoiced (i)) continue;
        std::vector<float> w;
        for (int k = i - 2; k <= i + 2; ++k)
            if (a.isVoiced (k)) w.push_back (a.midi (k));
        m[(size_t) i] = median (w);
    }

    const double frameMs = 1000.0 * a.hop / a.sampleRate;
    const int maxGap    = std::max (1, (int) std::round (25.0 / frameMs));  // korte gaatjes overbruggen
    const int splitLen  = std::max (2, (int) std::round (25.0 / frameMs));  // zo lang anders = nieuwe noot
    const int minLen    = std::max (3, (int) std::round (50.0 / frameMs));  // kortere noten weggooien
    const int refLen    = std::max (4, (int) std::round (60.0 / frameMs));  // "recente" pitch
    const float splitSemis = 0.75f;

    std::vector<Note> notes;
    auto sluitNoot = [&] (int s, int e)
    {
        if (e - s < minLen) return;
        int voiced = 0;
        for (int k = s; k < e; ++k)
            if (! std::isnan (m[(size_t) k])) ++voiced;
        if (voiced < minLen) return;
        std::vector<float> v;
        for (int k = s; k < e; ++k)
            if (! std::isnan (m[(size_t) k])) v.push_back (m[(size_t) k]);
        Note note = maakNoot (a, s, e);
        note.detected = median (v);
        notes.push_back (note);
    };

    int start = -1, lastVoiced = -1, deviate = 0, deviateStart = -1;
    for (int i = 0; i < n; ++i)
    {
        const float v = m[(size_t) i];
        if (std::isnan (v))
        {
            if (start >= 0 && i - lastVoiced > maxGap)
            {
                sluitNoot (start, lastVoiced + 1);
                start = -1; deviate = 0;
            }
            continue;
        }

        if (start < 0) { start = i; lastVoiced = i; deviate = 0; continue; }

        // referentie = mediaan van de laatste stukjes van deze noot (vóór een afwijking)
        std::vector<float> ref;
        const int refEnd = deviate > 0 ? deviateStart : i;
        for (int k = std::max (start, refEnd - refLen); k < refEnd; ++k)
            if (! std::isnan (m[(size_t) k])) ref.push_back (m[(size_t) k]);
        const float r = ref.empty() ? v : median (ref);

        if (std::abs (v - r) > splitSemis)
        {
            if (deviate == 0) deviateStart = i;
            if (++deviate >= splitLen)
            {
                sluitNoot (start, deviateStart);
                start = deviateStart;
                deviate = 0;
            }
        }
        else
        {
            deviate = 0;
        }
        lastVoiced = i;
    }
    if (start >= 0) sluitNoot (start, lastVoiced + 1);

    return notes;
}

bool knip (const Analysis& a, std::vector<Note>& notes, int index, int frame)
{
    if (index < 0 || index >= (int) notes.size()) return false;
    const Note orig = notes[(size_t) index];
    const int minLen = 3;
    if (frame < orig.startFrame + minLen || frame > orig.endFrame - minLen) return false;

    Note links = maakNoot (a, orig.startFrame, frame);
    Note rechts = maakNoot (a, frame, orig.endFrame);
    if (std::isnan (links.detected))  links.detected = orig.detected;
    if (std::isnan (rechts.detected)) rechts.detected = orig.detected;

    // zelfde bewerking houden, zodat knippen op zich niets aan het geluid verandert
    for (Note* nt : { &links, &rechts })
    {
        nt->shift = orig.shift;
        nt->drift = orig.drift;
        nt->formant = orig.formant;
    }
    links.overgang = orig.overgang;
    links.outStart = orig.outStart;
    links.outEnd = rechts.outStart = orig.uitVoorBron (frame);
    rechts.outEnd = orig.outEnd;

    notes[(size_t) index] = links;
    notes.insert (notes.begin() + index + 1, rechts);
    return true;
}

bool voegSamen (const Analysis& a, std::vector<Note>& notes, int first, int last)
{
    if (first < 0 || last >= (int) notes.size() || last <= first) return false;
    const Note& f = notes[(size_t) first];
    const Note& l = notes[(size_t) last];

    Note nieuw = maakNoot (a, f.startFrame, l.endFrame);
    if (std::isnan (nieuw.detected)) nieuw.detected = f.detected;
    nieuw.shift = f.target() - nieuw.detected;   // klinkt op de toon van de eerste noot
    nieuw.drift = f.drift;
    nieuw.formant = f.formant;
    nieuw.overgang = f.overgang;
    nieuw.outStart = f.outStart;
    nieuw.outEnd = l.outEnd;

    notes.erase (notes.begin() + first + 1, notes.begin() + last + 1);
    notes[(size_t) first] = nieuw;
    return true;
}

void zetTijd (std::vector<Note>& notes, int index, double s, double e, int numFrames)
{
    if (index < 0 || index >= (int) notes.size()) return;
    Note& n = notes[(size_t) index];
    const double origLen = n.endFrame - n.startFrame;
    const double minLen = std::max (3.0, origLen * 0.25), maxLen = origLen * 4.0;

    // Buren die er direct tegenaan zitten rekken mee; anders is hun rand de grens.
    auto aangesloten = [] (const Note& l, const Note& r)
    { return r.startFrame - l.endFrame <= 1 && std::abs (r.outStart - l.outEnd) < 0.01; };

    double minStart = 0.0, maxEind = numFrames;
    Note* vorige = index > 0 ? &notes[(size_t) index - 1] : nullptr;
    Note* volgende = index + 1 < (int) notes.size() ? &notes[(size_t) index + 1] : nullptr;
    const bool vorigeVast = vorige && aangesloten (*vorige, n);
    const bool volgendeVast = volgende && aangesloten (n, *volgende);

    if (vorige)
        minStart = vorigeVast ? vorige->outStart + std::max (3.0, (vorige->endFrame - vorige->startFrame) * 0.25)
                              : vorige->outEnd;
    if (volgende)
        maxEind = volgendeVast ? volgende->outEnd - std::max (3.0, (volgende->endFrame - volgende->startFrame) * 0.25)
                               : volgende->outStart;

    // lengte begrenzen
    double len = std::clamp (e - s, minLen, maxLen);
    if (std::abs ((e - s) - len) > 1e-9)
    {
        // bij oprekken aan één kant: de andere kant laten staan
        if (std::abs (s - n.outStart) < 1e-9) e = s + len;
        else                                  s = e - len;
    }
    // binnen de grenzen schuiven
    if (s < minStart) { e += minStart - s; s = minStart; }
    if (e > maxEind)  { s -= e - maxEind; e = maxEind; }
    s = std::max (s, minStart);
    if (e - s < minLen) return;   // past niet

    n.outStart = s;
    n.outEnd = e;
    if (vorigeVast)   vorige->outEnd = s;
    if (volgendeVast) volgende->outStart = e;
}

TijdKaart bouwTijdKaart (const std::vector<Note>& notes, int numFrames)
{
    TijdKaart k;
    k.punten.push_back ({ 0.0, 0.0 });
    for (const auto& n : notes)
    {
        for (auto p : { std::make_pair ((double) n.startFrame, n.outStart), std::make_pair ((double) n.endFrame, n.outEnd) })
        {
            const auto& last = k.punten.back();
            if (p.first < last.first || p.second < last.second) continue;   // zou niet mogen
            k.punten.push_back (p);
        }
    }
    if (numFrames > k.punten.back().first && numFrames > k.punten.back().second)
        k.punten.push_back ({ (double) numFrames, (double) numFrames });
    return k;
}

namespace
{
double kaartZoek (const std::vector<std::pair<double, double>>& p, double v, bool vanUit)
{
    auto key = [vanUit] (const std::pair<double, double>& q) { return vanUit ? q.second : q.first; };
    auto val = [vanUit] (const std::pair<double, double>& q) { return vanUit ? q.first : q.second; };
    if (p.empty()) return v;
    if (v <= key (p.front())) return val (p.front()) + (v - key (p.front()));
    if (v >= key (p.back()))  return val (p.back()) + (v - key (p.back()));
    // binair zoeken naar het stuk waar v in valt
    size_t lo = 0, hi = p.size() - 1;
    while (hi - lo > 1)
    {
        const size_t mid = (lo + hi) / 2;
        if (key (p[mid]) <= v) lo = mid; else hi = mid;
    }
    const double k0 = key (p[lo]), k1 = key (p[hi]);
    if (k1 - k0 < 1e-12) return val (p[hi]);
    return val (p[lo]) + (v - k0) * (val (p[hi]) - val (p[lo])) / (k1 - k0);
}
} // namespace

double TijdKaart::bronVoorUit (double u) const { return kaartZoek (punten, u, true); }
double TijdKaart::uitVoorBron (double b) const { return kaartZoek (punten, b, false); }

bool TijdKaart::isRecht() const
{
    for (const auto& p : punten)
        if (std::abs (p.first - p.second) > 0.01) return false;
    return true;
}

// ===========================================================================
// Correctiecurve
// ===========================================================================
void bouwCorrectie (const Analysis& a, const std::vector<Note>& notes,
                    std::vector<float>& ratioOut, std::vector<float>* formantOut,
                    std::vector<float>* targetMidiOut)
{
    const int n = (int) a.frames.size();
    std::vector<float> semis ((size_t) n, 0.0f);   // pitch-verschuiving in halve tonen per frame
    std::vector<float> form ((size_t) n, 0.0f);    // formant-verschuiving in halve tonen per frame

    for (const auto& note : notes)
    {
        for (int i = std::max (0, note.startFrame); i < std::min (n, note.endFrame); ++i)
        {
            const float raw = a.midi (i);
            float s = note.shift;
            if (! std::isnan (raw))
                s -= note.drift * (raw - note.detected);   // wiebelen naar het midden trekken
            semis[(size_t) i] = s;
            form[(size_t) i] = note.formant;
        }
    }

    // zachte overgangen (~30 ms) zodat er geen klikjes of sprongen zijn
    const int half = std::max (1, (int) std::round (0.015 * a.sampleRate / a.hop));
    auto glad = [&] (const std::vector<float>& in)
    {
        std::vector<float> out ((size_t) n, 0.0f);
        for (int i = 0; i < n; ++i)
        {
            double sum = 0.0; int cnt = 0;
            for (int k = i - half; k <= i + half; ++k)
                if (k >= 0 && k < n) { sum += in[(size_t) k]; ++cnt; }
            out[(size_t) i] = (float) (sum / cnt);
        }
        // binnen een noot de volle waarde houden, alleen de randen zacht maken
        for (const auto& note : notes)
            for (int i = std::max (0, note.startFrame + half); i < std::min (n, note.endFrame - half); ++i)
                out[(size_t) i] = in[(size_t) i];
        return out;
    };
    auto smooth = glad (semis);
    auto formSmooth = glad (form);

    // Overgangen: in het begin van een noot glijdt de toon vanaf het eind van de vorige noot.
    const double framesPerMs = a.sampleRate / a.hop / 1000.0;
    const int maxGap = std::max (2, (int) std::round (40.0 * framesPerMs));
    for (size_t k = 1; k < notes.size(); ++k)
    {
        const auto& note = notes[k];
        const auto& prev = notes[k - 1];
        if (note.overgang <= 0.0f || note.startFrame - prev.endFrame > maxGap) continue;

        // laatste klinkende toon van de vorige noot (na bewerking)
        float prevOut = std::numeric_limits<float>::quiet_NaN();
        for (int f = std::min (n, prev.endFrame) - 1; f >= std::max (0, prev.startFrame); --f)
            if (! std::isnan (a.midi (f))) { prevOut = a.midi (f) + smooth[(size_t) f]; break; }
        if (std::isnan (prevOut)) continue;

        const int L = std::max (1, (int) std::round (note.overgang * framesPerMs));
        for (int f = std::max (0, note.startFrame); f < std::min ({ n, note.endFrame, note.startFrame + L }); ++f)
        {
            const float raw = a.midi (f);
            if (std::isnan (raw)) continue;
            float w = (float) (f - note.startFrame + 1) / (float) L;
            w = w * w * (3.0f - 2.0f * w);   // zacht begin en eind
            const float doel = (1.0f - w) * prevOut + w * (raw + smooth[(size_t) f]);
            smooth[(size_t) f] = std::clamp (doel - raw, -36.0f, 36.0f);
        }
    }

    ratioOut.resize ((size_t) n);
    for (int i = 0; i < n; ++i)
        ratioOut[(size_t) i] = std::pow (2.0f, smooth[(size_t) i] / 12.0f);

    if (formantOut)
    {
        formantOut->resize ((size_t) n);
        for (int i = 0; i < n; ++i)
            (*formantOut)[(size_t) i] = std::pow (2.0f, formSmooth[(size_t) i] / 12.0f);
    }

    if (targetMidiOut)
    {
        targetMidiOut->assign ((size_t) n, std::numeric_limits<float>::quiet_NaN());
        for (const auto& note : notes)
            for (int i = std::max (0, note.startFrame); i < std::min (n, note.endFrame); ++i)
                if (! std::isnan (a.midi (i)))
                    (*targetMidiOut)[(size_t) i] = a.midi (i) + smooth[(size_t) i];
    }
}

// ===========================================================================
// 3. Render met TD-PSOLA
// ===========================================================================
namespace
{
struct Mark { int pos; int period; bool voiced; };

// f0 per sample, lineair tussen frames; 0 waar geen toon
float f0At (const Analysis& a, double sample)
{
    const double fpos = sample / a.hop;
    const int i0 = (int) std::floor (fpos);
    const double t = fpos - i0;
    const bool v0 = a.isVoiced (i0), v1 = a.isVoiced (i0 + 1);
    if (v0 && v1) return (float) ((1.0 - t) * a.frames[(size_t) i0].f0 + t * a.frames[(size_t) i0 + 1].f0);
    if (v0 && t < 0.5) return a.frames[(size_t) i0].f0;
    if (v1 && t >= 0.5) return a.frames[(size_t) i0 + 1].f0;
    return 0.0f;
}

float curveAt (const Analysis& a, const std::vector<float>& c, double sample)
{
    if (c.empty()) return 1.0f;
    const double fpos = sample / a.hop;
    const int i0 = std::clamp ((int) std::floor (fpos), 0, (int) c.size() - 1);
    const int i1 = std::min (i0 + 1, (int) c.size() - 1);
    const double t = std::clamp (fpos - i0, 0.0, 1.0);
    return (float) ((1.0 - t) * c[(size_t) i0] + t * c[(size_t) i1]);
}

// Pitch-markers: één per trilling.
std::vector<Mark> zoekMarkers (const float* x, int n, const Analysis& a)
{
    std::vector<Mark> marks;
    const int unvoicedPeriod = std::max (32, (int) std::round (a.sampleRate * 0.005));

    int pos = 0;
    bool prevVoiced = false;
    while (pos < n)
    {
        const float f0 = f0At (a, pos);
        if (f0 > 0.0f)
        {
            const int T = std::max (16, (int) std::round (a.sampleRate / f0));
            // Begin van een toon: uitlijnen op de hoogste piek van de eerste trilling.
            // Daarna precies één periode verder. Niet steeds opnieuw op een piek
            // springen: bij stemmen met veel boventonen kiest dat soms een andere
            // piek, en dan gaan de korrels ongelijk klinken.
            int best;
            if (! prevVoiced)
            {
                const int lo = pos, hi = std::min (n - 1, pos + T);
                best = lo;
                for (int k = lo; k <= hi; ++k)
                    if (x[k] > x[best]) best = k;
            }
            else
            {
                best = marks.back().pos + T;
                if (best >= n) break;
            }
            marks.push_back ({ best, T, true });
            prevVoiced = true;
            pos = best + T;
            continue;
        }
        marks.push_back ({ pos, unvoicedPeriod, false });
        pos += unvoicedPeriod;
        prevVoiced = false;
    }
    return marks;
}
} // namespace

std::vector<float> render (const float* x, int numSamples, const Analysis& a,
                           const std::vector<float>& ratio, const std::vector<float>* formant,
                           const TijdKaart* kaart)
{
    std::vector<float> out (x, x + numSamples);
    if (numSamples <= 0 || ratio.empty()) return out;

    static const std::vector<float> geen;
    const auto& form = formant ? *formant : geen;
    const bool tijd = kaart != nullptr && ! kaart->isRecht();
    const double hop = a.hop;
    auto bron = [&] (double uitSample) { return tijd ? kaart->bronVoorUit (uitSample / hop) * hop : uitSample; };
    auto uit  = [&] (double bronSample) { return tijd ? kaart->uitVoorBron (bronSample / hop) * hop : bronSample; };

    // Welke uitgangs-frames zijn bewerkt?
    const int nf = (int) ratio.size();
    std::vector<char> edited ((size_t) nf, 0);
    bool anything = false;
    for (int i = 0; i < nf; ++i)
    {
        const double b = bron (i * hop);
        const bool e = std::abs (b - i * hop) > 0.5
                    || std::abs (curveAt (a, ratio, b) - 1.0f) > 1e-4f
                    || std::abs (curveAt (a, form, b) - 1.0f) > 1e-4f;
        if (e) { edited[(size_t) i] = 1; anything = true; }
    }
    if (! anything) return out;   // niets aangepast: origineel teruggeven

    const auto marks = zoekMarkers (x, numSamples, a);
    if (marks.size() < 2) return out;

    std::vector<float> psola ((size_t) numSamples, 0.0f);
    std::vector<float> win;

    auto isEdited = [&] (double uitSample)
    {
        const int f = std::clamp ((int) std::lround (uitSample / hop), 0, nf - 1);
        return edited[(size_t) f] != 0;
    };

    double to = uit (marks.front().pos);
    size_t k = 0;
    while (to < numSamples)
    {
        const double ti = bron (to);   // waar in de opname we nu zijn

        // dichtstbijzijnde analyse-marker
        while (k + 1 < marks.size() && std::abs (marks[k + 1].pos - ti) <= std::abs (marks[k].pos - ti)) ++k;
        const Mark& mk = marks[k];
        const int T = mk.period;

        int outCentre;
        double volgende;
        float fa = 1.0f;
        if (! isEdited (to))
        {
            // onbewerkt stuk: korrels precies op hun eigen plek (blijft in fase met het origineel)
            outCentre = (int) std::lround (uit (mk.pos));
            volgende = k + 1 < marks.size() ? std::max (uit (marks[k + 1].pos), to + 1.0) : (double) numSamples;
        }
        else
        {
            const float r = mk.voiced ? std::clamp (curveAt (a, ratio, ti), 0.25f, 4.0f) : 1.0f;
            fa = std::clamp (curveAt (a, form, ti), 0.5f, 2.0f);
            outCentre = (int) std::lround (to);
            volgende = to + (double) T / r;
        }

        if (std::abs (fa - 1.0f) < 1e-4f)
        {
            // Hann-venster van 2 perioden rond de marker, neergezet op outCentre
            const int L = 2 * T;
            if ((int) win.size() != L + 1)
            {
                win.resize ((size_t) L + 1);
                for (int i = 0; i <= L; ++i)
                    win[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * 3.14159265f * (float) i / (float) L);
            }
            for (int i = -T; i <= T; ++i)
            {
                const int src = mk.pos + i, dst = outCentre + i;
                if (src < 0 || src >= numSamples || dst < 0 || dst >= numSamples) continue;
                psola[(size_t) dst] += x[src] * win[(size_t) (i + T)];
            }
        }
        else
        {
            // Formant: de korrel samendrukken (lichter) of uitrekken (donkerder)
            const int halfOut = (int) std::ceil (T / fa);
            const float gain = std::sqrt (fa);
            for (int i = -halfOut; i <= halfOut; ++i)
            {
                const double rel = i * (double) fa;          // positie in de bron-korrel
                if (std::abs (rel) > T) continue;
                const int dst = outCentre + i;
                const double sp = mk.pos + rel;
                const int s0 = (int) std::floor (sp);
                if (dst < 0 || dst >= numSamples || s0 < 0 || s0 + 1 >= numSamples) continue;
                const float frac = (float) (sp - s0);
                const float v = (1.0f - frac) * x[s0] + frac * x[s0 + 1];
                const float w = 0.5f + 0.5f * std::cos (3.14159265f * (float) (rel / T));
                psola[(size_t) dst] += gain * v * w;
            }
        }

        to = volgende;
    }

    // Mengen: origineel waar niets veranderd is, PSOLA waar wel, met zachte overgangen.
    const int fadeFrames = std::max (1, (int) std::round (0.02 * a.sampleRate / a.hop));
    std::vector<float> mix ((size_t) nf, 0.0f);
    for (int i = 0; i < nf; ++i)
    {
        float m = 0.0f;
        for (int d = -fadeFrames; d <= fadeFrames; ++d)
        {
            const int j = i + d;
            if (j >= 0 && j < nf && edited[(size_t) j])
                m = std::max (m, 1.0f - (float) std::abs (d) / (float) (fadeFrames + 1));
        }
        mix[(size_t) i] = m;
    }
    for (int s = 0; s < numSamples; ++s)
    {
        const double fpos = (double) s / a.hop;
        const int i0 = std::min ((int) fpos, nf - 1), i1 = std::min (i0 + 1, nf - 1);
        const float t = (float) (fpos - i0);
        const float m = (1.0f - t) * mix[(size_t) i0] + t * mix[(size_t) i1];
        out[(size_t) s] = (1.0f - m) * x[s] + m * psola[(size_t) s];
    }
    return out;
}

} // namespace pc
