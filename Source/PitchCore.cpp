#include "PitchCore.h"
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <random>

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
    std::vector<double> d, ruw, cum;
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
        d.resize ((size_t) tauMax + 2); ruw.resize ((size_t) tauMax + 2); cum.resize ((size_t) (W + tauMax + 1));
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
            ruw[(size_t) tau] = diff;
            running += diff;
            d[(size_t) tau] = running > 0.0 ? diff * tau / running : 1.0;
        }

        // Kleinste periode die bijna net zo diep is als het diepste dal.
        //
        // Klassiek YIN pakt "de eerste dip onder een vaste drempel". Dat gaat mis bij
        // een stem waarvan de tweede harmonische veel sterker is dan de grondtoon
        // (bijv. een klinker met F1 op 2 x f0): de dip op de halve periode is dan
        // ondiep maar alsnog diep genoeg, en omdat hij eerder komt wint hij. Dan staat
        // een noot een octaaf te hoog en transponeert Auto de take een octaaf.
        //
        // Een echt periodiek signaal is op elk veelvoud van zijn periode periodiek, dus
        // T en 2T zijn allebei diepe dalen; T/2 alleen als de oneven harmonischen zwak
        // zijn. Daarom: neem de kleinste tau die bijna even diep is als het diepste dal
        // (2,5x + 0,004). De halve periode haalt dat niet, 2T wel -- en T komt eerder.
        // De ondergrens van 0,035 is de ruisvloer: bij een zwakke grondtoon met ruis is
        // het verschil tussen de echte periode en 2x die periode kleiner dan dat, en dan
        // is 2x (met meer perioden in het venster) toevallig net dieper. Zonder die
        // ondergrens zou zo'n noot weer een octaaf te laag worden.
        double globalMin = 1.0;
        for (int tau = tauMin; tau < tauMax; ++tau) globalMin = std::min (globalMin, d[(size_t) tau]);
        const double threshold = std::max (globalMin * 2.5 + 0.004, 0.035);

        int best = -1;
        for (int tau = tauMin; tau < tauMax; ++tau)
            if (d[(size_t) tau] <= threshold) { best = tau; break; }
        if (best > 0)
            while (best + 1 < tauMax && d[(size_t) (best + 1)] < d[(size_t) best]) ++best;

        if (best < 0)
        {
            best = tauMin;
            for (int tau = tauMin; tau < tauMax; ++tau)
                if (d[(size_t) tau] < d[(size_t) best]) best = tau;
        }

        // Bij een rommelig signaal (stem uit een mix gehaald, galm) ligt het diepste dal hoger en
        // is de drempel ruim; dan haalt soms ook 1/3 van de periode hem (een sterke 3e boventoon)
        // en springt de meting heen en weer tussen f0 en 3 x f0. Is het dal op 3x deze periode
        // duidelijk dieper (25 %+), dan is dat de echte periode.
        {
            int beter = best;
            for (int k : { 3 })   // 2x niet: T tegen 2T regelt de drempel hierboven al, en 2x gaf octaaf-te-laag
            {
                const int c = best * k;
                if (c + 2 >= tauMax) break;
                int m = c;
                const int zoek = std::max (2, c / 30);
                for (int t = std::max (tauMin, c - zoek); t <= std::min (tauMax - 1, c + zoek); ++t)
                    if (d[(size_t) t] < d[(size_t) m]) m = t;
                if (d[(size_t) best] > 0.15 && d[(size_t) m] < 0.75 * d[(size_t) best] && d[(size_t) m] < d[(size_t) beter]) beter = m;
            }
            best = beter;
        }

        // Preciezere waarde: parabool door de RUWE verschilfunctie (niet de genormaliseerde:
        // die heeft een helling die het dal een beetje verschuift, tot ~5 cent ernaast).
        double tauF = best;
        if (best > tauMin && best < tauMax - 1)
        {
            int m = best;   // het echte dal van de ruwe functie ligt soms een sample verderop
            if (ruw[(size_t) m - 1] < ruw[(size_t) m] && m - 1 > tauMin) --m;
            else if (ruw[(size_t) m + 1] < ruw[(size_t) m] && m + 1 < tauMax - 1) ++m;
            const double a = ruw[(size_t) m - 1], b = ruw[(size_t) m], c = ruw[(size_t) m + 1];
            const double den = a - 2.0 * b + c;
            tauF = m;
            if (den > 1e-12) tauF = m + std::clamp (0.5 * (a - c) / den, -1.0, 1.0);
        }

        confidence = (float) std::clamp (1.0 - d[(size_t) best], 0.0, 1.0);
        laatsteBest = best;
        return tauF > 0.0 ? (float) (sr / tauF) : 0.0f;
    }

    int laatsteBest = 0;

    // Tweede mening via de boventonen (subharmonische som): welke grondtoon verklaart de pieken
    // in het spectrum het best? Daarna het dichtstbijzijnde dal in de YIN-functie van de laatste
    // measure() op die periode. Robuust waar YIN twijfelt doordat er iets anders doorheen klinkt
    // (restjes beat in een gescheiden zangspoor): die stoorbron verklaart de boventonen van de
    // stem niet. Geeft f0 (0 = niets) en de zekerheid volgens YIN op die periode.
    float boventoonMening (const float* x, float& confidence)
    {
        confidence = 0.0f;
        const int L = W + tauMax;   // ~40 ms
        constexpr int NF = 4096;
        if (spec.size() != (size_t) NF) { spec.resize ((size_t) NF); specFft = std::make_unique<FFT> (NF); }
        std::fill (spec.begin(), spec.end(), cpx());
        for (int i = 0; i < L && i < NF; ++i)
            spec[(size_t) i] = cpx (x[i] * (0.5 - 0.5 * std::cos (2.0 * M_PI * (i + 0.5) / L)), 0.0);
        specFft->run (spec, false);
        const double bin = sr / NF;
        std::vector<double> mag ((size_t) NF / 2);
        double piek = 0;
        for (int k = 0; k < NF / 2; ++k) { mag[(size_t) k] = std::abs (spec[(size_t) k]); piek = std::max (piek, mag[(size_t) k]); }
        if (piek <= 0) return 0.0f;
        for (auto& m : mag) m = std::max (0.0, std::log10 (m / piek * 1000.0 + 1e-12));   // 60 dB bereik, log
        const double fMin = sr / tauMax, fMax = std::min (sr / tauMin, 1100.0);
        double bestS = -1, bestF = 0;
        const double stap = std::pow (2.0, 1.0 / 36.0);   // 1/3 halve toon; het YIN-dal maakt het daarna precies
        for (double f = fMin; f <= fMax; f *= stap)
        {
            double som = 0, w = 1.0;
            for (int h = 1; h <= 10 && h * f < 5000.0; ++h, w *= 0.84)
            {
                const int c = (int) std::lround (h * f / bin);
                const int z = std::max (1, (int) std::lround (h * f * 0.015 / bin));
                double m = 0; for (int k = std::max (1, c - z); k <= std::min (NF / 2 - 1, c + z); ++k) m = std::max (m, mag[(size_t) k]);
                som += w * m;
            }
            if (som > bestS) { bestS = som; bestF = f; }
        }
        if (bestF <= 0) return 0.0f;
        // dal in de YIN-functie rond die periode
        const double t = sr / bestF;
        int m = (int) std::lround (t);
        const int z = std::max (2, (int) (t * 0.04));
        for (int k = std::max (tauMin, (int) t - z); k <= std::min (tauMax - 1, (int) t + z); ++k)
            if (d[(size_t) k] < d[(size_t) m]) m = k;
        if (m <= tauMin || m >= tauMax - 1) return 0.0f;
        const double a = ruw[(size_t) m - 1], b = ruw[(size_t) m], c = ruw[(size_t) m + 1];
        const double den = a - 2.0 * b + c;
        double tauF = m;
        if (den > 1e-12) tauF = m + std::clamp (0.5 * (a - c) / den, -1.0, 1.0);
        confidence = (float) std::clamp (1.0 - d[(size_t) m], 0.0, 1.0);
        return (float) (sr / tauF);
    }

    std::vector<cpx> spec;
    std::unique_ptr<FFT> specFft;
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
// Hoogdoorlaatfilter (4e orde, heen en terug zodat er geen faseverschuiving is) op een stukje.
static void hoogdoorlaat (std::vector<float>& x, double sr, double hz)
{
    const double w0 = 2.0 * M_PI * hz / sr, cw = std::cos (w0), al = std::sin (w0) / (2.0 * 0.7071);
    const double b0 = (1 + cw) / 2, b1 = -(1 + cw), b2 = (1 + cw) / 2, a0 = 1 + al, a1 = -2 * cw, a2 = 1 - al;
    auto pas = [&] (bool terug)
    {
        double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
        const int n = (int) x.size();
        for (int k = 0; k < n; ++k)
        {
            float& v = x[(size_t) (terug ? n - 1 - k : k)];
            const double y = (b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0;
            x2 = x1; x1 = v; y2 = y1; y1 = y; v = (float) y;
        }
    };
    pas (false); pas (true);
}

struct Analyser::Impl
{
    Yin yin;
    std::vector<float> buf, hp;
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

        // Twijfel? Dan twee second opinions.
        // a) Laat de boventonen beslissen welke periode het is (zie Yin::boventoonMening).
        // b) Meet nog eens zonder het laag onder ~150 Hz. Bij een stem die uit een mix is gehaald
        //    (of met galm) zit daar vaak een restje bas of kick, en dat maakt de trilling van de
        //    stem onregelmatig. Zonder dat laag blijft de periode van de stem gewoon zichtbaar
        //    (ook als de grondtoon lager ligt: de boventonen herhalen zich in dezelfde periode).
        if (f.confidence < kMinConfidence && f.confidence >= 0.25f && f.rms > 0.0f)   // < 0,25: ruis, geen toon
        {
            float c3 = 0.0f;
            const float f3 = yin.boventoonMening (impl->buf.data(), c3);   // gebruikt de YIN-functie van hierboven
            if (f3 > 0.0f && c3 >= 0.5f && c3 + 0.15f >= f.confidence
                && (c3 > f.confidence || std::abs (12.0f * std::log2 (f3 / std::max (1.0f, f.f0))) > 0.7f))
            { f.f0 = f3; f.confidence = c3; }
        }
        // Lage toon gemeten? Dan kan het ook een basrestje zijn dat samen met de stem een twee
        // keer zo lange periode vormt (stem 252 Hz + bas 110 Hz klinkt samen als 126 Hz). Zonder
        // het laag blijft bij een echte lage stem dezelfde toon over; bij zo'n restje de stem.
        if (f.f0 > 0.0f && f.f0 < 180.0f && f.confidence >= kMinConfidence)
        {
            auto& hp = impl->hp;
            hp.assign (impl->buf.begin(), impl->buf.end());
            hoogdoorlaat (hp, result.sampleRate, 150.0);
            float c2 = 0.0f;
            const float f2 = yin.measure (hp.data(), c2);
            if (f2 > 0.0f && c2 >= 0.8f && std::abs (12.0f * std::log2 (f2 / (2.0f * f.f0))) < 0.5f) { f.f0 = f2; f.confidence = c2; }
        }
        if (f.confidence < kMinConfidence && f.rms > 0.0f)
        {
            auto& hp = impl->hp;
            hp.assign (impl->buf.begin(), impl->buf.end());
            hoogdoorlaat (hp, result.sampleRate, 150.0);
            float c2 = 0.0f;
            const float f2 = yin.measure (hp.data(), c2);
            if (f2 > 0.0f && c2 > f.confidence + 0.1f) { f.f0 = f2; f.confidence = c2; }
        }

        maxRms = std::max (maxRms, f.rms);
        result.frames.push_back (f);
        ++done;
    }

    // stille stukken tellen niet als toon
    // -40 dB onder de luidste plek: zachte uitklinkers (Whitney, ballads) horen er nog bij; de zekerheid houdt ruis tegen
    result.gate = std::max (0.0015f, maxRms * 0.01f);
    if (isEnd)
        schoonOp (result);
    return done;
}

void schoonOp (Analysis& a)
{
    const int n = (int) a.frames.size();
    if (n == 0) return;
    const double fps = a.sampleRate / a.hop;
    const int buur = std::max (3, (int) std::round (0.045 * fps));     // ~45 ms aan elke kant
    const int maxUitschieter = std::max (2, (int) std::round (0.035 * fps));
    const int minEiland = std::max (3, (int) std::round (0.03 * fps));

    auto lokaleMediaan = [&] (int i, const std::vector<float>& m)
    {
        std::vector<float> v;
        for (int k = std::max (0, i - buur); k <= std::min (n - 1, i + buur); ++k)
            if (k != i && ! std::isnan (m[(size_t) k])) v.push_back (m[(size_t) k]);
        return v.size() < 2 ? std::numeric_limits<float>::quiet_NaN() : median (v);
    };

    // 0. Zekerheid door samenhang. Een gescheiden zangspoor (stem uit een mix gehaald) of een
    //    stem met galm meet per frame vaak maar 0,4-0,7 zeker, terwijl er duidelijk gezongen wordt.
    //    Een los frame met zo'n score kan ruis zijn, maar als de frames eromheen (±25 ms) op
    //    dezelfde toon uitkomen, is het een noot. Die tellen dan mee.
    {
        const int r = std::max (3, (int) std::round (0.025 * fps));
        const float laag = 0.45f;
        std::vector<char> ophogen ((size_t) n, 0);
        for (int i = 0; i < n; ++i)
        {
            const auto& f = a.frames[(size_t) i];
            if (f.confidence >= kMinConfidence || f.confidence < laag || f.f0 <= 0.0f || f.rms < a.gate) continue;
            int eens = 0, telt = 0;
            for (int k = std::max (0, i - r); k <= std::min (n - 1, i + r); ++k)
            {
                if (k == i) continue;
                const auto& g = a.frames[(size_t) k];
                ++telt;
                if (g.confidence >= laag && g.f0 > 0.0f && std::abs (12.0f * std::log2 (g.f0 / f.f0)) < 0.7f) ++eens;
            }
            if (eens * 3 >= telt * 2) ophogen[(size_t) i] = 1;   // 2/3 van de buren zingt dezelfde toon
        }
        for (int i = 0; i < n; ++i) if (ophogen[(size_t) i]) a.frames[(size_t) i].confidence = kMinConfidence;
    }

    for (int ronde = 0; ronde < 2; ++ronde)
    {
        std::vector<float> m ((size_t) n);
        for (int i = 0; i < n; ++i) m[(size_t) i] = a.midi (i);

        // 1. octaaffouten: ~12 (of 24) halve tonen naast de buren? dan terugzetten.
        //    De buren komen uit de meting van vóór deze ronde (m0), niet uit de al verbeterde
        //    frames: anders sleept één octaaf-uitschieter frame voor frame de rest van de noot mee.
        const std::vector<float> m0 = m;
        for (int i = 0; i < n; ++i)
        {
            if (std::isnan (m[(size_t) i])) continue;
            const float med = lokaleMediaan (i, m0);
            if (std::isnan (med)) continue;
            const float d = m[(size_t) i] - med;
            // 19 = 3e boventoon (3 x f0); die mag minder ruim, want 19 halve tonen is ook een echte sprong
            for (float oct : { 12.0f, 24.0f, -12.0f, -24.0f, 19.02f })
            {
                if (std::abs (d - oct) < (oct > 19.0f && oct < 20.0f ? 1.0f : 2.0f))
                {
                    a.frames[(size_t) i].f0 *= std::pow (2.0f, -oct / 12.0f);
                    m[(size_t) i] -= oct;
                    break;
                }
            }
        }

        // 2. korte uitschieters (ver van de buren, maar een paar frames lang): geen toon
        std::vector<char> raar ((size_t) n, 0);
        for (int i = 0; i < n; ++i)
        {
            if (std::isnan (m[(size_t) i])) continue;
            const float med = lokaleMediaan (i, m);
            if (! std::isnan (med) && std::abs (m[(size_t) i] - med) > 2.5f) raar[(size_t) i] = 1;
        }
        for (int i = 0; i < n;)
        {
            if (! raar[(size_t) i]) { ++i; continue; }
            int j = i;
            while (j < n && raar[(size_t) j]) ++j;
            if (j - i <= maxUitschieter)
                for (int k = i; k < j; ++k) a.frames[(size_t) k].confidence = 0.0f;
            i = j;
        }
    }

    // 3. Hoofdstem volgen: een kort stuk (tot ~250 ms) dat een octaaf (of octaaf + kwint, de 3e
    //    boventoon) naast de stem ervoor ÉN erna zit, terwijl die twee het met elkaar eens zijn, is
    //    bijna altijd een meetfout of een achtergrondstem die even harder was. Zet het terug naar
    //    de hoogte van de hoofdstem (zelfde trilling, andere teller), zodat er geen noot uit de
    //    melodie springt en PSOLA de goede periode gebruikt.
    {
        const int maxKort = std::max (4, (int) std::round (0.25 * fps));
        const int ctx = std::max (6, (int) std::round (0.30 * fps));
        std::vector<float> m ((size_t) n);
        for (int i = 0; i < n; ++i) m[(size_t) i] = a.midi (i);
        // stukken met een stabiele toon (binnen 1,5 halve toon van het begin)
        for (int i = 0; i < n;)
        {
            if (std::isnan (m[(size_t) i])) { ++i; continue; }
            int j = i + 1;
            std::vector<float> v { m[(size_t) i] };
            float ref = m[(size_t) i];   // mediaan van het begin van het stuk (eerste ~6 frames)
            while (j < n && ! std::isnan (m[(size_t) j]) && std::abs (m[(size_t) j] - ref) < 1.5f)
            {
                v.push_back (m[(size_t) j]); ++j;
                if (v.size() <= 6) ref = median (v);
            }
            if (j - i <= maxKort)
            {
                const float mid = median (v);
                std::vector<float> voor, na;
                for (int k = std::max (0, i - ctx); k < i; ++k) if (! std::isnan (m[(size_t) k])) voor.push_back (m[(size_t) k]);
                for (int k = j; k < std::min (n, j + ctx); ++k) if (! std::isnan (m[(size_t) k])) na.push_back (m[(size_t) k]);
                const int genoeg = std::max (3, (j - i) / 2);
                float ctxM = std::numeric_limits<float>::quiet_NaN();
                const float marge = 1.5f;
                if ((int) voor.size() >= genoeg && (int) na.size() >= genoeg)
                {
                    const float mv = median (voor), mn = median (na);
                    if (std::abs (mv - mn) < 3.0f) ctxM = 0.5f * (mv + mn);
                }
                if (! std::isnan (ctxM))
                    for (float sprong : { 12.0f, -12.0f, 19.02f, -19.02f, 24.0f, -24.0f })
                        if (std::abs ((mid - ctxM) - sprong) < marge)
                        {
                            const float fac = std::pow (2.0f, -sprong / 12.0f);
                            for (int k = i; k < j; ++k) a.frames[(size_t) k].f0 *= fac;
                            break;
                        }
            }
            i = j;
        }
    }

    // 4. piepkleine eilandjes toon tussen stilte/ruis: weg
    for (int i = 0; i < n;)
    {
        if (! a.isVoiced (i)) { ++i; continue; }
        int j = i;
        while (j < n && a.isVoiced (j)) ++j;
        if (j - i < minEiland)
            for (int k = i; k < j; ++k) a.frames[(size_t) k].confidence = 0.0f;
        i = j;
    }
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

void kwantiseer (std::vector<Note>& notes, const std::vector<int>& welke, double raster, int numFrames)
{
    if (raster <= 0.0) return;
    for (int i : welke)
    {
        if (i < 0 || i >= (int) notes.size()) continue;
        const auto& n = notes[(size_t) i];
        const double len = n.outEnd - n.outStart;
        const double start = std::round (n.outStart / raster) * raster;
        // lang genoeg? dan ook het eind op het raster, anders de lengte houden
        double eind = std::round ((start + len) / raster) * raster;
        if (eind - start < raster * 0.5) eind = start + len;
        zetTijd (notes, i, start, eind, numFrames);
    }
}

// ===========================================================================
// Auto-correctie
// ===========================================================================
Toonsoort herkenToonsoort (const std::vector<Note>& notes)
{
    // Hoe "thuis" elke toon klinkt in een toonsoort (bekende luisterproef-profielen
    // uit de muziekpsychologie, Krumhansl & Kessler)
    static const double majeur[12] = { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    static const double mineur[12] = { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };

    double hist[12] = {};
    for (const auto& n : notes)
    {
        if (std::isnan (n.detected)) continue;
        const int pc = (((int) std::lround (n.detected)) % 12 + 12) % 12;
        hist[pc] += std::max (1, n.endFrame - n.startFrame);   // langere noten tellen zwaarder
    }

    auto correlatie = [] (const double* a, const double* b)
    {
        double ma = 0, mb = 0;
        for (int i = 0; i < 12; ++i) { ma += a[i]; mb += b[i]; }
        ma /= 12; mb /= 12;
        double s = 0, sa = 0, sb = 0;
        for (int i = 0; i < 12; ++i) { s += (a[i] - ma) * (b[i] - mb); sa += (a[i] - ma) * (a[i] - ma); sb += (b[i] - mb) * (b[i] - mb); }
        return (sa > 0 && sb > 0) ? s / std::sqrt (sa * sb) : 0.0;
    };

    Toonsoort beste;
    double besteScore = -2.0, tweede = -2.0;
    for (int root = 0; root < 12; ++root)
    {
        for (int m = 0; m < 2; ++m)
        {
            double gedraaid[12];
            for (int i = 0; i < 12; ++i) gedraaid[i] = hist[(i + root) % 12];
            const double r = correlatie (gedraaid, m ? mineur : majeur);
            if (r > besteScore) { tweede = besteScore; besteScore = r; beste.grondtoon = root; beste.mineur = m == 1; }
            else if (r > tweede) tweede = r;
        }
    }
    beste.zekerheid = (float) std::clamp ((besteScore - tweede) * 4.0 + std::max (0.0, besteScore) * 0.5, 0.0, 1.0);
    return beste;
}

float naarSchaal (float midi, int grondtoon, int schaal)
{
    if (schaal == 0) return std::round (midi);
    static const int maj[] = { 0, 2, 4, 5, 7, 9, 11 };
    static const int min[] = { 0, 2, 3, 5, 7, 8, 10 };
    const int* set = schaal == 1 ? maj : min;
    float best = std::round (midi), bestDist = 1e9f;
    for (int c = (int) std::round (midi) - 3; c <= (int) std::round (midi) + 3; ++c)
    {
        const int pcl = ((c - grondtoon) % 12 + 12) % 12;
        bool in = false;
        for (int k = 0; k < 7; ++k) if (set[k] == pcl) in = true;
        if (! in) continue;
        const float d = std::abs ((float) c - midi);
        if (d < bestDist) { bestDist = d; best = (float) c; }
    }
    return best;
}

void autoCorrectie (std::vector<Note>& notes, int grondtoon, int schaal, float sterkte)
{
    sterkte = std::clamp (sterkte, 0.0f, 1.0f);
    for (auto& n : notes)
    {
        if (std::isnan (n.detected)) continue;
        const float doel = naarSchaal (n.detected, grondtoon, schaal);
        // toon: bij ~70 % al (bijna) helemaal op toon, daarboven alleen nog strakker
        const float naarToon = std::min (1.0f, sterkte * 1.4f);
        n.shift = (doel - n.detected) * naarToon;
        // wiebelen: tot ~60 % weinig (vibrato blijft), daarna snel strak (robot-sound)
        n.drift = sterkte < 0.6f ? sterkte * 0.4f : 0.24f + (sterkte - 0.6f) / 0.4f * 0.76f;
        // hard: geen glijden tussen noten; natuurlijk: wat de stem zelf doet
        n.overgang = 0.0f;
    }
}

namespace { std::atomic<bool> scheidingAan { true }; }
void zetToonRuisScheiding (bool aan) { scheidingAan.store (aan); }
bool toonRuisScheiding() { return scheidingAan.load(); }

void macroCorrectie (std::vector<Note>& notes, int grondtoon, int schaal, float naarToon, float drift)
{
    naarToon = std::clamp (naarToon, 0.0f, 1.0f);
    drift = std::clamp (drift, 0.0f, 1.0f);
    for (auto& n : notes)
    {
        if (std::isnan (n.detected)) continue;
        n.shift = (naarSchaal (n.detected, grondtoon, schaal) - n.detected) * naarToon;
        n.drift = drift;
    }
}

// ===========================================================================
// Correctiecurve
// ===========================================================================
void bouwCorrectie (const Analysis& a, const std::vector<Note>& notes,
                    std::vector<float>& ratioOut, std::vector<float>* formantOut,
                    std::vector<float>* targetMidiOut, std::vector<float>* volumeOut)
{
    const int n = (int) a.frames.size();
    std::vector<float> semis ((size_t) n, 0.0f);   // pitch-verschuiving in halve tonen per frame
    std::vector<float> form ((size_t) n, 0.0f);    // formant-verschuiving in halve tonen per frame
    std::vector<float> vol ((size_t) n, 1.0f);     // 0 = gedempt

    // vibrato = het snelle deel van het wiebelen; het langzame deel is "drift"
    const int vibHalf = std::max (2, (int) std::round (0.08 * a.sampleRate / a.hop));

    for (const auto& note : notes)
    {
        const int s0 = std::max (0, note.startFrame), s1 = std::min (n, note.endFrame);
        // langzaam deel per frame (gemiddelde over ~160 ms, alleen gezongen frames)
        std::vector<float> traag ((size_t) std::max (0, s1 - s0), std::numeric_limits<float>::quiet_NaN());
        for (int i = s0; i < s1; ++i)
        {
            double som = 0; int cnt = 0;
            for (int k = std::max (s0, i - vibHalf); k < std::min (s1, i + vibHalf + 1); ++k)
                if (! std::isnan (a.midi (k))) { som += a.midi (k); ++cnt; }
            if (cnt > 0) traag[(size_t) (i - s0)] = (float) (som / cnt);
        }

        for (int i = s0; i < s1; ++i)
        {
            const float raw = a.midi (i);
            float s = note.shift;
            if (! std::isnan (raw))
            {
                // uit = midden + verschuiving + (1-drift) * (langzaam wiebelen + vibrato * snel wiebelen)
                const float slow = std::isnan (traag[(size_t) (i - s0)]) ? raw : traag[(size_t) (i - s0)];
                const float snel = raw - slow;
                s += -note.drift * (slow - note.detected) + ((1.0f - note.drift) * note.vibrato - 1.0f) * snel;
            }
            semis[(size_t) i] = s;
            form[(size_t) i] = note.formant;
            if (note.gedempt) vol[(size_t) i] = 0.0f;
            else
            {
                // volume per noot, met in- en uitfaden (in bron-frames, zacht begin en eind)
                float v = std::pow (10.0f, std::clamp (note.gain, -60.0f, 24.0f) / 20.0f);
                const double fps = a.sampleRate / a.hop / 1000.0;   // frames per ms
                const double lang = s1 - s0;
                const double fi = std::min (lang, note.fadeIn * fps), fu = std::min (lang, note.fadeOut * fps);
                const double inN = i - s0 + 0.5, uitN = s1 - i - 0.5;
                if (fi > 0.0 && inN < fi)  { const float w = (float) (inN / fi);  v *= w * w * (3.0f - 2.0f * w); }
                if (fu > 0.0 && uitN < fu) { const float w = (float) (uitN / fu); v *= w * w * (3.0f - 2.0f * w); }
                vol[(size_t) i] = v;
            }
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

    // Gedempte noot: ook de medeklinkers en het begin/eind van de lettergreep die buiten de noot
    // vallen (een "s", "t", inademing, de aanzet vóór de toon stabiel is, de uitklank) moeten weg,
    // anders blijven er stukjes spraak hoorbaar. Zoals Melodyne de sisklank bij de noot rekent:
    // tot 150 ms ervoor en 120 ms erna, maar niet over een andere noot heen en niet over een stilte.
    {
        std::vector<int> bezet ((size_t) n, -1);
        for (size_t k = 0; k < notes.size(); ++k)
            for (int i = std::max (0, notes[k].startFrame); i < std::min (n, notes[k].endFrame); ++i) bezet[(size_t) i] = (int) k;
        const double fpsMs = a.sampleRate / a.hop / 1000.0;
        const int voor = (int) std::round (150.0 * fpsMs), na = (int) std::round (120.0 * fpsMs);
        const int stilLang = std::max (2, (int) std::round (25.0 * fpsMs));   // zo lang stil = einde lettergreep
        auto stil = [&] (int i) { return a.frames[(size_t) i].rms < a.gate; };
        for (size_t k = 0; k < notes.size(); ++k)
        {
            if (! notes[k].gedempt) continue;
            const int s0 = std::max (0, notes[k].startFrame), s1 = std::min (n, notes[k].endFrame);
            // Een medeklinker tussen twee noten hoort meestal bij de volgende lettergreep: vóór de
            // noot nemen we tot 2/3 van het gat mee, erna tot de helft.
            int vorigEind = -1, volgendBegin = n;
            for (const auto& o : notes)
            {
                if (o.endFrame <= s0) vorigEind = std::max (vorigEind, o.endFrame);
                if (o.startFrame >= s1) volgendBegin = std::min (volgendBegin, o.startFrame);
            }
            const int grensVoor = vorigEind < 0 ? 0 : vorigEind + (s0 - vorigEind) / 3;
            const int grensNa = volgendBegin >= n ? n : s1 + (volgendBegin - s1) / 2;
            int stilTel = 0;
            for (int i = s0 - 1; i >= std::max (grensVoor, s0 - voor); --i)
            {
                if (bezet[(size_t) i] >= 0 && ! notes[(size_t) bezet[(size_t) i]].gedempt) break;
                stilTel = stil (i) ? stilTel + 1 : 0;
                if (stilTel >= stilLang) break;
                vol[(size_t) i] = 0.0f;
            }
            stilTel = 0;
            for (int i = s1; i < std::min (grensNa, s1 + na); ++i)
            {
                if (bezet[(size_t) i] >= 0 && ! notes[(size_t) bezet[(size_t) i]].gedempt) break;
                stilTel = stil (i) ? stilTel + 1 : 0;
                if (stilTel >= stilLang) break;
                vol[(size_t) i] = 0.0f;
            }
        }
    }

    if (volumeOut)
    {
        // korte fades (~10 ms) zodat dempen niet tikt
        const int vh = std::max (1, (int) std::round (0.01 * a.sampleRate / a.hop));
        volumeOut->assign ((size_t) n, 1.0f);
        for (int i = 0; i < n; ++i)
        {
            double som = 0; int cnt = 0;
            for (int k = i - vh; k <= i + vh; ++k) if (k >= 0 && k < n) { som += vol[(size_t) k]; ++cnt; }
            (*volumeOut)[(size_t) i] = (float) (som / cnt);
        }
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
struct Mark { double pos; double period; bool voiced; };   // precies, niet afgerond op hele samples

// Band-begrensde interpolatie (Kaiser-venster-sinc). Zo kunnen korrels op een plek tussen
// twee samples worden gelezen zonder dat het dof wordt of gaat kraken.
struct SincTabel
{
    int Z = 8;                           // nuldoorgangen aan elke kant
    static constexpr int RES = 512;      // stapjes per sample
    std::vector<float> tab;

    explicit SincTabel (int nul = 8, double beta = 7.5) : Z (nul)
    {
        auto bessel0 = [] (double x)
        {
            double s = 1.0, t = 1.0;
            for (int k = 1; k < 30; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; }
            return s;
        };
        const double nb = bessel0 (beta);
        tab.resize ((size_t) Z * RES + 2);
        for (int i = 0; i < (int) tab.size(); ++i)
        {
            const double x = (double) i / RES;
            const double si = x < 1e-9 ? 1.0 : std::sin (M_PI * x) / (M_PI * x);
            const double r = x / Z;
            const double w = r >= 1.0 ? 0.0 : bessel0 (beta * std::sqrt (1.0 - r * r)) / nb;
            tab[(size_t) i] = (float) (si * w);
        }
    }

    inline float h (double x) const
    {
        x = std::abs (x);
        if (x >= Z) return 0.0f;
        const double p = x * RES;
        const int i = (int) p;
        const float f = (float) (p - i);
        return tab[(size_t) i] + f * (tab[(size_t) i + 1] - tab[(size_t) i]);
    }

    // waarde van x op plek 'pos'; fc < 1 = eerst laagdoorlaat (nodig als de korrel wordt samengedrukt)
    inline float lees (const float* x, int n, double pos, double fc = 1.0) const
    {
        const double span = Z / fc;
        const int k0 = std::max (0, (int) std::ceil (pos - span)), k1 = std::min (n - 1, (int) std::floor (pos + span));
        float s = 0.0f;
        if (fc >= 1.0)
            for (int k = k0; k <= k1; ++k) s += x[k] * h (pos - k);
        else
            for (int k = k0; k <= k1; ++k) s += x[k] * (float) fc * h (fc * (pos - k));
        return s;
    }
};

const SincTabel& sincTabel()
{
    static const SincTabel t (8, 7.5);     // korrels lezen tussen twee samples
    return t;
}

const SincTabel& resampleTabel()
{
    static const SincTabel t (64, 9.0);    // sample rate omzetten: lang filter, ~90 dB demping
    return t;
}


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

// (ToonScheiding staat buiten deze naamloze namespace, zie hieronder)

// Pitch-markers: één per trilling, precies één periode uit elkaar (ook als dat
// geen heel aantal samples is: anders loopt de toon een paar cent weg).
std::vector<Mark> zoekMarkers (const float* x, int n, const Analysis& a)
{
    std::vector<Mark> marks;
    const double unvoicedPeriod = std::max (32.0, std::round (a.sampleRate * 0.005));

    double pos = 0.0;
    bool prevVoiced = false;
    while (pos < n)
    {
        const float f0 = f0At (a, pos);
        if (f0 > 0.0f)
        {
            const double T = std::max (16.0, a.sampleRate / f0);
            // Begin van een toon: uitlijnen op de hoogste piek van de eerste trilling.
            // Daarna precies één periode verder. Niet steeds opnieuw op een piek
            // springen: bij stemmen met veel boventonen kiest dat soms een andere
            // piek, en dan gaan de korrels ongelijk klinken.
            double best;
            if (! prevVoiced)
            {
                const int lo = (int) pos, hi = std::min (n - 1, (int) (pos + T));
                int b = lo;
                for (int k = lo; k <= hi; ++k)
                    if (x[k] > x[b]) b = k;
                best = b;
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

// ===========================================================================
// Toon en ruis uit elkaar halen (zoals Melodyne adem en s-klanken binnen een noot apart houdt).
// Per stukje van 46 ms (STFT, 2048 punten, stap 512) zoeken we bij elke boventoon k*f0 de piek
// en houden we wat duidelijk boven de ruisvloer tussen de boventonen uitsteekt als "toon". De rest
// (adem, sisklanken, het ruisige hoog van een hese stem) is "ruis". Alleen de toon gaat door
// PSOLA; de ruis blijft ongemoeid. Daardoor gaat adem niet zoemen en schuift een "s" niet mee.
// toon + ruis = x, precies (de ruis is wat er overblijft).
// Er wordt alleen uitgerekend wat een render nodig heeft, en dat blijft bewaard tot de opname
// of de analyse verandert: de volgende bewerking op dezelfde plek kost dan niets extra.
// ===========================================================================
namespace
{
constexpr int kScheidN = 2048, kScheidH = 512;
}

struct ToonScheiding::Impl
{
    std::uint64_t sleutel = 0;
    int n = 0;
    std::vector<double> acc;
    std::vector<float> norm, uit;
    std::vector<char> klaar;
};

// Pulseert deze ruis op de stem mee? Echte adem in een gezongen toon wordt door de stembanden
// in pulsjes geknipt (één per trilling). Die moet mee met de nieuwe toon, anders pulseert het
// hoog nog op de oude toon. Ruis die niet pulseert (een "s", fluisteren) blijft wél staan.
// Geeft per stapje (kScheidH) 0 = niet pulserend .. 1 = pulserend.
static std::vector<float> pulseert (const float* ruis, int van, int tot, const Analysis& a)   // ruis[0] = sample van
{
    constexpr int H = 512, W = 2048;
    const int n = tot - van;
    std::vector<float> p ((size_t) std::max (0, n / H + 1), 1.0f);
    if (n < W + 1200) return p;
    // omhullende van het hoog: (verschil)^2, ~0,5 ms gladgestreken
    const int L = std::max (4, (int) (a.sampleRate / 2000.0));
    std::vector<double> e ((size_t) n, 0.0);
    double som = 0;
    std::vector<double> d2 ((size_t) n, 0.0);
    for (int i = 1; i < n; ++i) { const double d = ruis[i] - ruis[i - 1]; d2[(size_t) i] = d * d; }
    for (int i = 0; i < n; ++i) { som += d2[(size_t) i]; if (i >= L) som -= d2[(size_t) (i - L)]; e[(size_t) i] = som / L; }
    // omhullende 4x minder vaak bemonsterd (hij is toch al gladgestreken): 16x minder rekenwerk
    constexpr int D = 4;
    std::vector<double> e4 ((size_t) (n / D), 0.0);
    for (int i = 0; i < (int) e4.size(); ++i) e4[(size_t) i] = 0.25 * (e[(size_t) (i * D)] + e[(size_t) (i * D + 1)] + e[(size_t) (i * D + 2)] + e[(size_t) (i * D + 3)]);
    for (int f = 0; f < (int) p.size(); ++f)
    {
        const int s = (f * H - W / 2) / D;
        const double f0 = f0At (a, van + f * H);
        if (f0 <= 0.0) { p[(size_t) f] = 0.0f; continue; }
        const double T = a.sampleRate / f0 / D;
        const int w4 = W / D, t0 = (int) std::floor (T) - 1, t1 = (int) std::ceil (T) + 1;
        if (s < 0 || s + w4 + t1 >= (int) e4.size()) { p[(size_t) f] = 1.0f; continue; }   // te dicht bij de rand: zoals vroeger
        double gem = 0; for (int i = 0; i < w4 + t1; ++i) gem += e4[(size_t) (s + i)];
        gem /= (w4 + t1);
        double best = 0;
        for (int lag = std::max (1, t0); lag <= t1; ++lag)
        {
            double xy = 0, xx = 0, yy = 0;
            for (int i = 0; i < w4; ++i)
            {
                const double u = e4[(size_t) (s + i)] - gem, v = e4[(size_t) (s + i + lag)] - gem;
                xy += u * v; xx += u * u; yy += v * v;
            }
            best = std::max (best, xy / std::sqrt (xx * yy + 1e-30));
        }
        p[(size_t) f] = (float) std::clamp ((best - 0.08) / 0.17, 0.0, 1.0);   // < 0,08 niet, > 0,25 wel
    }
    // iets gladder (3 stapjes)
    auto q = p;
    for (int f = 1; f + 1 < (int) p.size(); ++f) q[(size_t) f] = 0.25f * p[(size_t) f - 1] + 0.5f * p[(size_t) f] + 0.25f * p[(size_t) f + 1];
    return q;
}

ToonScheiding::ToonScheiding() : impl (std::make_unique<Impl>()) {}
ToonScheiding::~ToonScheiding() = default;
void ToonScheiding::wis() { impl = std::make_unique<Impl>(); }
const float* ToonScheiding::toon() const { return impl->uit.empty() ? nullptr : impl->uit.data(); }

void ToonScheiding::zorgVoor (const float* x, int n, const Analysis& a, int van, int tot)
{
    constexpr int N = kScheidN, H = kScheidH;
    if (n <= 0) return;
    auto& m = *impl;

    // hoort de bewaarde uitkomst nog bij dit signaal en deze analyse?
    std::uint64_t k = 1469598103934665603ull;
    auto meng = [&k] (std::uint64_t v) { k ^= v; k *= 1099511628211ull; };
    meng ((std::uint64_t) n); meng ((std::uint64_t) (std::uintptr_t) x); meng ((std::uint64_t) a.frames.size());
    { float g = a.gate; std::uint32_t b; std::memcpy (&b, &g, 4); meng (b); }
    for (const auto& f : a.frames) { std::uint32_t b; std::memcpy (&b, &f.f0, 4); meng (b); std::memcpy (&b, &f.confidence, 4); meng (b); }
    for (int i : { 0, n / 3, n / 2, n - 1 }) { std::uint32_t b; std::memcpy (&b, &x[i], 4); meng (b); }
    if (k != m.sleutel || m.n != n)
    {
        m.sleutel = k; m.n = n;
        m.acc.assign ((size_t) n, 0.0);
        m.uit.assign (x, x + n);   // nog niet uitgerekend = alles door PSOLA, zoals zonder scheiding
        m.klaar.assign ((size_t) ((n + N / 2) / H + 2), 0);
        m.norm.assign ((size_t) n, 0.0f);
        std::vector<double> w2 ((size_t) N);
        for (int i = 0; i < N; ++i) { const double w = 0.5 - 0.5 * std::cos (2.0 * M_PI * (i + 0.5) / N); w2[(size_t) i] = w * w; }
        for (int j = 0; j < (int) m.klaar.size(); ++j)
        {
            const int start = -N / 2 + j * H;
            for (int i = 0; i < N; ++i) { const int q = start + i; if (q >= 0 && q < n) m.norm[(size_t) q] += (float) w2[(size_t) i]; }
        }
    }

    van = std::clamp (van, 0, n); tot = std::clamp (tot, 0, n);
    if (tot <= van) return;
    // alle stukjes die over [van, tot) heen liggen
    const int j0 = std::max (0, (van + N / 2 - N) / H), j1 = std::min ((int) m.klaar.size() - 1, (tot + N / 2) / H + 1);

    static const FFT fft (N);
    constexpr double LOB = 2.5;   // halve breedte van een boventoon in bins (hoofdlob van Hann ~2)
    std::vector<double> w ((size_t) N);
    for (int i = 0; i < N; ++i) w[(size_t) i] = 0.5 - 0.5 * std::cos (2.0 * M_PI * (i + 0.5) / N);
    std::vector<cpx> X ((size_t) N);
    std::vector<double> mag ((size_t) N / 2 + 1), masker ((size_t) N / 2 + 1), vloerBin ((size_t) N / 2 + 1), tmp;
    const double bin = a.sampleRate / N;
    int lo = n, hi = 0;   // welke samples veranderd zijn

    // Eén stukje maskeren: S is het (symmetrische) spectrum; erna is S het toon-deel.
    auto maskeer = [&] (std::vector<cpx>& S, double f0, double flo, double fhi, int j)
    {
        for (int b = 0; b <= N / 2; ++b) { mag[(size_t) b] = std::abs (S[(size_t) b]); masker[(size_t) b] = 0.0; vloerBin[(size_t) b] = 0.0; }

        const double ruimte = f0 / bin;   // bins tussen twee boventonen
        for (int h = 1; h * f0 < a.sampleRate * 0.5 - bin; ++h)
        {
            const double midden = h * f0 / bin;
            const double spreid = 0.5 * h * (fhi - flo) / bin;            // vibrato smeert hoge boventonen uit
            const double zoek = std::min (0.45 * ruimte, 1.5 + spreid);
            int piek = (int) std::lround (midden);
            for (int b = (int) std::ceil (midden - zoek); b <= (int) std::floor (midden + zoek); ++b)
                if (b > 0 && b < N / 2 && mag[(size_t) b] > mag[(size_t) piek]) piek = b;
            if (piek <= 0 || piek >= N / 2) continue;
            const double lob = std::min (0.5 * ruimte, LOB + spreid);      // hoofdlob van Hann = ±2 bins
            // ruisvloer: mediaan van wat er tussen de boventonen ligt, over anderhalve boventoon aan
            // elke kant (zodat er ook bij een lage stem genoeg "tussen" is)
            tmp.clear();
            const int r0 = std::max (1, (int) std::ceil (midden - 0.5 * ruimte)), r1 = std::min (N / 2, (int) std::floor (midden + 0.5 * ruimte));
            const int w0 = std::max (1, (int) std::ceil (midden - 1.5 * ruimte)), w1 = std::min (N / 2, (int) std::floor (midden + 1.5 * ruimte));
            const double lobVloer = std::min (0.45 * ruimte, LOB);
            for (int b = w0; b <= w1; ++b)
            {
                const double q = b / ruimte;
                if (std::abs (q - std::round (q)) * ruimte > lobVloer) tmp.push_back (mag[(size_t) b]);
            }
            double vloer;
            if (tmp.size() >= 4) { std::nth_element (tmp.begin(), tmp.begin() + (long) tmp.size() / 2, tmp.end()); vloer = tmp[tmp.size() / 2]; }
            else
            {
                // heel lage stem: boventonen liggen zo dicht op elkaar dat er geen "tussen" is; neem het dal
                vloer = mag[(size_t) piek];
                for (int b = r0; b <= r1; ++b) vloer = std::min (vloer, mag[(size_t) b]);
            }
            // Steekt deze boventoon echt boven de ruis uit? In pure ruis is de hoogste van een paar
            // bins ook al 6-8 dB boven de mediaan; pas vanaf ~9 dB telt het als toon, vanaf 15 dB helemaal.
            const double uitsteek = 20.0 * std::log10 ((mag[(size_t) piek] + 1e-30) / (vloer + 1e-30));
            const double zeker = std::clamp ((uitsteek - 9.0) / 6.0, 0.0, 1.0);
            if (zeker <= 0.0) continue;
            for (int b = std::max (1, (int) std::ceil (piek - lob)); b <= std::min (N / 2, (int) std::floor (piek + lob)); ++b)
            {
                const double mg = mag[(size_t) b];
                const double v = mg > 1e-12 ? zeker * (1.0 - (vloer * vloer) / (mg * mg)) : 0.0;
                masker[(size_t) b] = std::max (masker[(size_t) b], std::clamp (v, 0.0, 1.0));
                vloerBin[(size_t) b] = std::max (vloerBin[(size_t) b], std::min (vloer, mg));
            }
        }

        // Onder een boventoon zit ook adem. Die kunnen we niet precies terugvinden, dus vullen we
        // de ruis daar aan met ruis van dezelfde sterkte (willekeurige fase); anders krijgt de adem
        // gaatjes op de oude boventonen, en die schuiven niet mee. Toon = x - ruis, dus samen blijft
        // het precies x. Factor 2.4: de vloer is een mediaan (x1.2 naar rms) en ruis met losse fases
        // telt bij het overlappen zachter op dan een echt signaal (x2 bij Hann met 4x overlap).
        std::mt19937 rng ((std::uint32_t) j * 2654435761u);   // vast per stukje: elke render hetzelfde
        std::uniform_real_distribution<double> hoek (0.0, 2.0 * M_PI);
        for (int b = 0; b <= N / 2; ++b)
        {
            const double mk = masker[(size_t) b];
            cpx ruis = (1.0 - mk) * S[(size_t) b];
            if (mk > 0.0 && b > 0 && b < N / 2) ruis += mk * 2.4 * vloerBin[(size_t) b] * std::polar (1.0, hoek (rng));
            S[(size_t) b] -= ruis;
            if (b > 0 && b < N / 2) S[(size_t) (N - b)] = std::conj (S[(size_t) b]);
            else S[(size_t) b] = cpx (S[(size_t) b].real(), 0.0);
        }
    };

    // Welke stukjes moeten nog? (stukjes zonder toon zijn meteen klaar: daar is alles ruis)
    struct Stuk { int j, start; double f0, flo, fhi; };
    std::vector<Stuk> todo;
    for (int j = j0; j <= j1; ++j)
    {
        if (m.klaar[(size_t) j]) continue;
        m.klaar[(size_t) j] = 1;
        const int start = -N / 2 + j * H;
        // grondtoon in het midden en aan de randen van het stukje (voor vibrato/glijden)
        const double fm = f0At (a, start + N / 2), fl = f0At (a, start + N / 4), fr = f0At (a, start + 3 * N / 4);
        const double f0 = fm > 0 ? fm : std::max (fl, fr);
        lo = std::min (lo, std::max (0, start)); hi = std::max (hi, std::min (n, start + N));
        if (f0 <= 0.0) continue;
        double flo = f0, fhi = f0;
        for (double f : { fl, fm, fr }) if (f > 0) { flo = std::min (flo, f); fhi = std::max (fhi, f); }
        todo.push_back ({ j, start, f0, flo, fhi });
    }

    // Twee stukjes tegelijk door één complexe FFT (het ene als reëel, het andere als imaginair deel).
    std::vector<cpx> S1 ((size_t) N), S2 ((size_t) N);
    for (size_t t = 0; t < todo.size(); t += 2)
    {
        const Stuk& p1 = todo[t];
        const Stuk* p2 = t + 1 < todo.size() ? &todo[t + 1] : nullptr;
        for (int i = 0; i < N; ++i)
        {
            const int q1 = p1.start + i;
            const double re = (q1 >= 0 && q1 < n) ? x[q1] * w[(size_t) i] : 0.0;
            double im = 0.0;
            if (p2 != nullptr) { const int q2 = p2->start + i; im = (q2 >= 0 && q2 < n) ? x[q2] * w[(size_t) i] : 0.0; }
            X[(size_t) i] = cpx (re, im);
        }
        fft.run (X, false);
        for (int kb = 0; kb < N; ++kb)
        {
            const cpx z = X[(size_t) kb], zc = std::conj (X[(size_t) ((N - kb) % N)]);
            S1[(size_t) kb] = 0.5 * (z + zc);
            S2[(size_t) kb] = cpx (0.0, -0.5) * (z - zc);
        }
        maskeer (S1, p1.f0, p1.flo, p1.fhi, p1.j);
        if (p2 != nullptr) maskeer (S2, p2->f0, p2->flo, p2->fhi, p2->j);
        for (int kb = 0; kb < N; ++kb)
            X[(size_t) kb] = S1[(size_t) kb] + (p2 != nullptr ? cpx (0.0, 1.0) * S2[(size_t) kb] : cpx (0.0, 0.0));
        fft.run (X, true);
        for (int i = 0; i < N; ++i)
        {
            const int q1 = p1.start + i;
            if (q1 >= 0 && q1 < n) m.acc[(size_t) q1] += X[(size_t) i].real() * w[(size_t) i];
            if (p2 != nullptr) { const int q2 = p2->start + i; if (q2 >= 0 && q2 < n) m.acc[(size_t) q2] += X[(size_t) i].imag() * w[(size_t) i]; }
        }
    }
    if (hi <= lo) return;
    // Opnieuw invullen rond wat er veranderd is. Een sample is pas af als alle stukjes die erover
    // liggen zijn uitgerekend; tot die tijd telt het als "alles toon" (= x, zoals zonder scheiding).
    const int u0 = std::max (0, lo - 2 * N), u1 = std::min (n, hi + 2 * N);
    std::vector<float> ruis ((size_t) (u1 - u0));
    std::vector<char> af ((size_t) (u1 - u0));
    for (int q = u0; q < u1; ++q)
    {
        const int ja = std::max (0, (q + N / 2 - N) / H + 1), jb = std::min ((int) m.klaar.size() - 1, (q + N / 2) / H);
        bool ok = true; for (int j = ja; j <= jb && ok; ++j) ok = m.klaar[(size_t) j] != 0;
        af[(size_t) (q - u0)] = ok;
        const float t = m.norm[(size_t) q] > 1e-3f ? (float) (m.acc[(size_t) q] / m.norm[(size_t) q]) : 0.0f;
        ruis[(size_t) (q - u0)] = ok ? x[q] - t : 0.0f;
    }
    const auto p = pulseert (ruis.data(), u0, u1, a);   // per stapje van H vanaf u0
    for (int q = u0; q < u1; ++q)
    {
        if (! af[(size_t) (q - u0)]) { m.uit[(size_t) q] = x[q]; continue; }
        const double fp = (double) (q - u0) / H;
        const int f0i = std::min ((int) fp, (int) p.size() - 1), f1i = std::min (f0i + 1, (int) p.size() - 1);
        const float t = (float) (fp - f0i);
        const float pp = (1.0f - t) * p[(size_t) f0i] + t * p[(size_t) f1i];
        // toon + het pulserende deel van de ruis gaat door PSOLA; de rest van de ruis blijft staan
        m.uit[(size_t) q] = x[q] - (1.0f - pp) * ruis[(size_t) (q - u0)];
    }
}

std::vector<float> render (const float* x, int numSamples, const Analysis& a,
                           const std::vector<float>& ratio, const std::vector<float>* formant,
                           const TijdKaart* kaart, const std::vector<float>* volume, const float* markerBron,
                           ToonScheiding* scheiding, bool ruisApart)
{
    std::vector<float> out (x, x + numSamples);
    if (numSamples <= 0 || ratio.empty()) return out;

    static const std::vector<float> geen;
    const auto& form = formant ? *formant : geen;
    const bool tijd = kaart != nullptr && ! kaart->isRecht();
    const double hop = a.hop;
    auto bron = [&] (double uitSample) { return tijd ? kaart->bronVoorUit (uitSample / hop) * hop : uitSample; };
    auto uit  = [&] (double bronSample) { return tijd ? kaart->uitVoorBron (bronSample / hop) * hop : bronSample; };

    // gedempte stukken stil maken (volume per bron-frame, op de uitgangs-plek)
    auto pasVolumeToe = [&] (std::vector<float>& y)
    {
        if (volume == nullptr || volume->empty()) return;
        bool iets = false;
        for (float v : *volume) if (std::abs (v - 1.0f) > 0.001f) { iets = true; break; }
        if (! iets) return;
        for (int s = 0; s < numSamples; ++s)
        {
            const float v = curveAt (a, *volume, bron (s));
            if (std::abs (v - 1.0f) > 0.001f) y[(size_t) s] *= v;
        }
    };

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
    if (! anything) { pasVolumeToe (out); return out; }   // alleen dempen (of niets)

    const auto marks = zoekMarkers (markerBron != nullptr ? markerBron : x, numSamples, a);
    if (marks.size() < 2) { pasVolumeToe (out); return out; }

    // Alleen het toon-deel gaat door PSOLA; adem en sisklanken (de ruis) blijven ongemoeid.
    // Alleen rekenen rond wat bewerkt is (bron-plekken van de bewerkte stukken, met marge voor
    // korrels, het volume-venster en de STFT).
    ToonScheiding eigen;
    const float* bronSig = x;
    if (toonRuisScheiding() && ruisApart)
    {
        ToonScheiding& ts = scheiding != nullptr ? *scheiding : eigen;
        const int marge = (6000 + a.hop - 1) / a.hop;   // in frames: korrels, volume-venster en STFT
        const int nBron = numSamples / a.hop + 2;
        std::vector<char> nodig ((size_t) nBron, 0);
        for (int i = 0; i < nf; ++i)
            if (edited[(size_t) i])
            {
                const int b = (int) (bron ((double) i * hop) / hop);
                for (int q = std::max (0, b - marge); q <= std::min (nBron - 1, b + marge); ++q) nodig[(size_t) q] = 1;
            }
        for (int q = 0; q < nBron;)
        {
            if (! nodig[(size_t) q]) { ++q; continue; }
            int e = q; while (e < nBron && nodig[(size_t) e]) ++e;
            ts.zorgVoor (x, numSamples, a, q * a.hop, e * a.hop);
            q = e;
        }
        if (ts.toon() != nullptr) bronSig = ts.toon();
    }

    std::vector<float> psola ((size_t) numSamples, 0.0f);
    std::vector<float> wsum ((size_t) numSamples, 0.0f);   // hoeveel venster er op elk sample ligt
    const auto& sinc = sincTabel();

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
        const double T = mk.period;

        double outCentre, volgende;
        double fa = 1.0;
        if (! isEdited (to))
        {
            // onbewerkt stuk: korrels precies op hun eigen plek (blijft in fase met het origineel)
            outCentre = uit (mk.pos);
            volgende = k + 1 < marks.size() ? std::max (uit (marks[k + 1].pos), to + 1.0) : (double) numSamples;
        }
        else
        {
            const double r = mk.voiced ? std::clamp ((double) curveAt (a, ratio, ti), 0.25, 4.0) : 1.0;
            fa = std::clamp ((double) curveAt (a, form, ti), 0.5, 2.0);
            outCentre = to;
            const float f0 = mk.voiced ? f0At (a, ti) : 0.0f;
            const double periode = f0 > 0.0f ? a.sampleRate / f0 : T;
            volgende = to + periode / r;
        }

        // De korrel: twee perioden rond de marker met een Hann-venster, neergezet rond outCentre.
        // Formant: de korrel samendrukken (fa > 1, lichter) of uitrekken (fa < 1, donkerder).
        const double half = T / fa;
        const int d0 = std::max (0, (int) std::ceil (outCentre - half));
        const int d1 = std::min (numSamples - 1, (int) std::floor (outCentre + half));
        const double verschuiving = mk.pos - outCentre;
        const bool heel = std::abs (fa - 1.0) < 1e-6 && std::abs (verschuiving - std::round (verschuiving)) < 1e-6;
        const double fc = fa > 1.0 ? 1.0 / fa : 1.0;   // samendrukken: eerst laagdoorlaat (anti-aliasing)
        for (int dst = d0; dst <= d1; ++dst)
        {
            const double u = (dst - outCentre) * fa;                  // plek in de bron-korrel
            const float w = 0.5f + 0.5f * (float) std::cos (M_PI * u / T);
            float v;
            if (heel)
            {
                const int src = dst + (int) std::lround (verschuiving);
                if (src < 0 || src >= numSamples) continue;
                v = bronSig[src];                                       // precies, geen interpolatie
            }
            else
            {
                const double sp = mk.pos + u;
                if (sp < 0.0 || sp > numSamples - 1) continue;
                v = sinc.lees (bronSig, numSamples, sp, fc);
            }
            psola[(size_t) dst] += v * w;
            wsum[(size_t) dst] += w;
        }

        to = std::isfinite (volgende) ? std::max (volgende, to + 1.0) : to + 1.0;   // altijd vooruit
    }

    // Volume gelijk houden: verschuiven mag een noot niet harder of zachter maken. Bij echte
    // zang wordt omlaag ~2-3 dB zachter en omhoog ~1 dB (gemeten op drie acapella's), en hoeveel
    // precies hangt van de stem af. Daarom volgen we gewoon het volume van het origineel:
    // over ~30 ms (langer dan twee trillingen van de laagste stem) meten we hoe hard het origineel
    // op die plek was en hoe hard de nieuwe versie is, en zetten dat gelijk (max. ±12 dB).
    // Per stapje (hop) met een zacht Hann-venster van ~46 ms meten: een recht venster telt
    // de trillingen ongelijk en laat het volume dan binnen een noot wiebelen (dat klinkt ruw).
    // De correctie verloopt daarna geleidelijk van stapje naar stapje.
    {
        const int W = std::max (64, (int) std::lround (0.046 * a.sampleRate));
        std::vector<float> hann ((size_t) W);
        for (int i = 0; i < W; ++i) hann[(size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * M_PI * (i + 0.5) / W);
        auto energie = [&] (const float* sig, double midden)
        {
            const int s0 = (int) std::lround (midden) - W / 2;
            double e = 0.0, wsom = 0.0;
            for (int i = 0; i < W; ++i)
            {
                const int kk = s0 + i;
                if (kk < 0 || kk >= numSamples) continue;
                e += (double) hann[(size_t) i] * sig[kk] * sig[kk];
                wsom += hann[(size_t) i];
            }
            return wsom > 0.0 ? e / wsom : 0.0;
        };
        const int nStap = numSamples / a.hop + 2;
        std::vector<float> g ((size_t) nStap, 1.0f);
        constexpr double stil = 1.0e-9;   // ~ -90 dBFS: daaronder niets corrigeren
        for (int f = 0; f < nStap; ++f)
        {
            const double s = (double) f * hop;
            if (s >= numSamples) break;
            const double ep = energie (psola.data(), s);
            const double ex = energie (bronSig, tijd ? bron (s) : s);
            if (ep > stil && ex > stil)
                g[(size_t) f] = (float) std::clamp (std::sqrt (ex / ep), 0.25, 4.0);
        }
        // nog iets gladder (3 stapjes, in dB)
        std::vector<float> gg = g;
        for (int f = 1; f + 1 < nStap; ++f)
            gg[(size_t) f] = std::exp ((std::log (g[(size_t) f - 1]) + 2.0f * std::log (g[(size_t) f]) + std::log (g[(size_t) f + 1])) * 0.25f);
        for (int s = 0; s < numSamples; ++s)
        {
            const int f = s / a.hop;
            const float t = (float) (s - f * hop) / (float) hop;
            psola[(size_t) s] *= gg[(size_t) f] + t * (gg[(size_t) std::min (f + 1, nStap - 1)] - gg[(size_t) f]);
        }
    }

    // De ruis (adem, sisklanken) er onveranderd weer bij, op de plek waar hij na tijd-bewerking hoort.
    if (bronSig != x)
    {
        if (! tijd)
            for (int s = 0; s < numSamples; ++s) psola[(size_t) s] += x[s] - bronSig[s];
        else
        {
            // korrels van 23 ms ruis, elk gelezen op zijn bron-plek (ruis mag je zo rekken zonder gezoem)
            constexpr int L = 1024, stap = 256;
            std::vector<float> rw ((size_t) L);
            for (int i = 0; i < L; ++i) rw[(size_t) i] = 0.5f - 0.5f * (float) std::cos (2.0 * M_PI * (i + 0.5) / L);
            std::vector<float> ruis ((size_t) numSamples, 0.0f), rs ((size_t) numSamples, 0.0f);
            for (int c = -L / 2; c < numSamples + L / 2; c += stap)
            {
                const long b = std::lround (bron ((double) std::clamp (c, 0, numSamples - 1))) - (std::clamp (c, 0, numSamples - 1) - c);
                for (int i = 0; i < L; ++i)
                {
                    const int d = c - L / 2 + i;
                    if (d < 0 || d >= numSamples) continue;
                    const long q = b - L / 2 + i;
                    if (q >= 0 && q < numSamples) ruis[(size_t) d] += rw[(size_t) i] * (x[q] - bronSig[q]);
                    rs[(size_t) d] += rw[(size_t) i];
                }
            }
            for (int s = 0; s < numSamples; ++s) if (rs[(size_t) s] > 1e-6f) psola[(size_t) s] += ruis[(size_t) s] / rs[(size_t) s];
        }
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
    // Adem, ruis en sisklanken: waar de analyse geen duidelijke toon ziet, blijft het
    // origineel staan. Korrels knippen uit ruis klinkt korrelig en maakt adem "grof";
    // door die stukken ongemoeid te laten blijft de ademhaling natuurlijk. Op zuiver
    // gezongen frames (zekerheid ~1) verandert dit niets.
    // Binnen een noot (isVoiced) altijd verwerken: daar heeft de gebruiker om een
    // verschuiving gevraagd. Alleen echt ongehoorde frames (adem, ruis, sisklanken)
    // laten we staan.
    std::vector<float> vertrouwen ((size_t) nf, 1.0f);
    for (int i = 0; i < nf; ++i)
        vertrouwen[(size_t) i] = a.isVoiced (i)
                                     ? 1.0f
                                     : std::clamp ((a.frames[(size_t) i].confidence - 0.62f) / 0.20f, 0.0f, 1.0f);
    {
        const int h = std::max (1, (int) std::round (0.010 * a.sampleRate / a.hop));
        std::vector<float> z ((size_t) nf, 1.0f);
        for (int i = 0; i < nf; ++i)
        {
            double som = 0.0; int cnt = 0;
            for (int q = i - h; q <= i + h; ++q) if (q >= 0 && q < nf) { som += vertrouwen[(size_t) q]; ++cnt; }
            z[(size_t) i] = (float) (som / std::max (1, cnt));
        }
        vertrouwen.swap (z);
    }

    for (int s = 0; s < numSamples; ++s)
    {
        const double fpos = (double) s / a.hop;
        const int i0 = std::min ((int) fpos, nf - 1), i1 = std::min (i0 + 1, nf - 1);
        const float t = (float) (fpos - i0);
        float m = (1.0f - t) * mix[(size_t) i0] + t * mix[(size_t) i1];
        const double bpos = bron (s) / a.hop;
        const int j0 = std::clamp ((int) bpos, 0, nf - 1), j1 = std::min (j0 + 1, nf - 1);
        const float tj = (float) std::clamp (bpos - j0, 0.0, 1.0);
        m *= (1.0f - tj) * vertrouwen[(size_t) j0] + tj * vertrouwen[(size_t) j1];
        out[(size_t) s] = (1.0f - m) * x[s] + m * psola[(size_t) s];
    }
    pasVolumeToe (out);
    return out;
}

std::vector<float> herbemonster (const float* x, int n, double srIn, double srUit)
{
    if (n <= 0 || srIn <= 0.0 || srUit <= 0.0) return {};
    if (std::abs (srIn - srUit) < 1e-6) return std::vector<float> (x, x + n);
    const int m = (int) std::floor ((double) n * srUit / srIn);
    std::vector<float> y ((size_t) std::max (0, m));
    const double stap = srIn / srUit;
    // Laagdoorlaat net onder de laagste Nyquist van de twee (omlaag: anders aliasing;
    // omhoog: anders spiegelbeelden). Doorlaat tot ~20 kHz bij 44,1 kHz.
    const double fc = std::min (1.0, srUit / srIn) * 0.955;
    const auto& sinc = resampleTabel();
    for (int i = 0; i < m; ++i)
        y[(size_t) i] = sinc.lees (x, n, i * stap, fc);
    return y;
}

} // namespace pc
