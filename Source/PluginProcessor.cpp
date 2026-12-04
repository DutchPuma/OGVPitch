#include "PluginProcessor.h"
#include <future>
#include "PluginEditor.h"

namespace
{
int hopVoor (double sr) { return sr <= 50000.0 ? 256 : 512; }
const char* kMagic = "TVRM";
}

OGVPitchProcessor::OGVPitchProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      juce::Thread ("OGV Pitch analyse")
{
    startThread (juce::Thread::Priority::normal);
}

OGVPitchProcessor::~OGVPitchProcessor()
{
    stopThread (4000);
}

void OGVPitchProcessor::prepareToPlay (double sampleRate, int)
{
    currentSampleRate = sampleRate;
    voorbereid.store (true);
}

bool OGVPitchProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

bool OGVPitchProcessor::sampleRateKlopt() const
{
    return captureSampleRate <= 0.0 || std::abs (captureSampleRate - currentSampleRate) < 1.0;
}

// ===========================================================================
// Audio thread
// ===========================================================================
void OGVPitchProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    verwerk (buffer);
    if (fadeRest > 0) fadeRest -= buffer.getNumSamples();

    // Live pitch-grafiek: wat er UIT de plugin komt (dus ook de bewerkte zang bij afspelen)
    const int n = buffer.getNumSamples();
    const int numOut = juce::jmax (1, getTotalNumOutputChannels());
    int w = liveWrite.load (std::memory_order_relaxed);
    for (int i = 0; i < n; ++i)
    {
        float v = 0.0f;
        for (int ch = 0; ch < numOut && ch < buffer.getNumChannels(); ++ch) v += buffer.getSample (ch, i);
        liveRing[(size_t) w] = v / (float) numOut;
        w = (w + 1) % liveSize;
    }
    liveWrite.store (w, std::memory_order_release);
}

void OGVPitchProcessor::verwerk (juce::AudioBuffer<float>& buffer)
{
    const int n = buffer.getNumSamples();
    const int numIn = getTotalNumInputChannels();
    const int numOut = getTotalNumOutputChannels();

    for (int ch = numIn; ch < numOut; ++ch)
        buffer.clear (ch, 0, n);

    // Waar staat de transport?
    bool playing = false;
    juce::int64 t = 0;
    if (auto* ph = getPlayHead())
    {
        if (auto pos = ph->getPosition())
        {
            playing = pos->getIsPlaying();
            if (auto bpm = pos->getBpm()) hostBpm.store (*bpm);
            if (auto ts = pos->getTimeSignature()) maatTeller.store (juce::jlimit (1, 32, ts->numerator));
            if (auto ts = pos->getTimeInSamples())       t = *ts;
            else if (auto sec = pos->getTimeInSeconds()) t = (juce::int64) std::llround (*sec * currentSampleRate);
        }
    }
    // FL meldt soms heel even (een paar blokjes) "niet spelen", bijv. als een patroon in de
    // PAT-stand opnieuw begint. Zo'n hikje telt niet als stoppen. Een echte pauze (spatiebalk)
    // duurt altijd langer dan ~60 ms en wordt dus meteen als stop gezien: dan springt alles
    // terug naar het startpunt, en de volgende keer play begint daar ook weer.
    // Tijdens zo'n hikje loopt er niets door (geen geluid, geen positie).
    const bool echtSpelend = playing;
    if (playing) stilSamples = 0; else stilSamples += n;
    const juce::int64 hikje = juce::jmax ((juce::int64) (0.06 * currentSampleRate), (juce::int64) n * 3);
    playing = playing || (hostPlaying.load() && stilSamples < hikje);

    // Zoals FL: na stoppen springt de marker terug naar waar het afspelen begon
    if (! hostPlaying.load() && playing)
    {
        hostStartSample.store (t);
        startControle = 4;
        if (bronIsBestand.load())
        {
            // bestand: begint bij de marker van OGV Pitch (of aan het begin van de lus)
            if (heeftLus() && (previewPos.load() < lusBegin.load() || previewPos.load() >= lusEind.load()))
                previewPos.store (lusBegin.load());
            previewStartPos.store (previewPos.load());
        }
    }
    else if (echtSpelend && startControle > 0)
    {
        // FL geeft in het eerste blokje na play soms nog de oude positie door en springt daarna
        // pas naar de echte plek. Springt de positie vlak na de start, dan is dat het startpunt.
        if (std::abs (t - verwachteT) > (juce::int64) n)
            hostStartSample.store (t);
        --startControle;
    }
    if (echtSpelend) verwachteT = t + n;
    if (hostPlaying.load() && ! playing && ! previewBezig.load())
    {
        if (bronIsBestand.load())
            previewPos.store (previewStartPos.load());
        else
            previewPos.store (juce::jmax<juce::int64> (0, hostStartSample.load() - juce::jmax<juce::int64> (0, captureStart.load())));
    }
    hostPlaying.store (playing);
    if (echtSpelend) hostSample.store (t);   // bij stoppen bevriest de positie meteen
    kiesZang();

    auto mono = [&] (int i)
    {
        if (numIn <= 0) return 0.0f;
        if (numIn >= 2) return 0.5f * (buffer.getSample (0, i) + buffer.getSample (1, i));
        return buffer.getSample (0, i);
    };
    auto side = [&] (int i)
    {
        return numIn >= 2 ? 0.5f * (buffer.getSample (0, i) - buffer.getSample (1, i)) : 0.0f;
    };

    // Speelt FL? Dan stopt het afspelen in de plugin zelf, zodat er nooit twee dingen
    // tegelijk klinken.
    if (playing && previewBezig.exchange (false))
        previewPos.store (previewStartPos.load());

    // Afspelen in de plugin zelf
    if (previewBezig.load())
    {
        if (! speelZelf (buffer, numOut, n, true))
        {
            previewBezig.store (false);
            previewPos.store (previewStartPos.load());   // terug naar het startpunt
        }
        return;
    }

    // Ingesleept bestand + FL speelt (spatiebalk): het bestand speelt door vanaf de marker
    // in OGV Pitch. We tellen zelf door in plaats van FL's positie te volgen, zodat het
    // niet terugspringt als FL een patroon herhaalt (PAT-stand) of loopt.
    if (bronIsBestand.load())
    {
        if (! echtSpelend || ! sampleRateKlopt())
            return;   // FL staat stil (ook heel even): niet doorlopen
        speelZelf (buffer, numOut, n, false);   // aan het eind blijft hij staan (stilte)
        return;
    }

    // Opnemen
    if (armed.load())
    {
        if (echtSpelend && ! captureBuf.empty())
        {
            if (! captureGestart.load())
            {
                // Plek in de opname = plek in het nummer. Zo komt elk stuk dat je
                // afspeelt op de goede plek, ook als je halverwege begint.
                captureStart.store (0);
                captureBpm.store (hostBpm.load());
                captureGestart.store (true);
                status.store (Status::Opnemen);
            }

            const juce::int64 idx = t - captureStart.load();
            if (idx < analyseTot.load (std::memory_order_relaxed))
                terugGeschreven.store (true);   // eerder in het nummer: straks alles opnieuw meten
            const int cap = (int) captureBuf.size();
            const bool sideOk = captureS.size() == captureBuf.size();
            for (int i = 0; i < n; ++i)
            {
                const juce::int64 k = idx + i;
                if (k >= 0 && k < cap)
                {
                    captureBuf[(size_t) k] = mono (i);
                    if (sideOk)
                    {
                        const float s = side (i);
                        captureS[(size_t) k] = s;
                        if (s != 0.0f && ! heeftSide.load (std::memory_order_relaxed)) heeftSide.store (true);
                    }
                }
            }
            // welke stukken zijn opgenomen: blokjes van 256 die helemaal binnen één
            // aaneengesloten stuk opname vallen (werkt ook als FL kleine audioblokken gebruikt)
            if (idx != dekTot) dekVan = idx;   // nieuw stuk (FL sprong ergens anders heen)
            dekTot = idx + n;
            for (juce::int64 b = juce::jmax ((juce::jmax<juce::int64> (0, dekVan) + dekBlok - 1) / dekBlok, idx / dekBlok);
                 (b + 1) * dekBlok <= dekTot; ++b)
                if (b >= 0 && (size_t) b < gedekt.size()) gedekt[(size_t) b] = 1;

            const int nieuweLengte = (int) juce::jlimit<juce::int64> (0, cap, idx + n);
            if (nieuweLengte > capturedLength.load())
                capturedLength.store (nieuweLengte, std::memory_order_release);

            if (idx + n >= cap)   // buffer vol
            {
                armed.store (false);
                finishRequested.store (true);
                status.store (Status::Analyseren);
            }
        }
        else if (! playing && captureGestart.load())
        {
            // transport gestopt: opname klaar
            armed.store (false);
            finishRequested.store (true);
            status.store (Status::Analyseren);
        }
        return;   // tijdens opnemen gewoon het origineel doorlaten
    }

    // Afspelen van de bewerkte versie
    if (! echtSpelend || ! sampleRateKlopt())
        return;

    const Zang* r = speelZang.get();
    if (r == nullptr || r->size() == 0)
        return;

    const juce::int64 idx = t - captureStart.load();
    const int len = r->size();
    if (idx + n <= 0 || idx >= len)
        return;

    for (int i = 0; i < n; ++i)
    {
        const juce::int64 k = idx + i;
        if (k < 0 || k >= len) continue;
        if (! isGedekt (k)) continue;   // nooit opgenomen: gewoon doorlaten wat er binnenkomt
        float l, rr;
        leesZang (k, i, l, rr);
        if (numOut >= 2) { buffer.setSample (0, i, l); buffer.setSample (1, i, rr); }
        else if (numOut == 1) buffer.setSample (0, i, 0.5f * (l + rr));
    }
}

// ===========================================================================
// Bediening vanuit het scherm
// ===========================================================================
void OGVPitchProcessor::resetCapture()
{
    lusBegin.store (0);
    lusEind.store (0);
    capturedLength.store (0);
    captureStart.store (-1);
    captureGestart.store (false);
    finishRequested.store (false);
    renderRequested.store (false);
    std::atomic_store (&rendered, std::shared_ptr<const Zang>());
    heeftSide.store (false);

    const juce::ScopedLock sl (modelLock);
    analysis = {};
    notes.clear();
    targetMidi.clear();
    undoStack.clear();
    redoStack.clear();
    ++modelVersion;
}

void OGVPitchProcessor::maakAnalyserKlaar()
{
    analyser = std::make_unique<pc::Analyser> (captureSampleRate, hopVoor (captureSampleRate));
    const juce::ScopedLock sl (modelLock);
    analysis = analyser->result;
}

void OGVPitchProcessor::startOpname()
{
    previewBezig.store (false);
    bronIsBestand.store (false);
    bestandsnaam.clear();
    autoUit.store (false);
    geenZangGehoord.store (false);
    armed.store (false);
    const juce::ScopedLock wl (workLock);
    armIntern();
}

// Klaarzetten om mee te luisteren (workLock moet vastgehouden worden)
void OGVPitchProcessor::armIntern()
{
    armed.store (false);
    resetCapture();
    terugGeschreven.store (false);
    analyseTot.store (0);
    captureSampleRate = currentSampleRate;

    const auto nodig = (size_t) (maxOpnameSeconden * captureSampleRate);
    if (captureBuf.size() != nodig)
        captureBuf.assign (nodig, 0.0f);
    else
        std::fill (captureBuf.begin(), captureBuf.end(), 0.0f);
    // stereo ingang: ook het side-kanaal bewaren (anders wordt alles mono)
    if (getTotalNumInputChannels() >= 2)
    {
        if (captureS.size() != nodig) captureS.assign (nodig, 0.0f);
        else std::fill (captureS.begin(), captureS.end(), 0.0f);
    }
    else
        std::vector<float>().swap (captureS);
    gedekt.assign (nodig / dekBlok + 1, 0);
    dekVan = 0; dekTot = -1;

    maakAnalyserKlaar();
    status.store (Status::KlaarOmOpTeNemen);
    armed.store (true);
}

void OGVPitchProcessor::stopOpname()
{
    if (! armed.exchange (false))
        return;

    if (capturedLength.load() > 0)
    {
        finishRequested.store (true);
        status.store (Status::Analyseren);
    }
    else
    {
        autoUit.store (true);   // bewust gestopt: niet meteen weer vanzelf meeluisteren
        status.store (Status::Leeg);
    }
}

void OGVPitchProcessor::wisAlles()
{
    autoUit.store (false);
    geenZangGehoord.store (false);
    previewBezig.store (false);
    bronIsBestand.store (false);
    bestandsnaam.clear();
    armed.store (false);
    const juce::ScopedLock wl (workLock);
    resetCapture();
    analyser.reset();
    status.store (Status::Leeg);
}

void OGVPitchProcessor::vraagRender()
{
    renderRequested.store (true);
}

void OGVPitchProcessor::bewaarVoorUndo()
{
    const juce::ScopedLock sl (modelLock);
    undoStack.push_back (notes);
    if (undoStack.size() > 200) undoStack.erase (undoStack.begin());
    redoStack.clear();
}

bool OGVPitchProcessor::undo()
{
    {
        const juce::ScopedLock sl (modelLock);
        if (undoStack.empty()) return false;
        redoStack.push_back (notes);
        notes = undoStack.back();
        undoStack.pop_back();
        ++modelVersion;
    }
    vraagRender();
    return true;
}

bool OGVPitchProcessor::redo()
{
    {
        const juce::ScopedLock sl (modelLock);
        if (redoStack.empty()) return false;
        undoStack.push_back (notes);
        notes = redoStack.back();
        redoStack.pop_back();
        ++modelVersion;
    }
    vraagRender();
    return true;
}

float OGVPitchProcessor::dichtstbijzijndeToon (float midi) const
{
    // "Vastklikken aan toonsoort" uit: gewoon elke halve toon
    return pc::naarSchaal (midi, grondtoon.load(), snapNaarSchaal.load() ? schaal.load() : 0);
}

double OGVPitchProcessor::getPlayheadSeconds() const
{
    if (captureSampleRate <= 0.0) return -1.0;
    // speelt de plugin zelf: die positie; speelt FL: FL volgen; anders de eigen positiemarker
    if (previewBezig.load())
        return (double) previewPos.load() / captureSampleRate;
    if (! hostPlaying.load() || bronIsBestand.load())
        return (double) previewPos.load() / captureSampleRate;
    return (double) (hostSample.load() - juce::jmax<juce::int64> (0, captureStart.load())) / captureSampleRate;
}

void OGVPitchProcessor::kopieerLiveAudio (float* dest, int num) const
{
    num = juce::jmin (num, liveSize);
    const int w = liveWrite.load (std::memory_order_acquire);
    for (int i = 0; i < num; ++i)
        dest[i] = liveRing[(size_t) ((w - num + i + liveSize) % liveSize)];
}

// ===========================================================================
// Achtergrondthread
// ===========================================================================
void OGVPitchProcessor::run()
{
    std::shared_ptr<const Zang> vorigeRender;

    while (! threadShouldExit())
    {
        wait (20);
        std::atomic_store (&afval, std::shared_ptr<const Zang>());   // oude versies hier opruimen
        const juce::ScopedLock wl (workLock);

        // Na het openen van een project: alles opnieuw meten, bewerkingen terugzetten
        if (herstelNaLaden.exchange (false))
        {
            maakAnalyserKlaar();
            analyser->process (captureBuf.data(), capturedLength.load(), true);
            {
                const juce::ScopedLock sl (modelLock);
                analysis = analyser->result;
                notes.clear();
                for (auto nt : notesNaLaden)
                    if (nt.startFrame >= 0 && nt.endFrame <= (int) analysis.frames.size() && nt.endFrame > nt.startFrame)
                        notes.push_back (nt);
                ++modelVersion;
            }
            notesNaLaden.clear();
            renderRequested.store (true);
        }

        // Automatisch meeluisteren: is OGV Pitch leeg, dan staat hij vanzelf klaar.
        // Druk in FL op play en hij neemt op; druk op stop en de noten verschijnen.
        {
            const auto st = status.load();
            const bool leeg = st == Status::Leeg && ! armed.load() && ! bronIsBestand.load()
                              && ! autoUit.load() && ! herstelNaLaden.load() && ! finishRequested.load();
            const bool verkeerdeRate = st == Status::KlaarOmOpTeNemen && armed.load() && capturedLength.load() == 0
                                       && std::abs (captureSampleRate - currentSampleRate) > 1.0;
            if (voorbereid.load() && (leeg || verkeerdeRate))
                armIntern();
        }

        // Tijdens het opnemen: alvast meten wat er binnen is
        if (analyser != nullptr && armed.load())
        {
            const int len = capturedLength.load (std::memory_order_acquire);
            if (len > 0 && analyser->process (captureBuf.data(), len, false) > 0)
            {
                analyseTot.store ((juce::int64) analyser->result.frames.size() * analyser->result.hop);
                const juce::ScopedLock sl (modelLock);
                analysis = analyser->result;
                ++modelVersion;
            }
        }

        // Opname klaar: laatste stuk meten en noten maken
        if (finishRequested.exchange (false))
        {
            if (analyser == nullptr) maakAnalyserKlaar();
            fase.store (1);
            // is er een stuk eerder in het nummer bijgekomen? dan alles opnieuw meten
            if (terugGeschreven.exchange (false))
                maakAnalyserKlaar();
            analyser->process (captureBuf.data(), capturedLength.load(), true);
            auto nieuweNoten = pc::segmenteer (analyser->result);

            if (nieuweNoten.empty() && ! bronIsBestand.load())
            {
                // niets gehoord (verkeerde mixer-track?): opnieuw klaarzetten en het melden
                geenZangGehoord.store (true);
                status.store (Status::Leeg);
                continue;
            }
            geenZangGehoord.store (false);
            {
                const juce::ScopedLock sl (modelLock);
                analysis = analyser->result;
                notes = std::move (nieuweNoten);
                targetMidi.clear();
                undoStack.clear();
                redoStack.clear();
                ++modelVersion;
            }
            renderRequested.store (true);
        }

        // Bewerking: nieuwe audio uitrekenen
        if (renderRequested.exchange (false))
        {
            fase.store (2);
            pc::Analysis a;
            std::vector<pc::Note> nn;
            {
                const juce::ScopedLock sl (modelLock);
                a = analysis;
                nn = notes;
            }
            const int len = capturedLength.load();
            if (a.frames.empty() || len <= 0)
            {
                fase.store (0);
                continue;
            }

            std::vector<float> ratio, formant, tgt, volume;
            pc::bouwCorrectie (a, nn, ratio, &formant, &tgt, &volume);
            const auto kaart = pc::bouwTijdKaart (nn, (int) a.frames.size());
            auto zang = std::make_shared<Zang>();
            // mid en side tegelijk uitrekenen (twee kernen): de side gebruikt dezelfde pitch-markers
            // als mid, dus links en rechts blijven precies in fase
            std::future<std::vector<float>> sideKlaar;
            if (heeftSide.load() && (int) captureS.size() >= len)
            {
                // Bijna-mono (side meer dan 30 dB zachter dan mid): adem/toon-scheiding op de side
                // levert niets hoorbaars op en kost wel rekentijd.
                double em = 0.0, es = 0.0;
                for (int i = 0; i < len; i += 4) { em += (double) captureBuf[(size_t) i] * captureBuf[(size_t) i]; es += (double) captureS[(size_t) i] * captureS[(size_t) i]; }
                const bool sideTelt = es > em * 1.0e-3;
                sideKlaar = std::async (std::launch::async, [this, len, &a, &ratio, &formant, &kaart, &volume, sideTelt]
                {
                    return pc::render (captureS.data(), len, a, ratio, &formant, &kaart, &volume, captureBuf.data(), &scheidingS, sideTelt);
                });
            }
            zang->m = pc::render (captureBuf.data(), len, a, ratio, &formant, &kaart, &volume, nullptr, &scheidingM);
            if (sideKlaar.valid()) zang->s = sideKlaar.get();

            // de oude versie hier opruimen (niet op de audio thread)
            vorigeRender = std::atomic_exchange (&rendered, std::shared_ptr<const Zang> (std::move (zang)));
            {
                const juce::ScopedLock sl (modelLock);
                targetMidi = std::move (tgt);
                ++modelVersion;
            }
            if (! armed.load() || bronIsBestand.load())
            {
                armed.store (false);
                status.store (Status::Klaar);
            }
        }
        fase.store (0);

        // Vangnet: staat er "Noten zoeken..." terwijl er niets meer te doen is, dan
        // nooit zo laten hangen (anders blijven alle knoppen grijs).
        if (status.load() == Status::Analyseren && ! armed.load() && ! finishRequested.load()
            && ! renderRequested.load() && ! herstelNaLaden.load())
        {
            bool heeftNoten;
            { const juce::ScopedLock sl (modelLock); heeftNoten = ! notes.empty(); }
            if (heeftNoten && std::atomic_load (&rendered) == nullptr)
                renderRequested.store (true);              // noten zijn er, audio nog niet: uitrekenen
            else if (heeftNoten)
                status.store (Status::Klaar);
            else if (capturedLength.load() > 0)
                finishRequested.store (true);              // audio is er, noten nog niet: meten
            else
                status.store (Status::Leeg);
        }
    }
}

// ===========================================================================
// Opslaan in het FL-project
// ===========================================================================
void OGVPitchProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const juce::ScopedLock wl (workLock);

    // De namen "TVRM" en "Toonvorm" in het opgeslagen project blijven bewust zo:
    // dan openen projecten van vóór de naamswijziging nog gewoon.
    juce::XmlElement xml ("Toonvorm");
    xml.setAttribute ("versie", 1);
    xml.setAttribute ("grondtoon", grondtoon.load());
    xml.setAttribute ("schaal", schaal.load());
    xml.setAttribute ("snapschaal", snapNaarSchaal.load());

    const int len = armed.load() ? 0 : capturedLength.load();
    xml.setAttribute ("sr", captureSampleRate);
    xml.setAttribute ("start", juce::String (captureStart.load()));
    xml.setAttribute ("len", len);
    xml.setAttribute ("bpm", captureBpm.load());
    xml.setAttribute ("ew", editorBreedte.load());
    xml.setAttribute ("eh", editorHoogte.load());
    xml.setAttribute ("bestand", bronIsBestand.load());
    xml.setAttribute ("naam", bestandsnaam);
    xml.setAttribute ("pad", bestandPad.getFullPathName());
    xml.setAttribute ("kanalen", origKanalen);
    xml.setAttribute ("origsr", origSampleRate);

    // FLAC kan niet boven 0 dBFS: is de zang harder, dan zachter opslaan en bij openen terugzetten
    const bool side = heeftSide.load() && (int) captureS.size() >= len;
    float piek = 0.0f;
    for (int i = 0; i < len; ++i)
    {
        piek = juce::jmax (piek, std::abs (captureBuf[(size_t) i]));
        if (side) piek = juce::jmax (piek, std::abs (captureS[(size_t) i]));
    }
    const float opslagNiveau = piek > 0.999f ? 0.999f / piek : 1.0f;
    xml.setAttribute ("niveau", (double) opslagNiveau);
    xml.setAttribute ("side", side);

    // welke stukken zijn opgenomen (bits, als tekst)
    if (! gedekt.empty() && len > 0)
    {
        const size_t nb = juce::jmin (gedekt.size(), (size_t) len / dekBlok + 1);
        juce::MemoryBlock bits ((nb + 7) / 8, true);
        for (size_t b = 0; b < nb; ++b)
            if (gedekt[b]) static_cast<juce::uint8*> (bits.getData())[b / 8] |= (juce::uint8) (1u << (b % 8));
        xml.setAttribute ("gedekt", bits.toBase64Encoding());
    }

    {
        const juce::ScopedLock sl (modelLock);
        auto* nx = xml.createNewChildElement ("Noten");
        for (const auto& nt : notes)
        {
            auto* e = nx->createNewChildElement ("N");
            e->setAttribute ("s", nt.startFrame);
            e->setAttribute ("e", nt.endFrame);
            e->setAttribute ("d", nt.detected);
            e->setAttribute ("sh", nt.shift);
            e->setAttribute ("dr", nt.drift);
            e->setAttribute ("fo", nt.formant);
            e->setAttribute ("ov", nt.overgang);
            e->setAttribute ("os", nt.outStart);
            e->setAttribute ("oe", nt.outEnd);
            e->setAttribute ("vb", nt.vibrato);
            e->setAttribute ("st", nt.gedempt);
            if (nt.gain != 0.0f)    e->setAttribute ("gn", nt.gain);
            if (nt.fadeIn > 0.0f)   e->setAttribute ("fi", nt.fadeIn);
            if (nt.fadeOut > 0.0f)  e->setAttribute ("fu", nt.fadeOut);
        }
    }

    juce::MemoryOutputStream out (destData, false);
    out.write (kMagic, 4);
    out.writeString (xml.toString());

    // De opgenomen zang, verliesvrij ingepakt als FLAC
    juce::MemoryBlock flac;
    if (len > 0 && captureSampleRate > 0.0)
    {
        std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::MemoryOutputStream> (flac, false);
        juce::FlacAudioFormat fmt;
        auto writer = fmt.createWriterFor (os, juce::AudioFormatWriterOptions{}
                                                   .withSampleRate (captureSampleRate)
                                                   .withNumChannels (side ? 2 : 1)
                                                   .withBitsPerSample (24));
        if (writer != nullptr)
        {
            // in stukjes, met het opslagniveau erop (FLAC kapt alles boven 0 dBFS af)
            constexpr int stuk = 16384;
            juce::AudioBuffer<float> tmp (side ? 2 : 1, stuk);
            for (int pos = 0; pos < len; pos += stuk)
            {
                const int k = juce::jmin (stuk, len - pos);
                for (int i = 0; i < k; ++i)
                {
                    tmp.setSample (0, i, captureBuf[(size_t) (pos + i)] * opslagNiveau);
                    if (side) tmp.setSample (1, i, captureS[(size_t) (pos + i)] * opslagNiveau);
                }
                writer->writeFromAudioSampleBuffer (tmp, 0, k);
            }
        }
    }
    out.writeInt64 ((juce::int64) flac.getSize());
    out.write (flac.getData(), flac.getSize());
}

void OGVPitchProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    juce::MemoryInputStream in (data, (size_t) sizeInBytes, false);
    char magic[4] = {};
    if (in.read (magic, 4) != 4 || std::memcmp (magic, kMagic, 4) != 0)
        return;

    auto xml = juce::parseXML (in.readString());
    if (xml == nullptr || ! xml->hasTagName ("Toonvorm"))
        return;

    armed.store (false);
    const juce::ScopedLock wl (workLock);
    resetCapture();

    grondtoon.store (xml->getIntAttribute ("grondtoon", 0));
    schaal.store (xml->getIntAttribute ("schaal", 0));
    snapNaarSchaal.store (xml->getBoolAttribute ("snapschaal", true));

    captureBpm.store (xml->getDoubleAttribute ("bpm", 120.0));
    editorBreedte.store (xml->getIntAttribute ("ew", editorBreedte.load()));
    editorHoogte.store (xml->getIntAttribute ("eh", editorHoogte.load()));
    previewBezig.store (false);
    previewPos.store (0);
    bronIsBestand.store (xml->getBoolAttribute ("bestand", false));
    bestandsnaam = xml->getStringAttribute ("naam");
    bestandPad = juce::File::isAbsolutePath (xml->getStringAttribute ("pad")) ? juce::File (xml->getStringAttribute ("pad")) : juce::File();
    origKanalen = juce::jlimit (1, 2, xml->getIntAttribute ("kanalen", 1));
    const int len = xml->getIntAttribute ("len", 0);
    const double sr = xml->getDoubleAttribute ("sr", 0.0);

    notesNaLaden.clear();
    if (auto* nx = xml->getChildByName ("Noten"))
    {
        for (auto* e : nx->getChildIterator())
        {
            pc::Note nt;
            nt.startFrame = e->getIntAttribute ("s");
            nt.endFrame = e->getIntAttribute ("e");
            nt.detected = (float) e->getDoubleAttribute ("d");
            nt.shift = (float) e->getDoubleAttribute ("sh");
            nt.drift = (float) e->getDoubleAttribute ("dr");
            nt.formant = (float) e->getDoubleAttribute ("fo", 0.0);
            nt.overgang = (float) e->getDoubleAttribute ("ov", 0.0);
            nt.outStart = e->getDoubleAttribute ("os", nt.startFrame);
            nt.outEnd = e->getDoubleAttribute ("oe", nt.endFrame);
            nt.vibrato = (float) e->getDoubleAttribute ("vb", 1.0);
            nt.gedempt = e->getBoolAttribute ("st", false);
            nt.gain = (float) e->getDoubleAttribute ("gn", 0.0);
            nt.fadeIn = (float) e->getDoubleAttribute ("fi", 0.0);
            nt.fadeOut = (float) e->getDoubleAttribute ("fu", 0.0);
            notesNaLaden.push_back (nt);
        }
    }

    const auto flacSize = in.readInt64();
    if (len <= 0 || sr <= 0.0 || flacSize <= 0 || flacSize > in.getNumBytesRemaining())
    {
        status.store (Status::Leeg);
        return;
    }

    juce::MemoryBlock flac ((size_t) flacSize);
    in.read (flac.getData(), (int) flacSize);

    juce::FlacAudioFormat fmt;
    std::unique_ptr<juce::AudioFormatReader> reader (
        fmt.createReaderFor (new juce::MemoryInputStream (flac, true), true));
    if (reader == nullptr)
    {
        status.store (Status::Leeg);
        return;
    }

    captureSampleRate = sr;
    origSampleRate = xml->getDoubleAttribute ("origsr", sr);
    const auto nodig = (size_t) juce::jmax ((double) len, maxOpnameSeconden * sr);
    if (captureBuf.size() != nodig)
        captureBuf.assign (nodig, 0.0f);

    const bool side = xml->getBoolAttribute ("side", false) && reader->numChannels >= 2;
    const float terug = 1.0f / (float) juce::jlimit (1.0e-6, 1.0, xml->getDoubleAttribute ("niveau", 1.0));
    juce::AudioBuffer<float> tmp (side ? 2 : 1, len);
    reader->read (&tmp, 0, len, 0, true, side);
    for (int i = 0; i < len; ++i) captureBuf[(size_t) i] = tmp.getSample (0, i) * terug;
    if (side)
    {
        captureS.assign (nodig, 0.0f);
        for (int i = 0; i < len; ++i) captureS[(size_t) i] = tmp.getSample (1, i) * terug;
    }
    else
        std::vector<float>().swap (captureS);
    heeftSide.store (side);

    // welke stukken zijn opgenomen
    std::vector<juce::uint8>().swap (gedekt);
    if (xml->hasAttribute ("gedekt"))
    {
        juce::MemoryBlock bits;
        if (bits.fromBase64Encoding (xml->getStringAttribute ("gedekt")))
        {
            gedekt.assign (nodig / dekBlok + 1, 0);
            for (size_t b = 0; b < gedekt.size() && b / 8 < bits.getSize(); ++b)
                gedekt[b] = (static_cast<const juce::uint8*> (bits.getData())[b / 8] >> (b % 8)) & 1u;
        }
    }

    captureStart.store (xml->getStringAttribute ("start").getLargeIntValue());
    capturedLength.store (len);
    status.store (Status::Analyseren);
    herstelNaLaden.store (true);
}

// ===========================================================================
// Bestand inladen, afspelen in de plugin, audio exporteren
// ===========================================================================
bool OGVPitchProcessor::laadBestand (const juce::File& bestand, juce::String& fout)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (bestand));
    if (reader == nullptr)
    {
        fout = "Dit bestand kan OGV Pitch niet openen. Probeer een WAV, AIFF, MP3 of FLAC.";
        return false;
    }

    const double srIn = reader->sampleRate;
    const auto maxIn = (juce::int64) (maxOpnameSeconden * srIn);
    const int lenIn = (int) juce::jmin (reader->lengthInSamples, maxIn);
    if (lenIn <= 0 || srIn <= 0.0)
    {
        fout = "Dit bestand is leeg.";
        return false;
    }

    // inlezen: mid (= mono, ook voor de pitch-meting) en bij stereo ook side
    const int nch = (int) juce::jmax (1u, reader->numChannels);
    juce::AudioBuffer<float> buf (nch, lenIn);
    reader->read (&buf, 0, lenIn, 0, true, true);
    std::vector<float> mid ((size_t) lenIn, 0.0f), zij;
    if (nch >= 2)
    {
        const float* l = buf.getReadPointer (0);
        const float* r = buf.getReadPointer (1);
        zij.resize ((size_t) lenIn);
        bool echtStereo = false;
        for (int i = 0; i < lenIn; ++i)
        {
            mid[(size_t) i] = 0.5f * (l[i] + r[i]);
            zij[(size_t) i] = 0.5f * (l[i] - r[i]);
            if (zij[(size_t) i] != 0.0f) echtStereo = true;
        }
        if (! echtStereo) std::vector<float>().swap (zij);   // twee gelijke kanalen = mono
    }
    else
        std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + lenIn, mid.begin());

    // naar de sample rate van FL omzetten, zodat het op de juiste snelheid afspeelt
    // (band-begrensd: geen aliasing en geen doffe hoogte)
    const double srUit = currentSampleRate;
    if (std::abs (srIn - srUit) >= 1.0)
    {
        mid = pc::herbemonster (mid.data(), lenIn, srIn, srUit);
        if (! zij.empty()) zij = pc::herbemonster (zij.data(), lenIn, srIn, srUit);
    }
    std::vector<float> audio = std::move (mid);

    previewBezig.store (false);
    armed.store (false);
    const juce::ScopedLock wl (workLock);
    resetCapture();

    captureSampleRate = srUit;
    origSampleRate = srIn;
    captureBuf = std::move (audio);
    captureS = std::move (zij);
    heeftSide.store (! captureS.empty());
    std::vector<juce::uint8>().swap (gedekt);   // bestand: alles telt
    capturedLength.store ((int) captureBuf.size());
    captureStart.store (-1);
    captureBpm.store (hostBpm.load());
    previewPos.store (0);
    bronIsBestand.store (true);
    geenZangGehoord.store (false);
    bestandsnaam = bestand.getFileNameWithoutExtension();
    bestandPad = bestand;
    origKanalen = juce::jlimit (1, 2, nch);

    maakAnalyserKlaar();
    finishRequested.store (true);   // de achtergrondthread meet en maakt de noten
    status.store (Status::Analyseren);
    return true;
}

// Audio thread: pak de nieuwste versie. Is er een nieuwe binnengekomen, dan vloeien we
// ~12 ms over van de oude naar de nieuwe (anders tikt het als je tijdens het afspelen bewerkt).
const OGVPitchProcessor::Zang* OGVPitchProcessor::kiesZang()
{
    for (auto& w : wachtOpAfval)   // wat nog wachtte: nu proberen af te geven
        if (w != nullptr && std::atomic_load (&afval) == nullptr)
            std::atomic_store (&afval, std::move (w));

    auto nu = std::atomic_load (&rendered);
    if (nu != speelZang)
    {
        if (fadeVan == nullptr && speelZang != nullptr && nu != nullptr)
        {
            fadeVan = std::move (speelZang);
            fadeRest = fadeLen;
        }
        else
            weggooien (speelZang);
        speelZang = std::move (nu);
    }
    if (fadeVan != nullptr && fadeRest <= 0)
        weggooien (fadeVan);
    return speelZang.get();
}

// Een oude versie loslaten zonder hem op de audio thread vrij te geven (dat kan ms duren):
// hij gaat naar 'afval', en de achtergrondthread ruimt hem op.
void OGVPitchProcessor::weggooien (std::shared_ptr<const Zang>& z)
{
    if (z == nullptr) return;
    if (std::atomic_load (&afval) == nullptr)
    {
        std::atomic_store (&afval, std::move (z));
        return;
    }
    for (auto& w : wachtOpAfval)   // afval nog vol: even bewaren
        if (w == nullptr) { w = std::move (z); return; }
    z.reset();   // (zou niet moeten gebeuren: dan toch maar hier)
}

bool OGVPitchProcessor::speelZelf (juce::AudioBuffer<float>& buffer, int numOut, int n, bool stopAanEind)
{
    const Zang* r = speelZang.get();
    const bool heeftRender = r != nullptr && r->size() > 0;
    const juce::int64 len = heeftRender ? (juce::int64) r->size() : capturedLength.load();
    const bool side = ! heeftRender && heeftSide.load() && (juce::int64) captureS.size() >= len;
    const juce::int64 lb = juce::jlimit<juce::int64> (0, len, lusBegin.load());
    const juce::int64 le = juce::jlimit<juce::int64> (0, len, lusEind.load());
    const bool lus = le - lb > 64;

    const juce::int64 start = previewPos.load();
    juce::int64 p = start;
    for (int i = 0; i < n; ++i)
    {
        if (lus && p >= le) p = lb;   // einde van de lus: terug naar het begin ervan
        float l = 0.0f, rr = 0.0f;
        if (p >= 0 && p < len)
        {
            if (heeftRender) leesZang (p, i, l, rr);
            else
            {
                const float m = captureBuf[(size_t) p], s = side ? captureS[(size_t) p] : 0.0f;
                l = m + s; rr = m - s;
            }
        }
        if (numOut >= 2) { buffer.setSample (0, i, l); buffer.setSample (1, i, rr); for (int ch = 2; ch < numOut; ++ch) buffer.setSample (ch, i, 0.0f); }
        else if (numOut == 1) buffer.setSample (0, i, 0.5f * (l + rr));
        ++p;
    }
    if (lus && p >= le) p = lb;
    juce::int64 verwacht = start;   // is er intussen in de lineaal geklikt? dan geldt die plek
    const bool nietVerzet = previewPos.compare_exchange_strong (verwacht, juce::jmin (len, p));
    return ! (stopAanEind && nietVerzet && ! lus && p >= len);
}

void OGVPitchProcessor::zetLus (double beginSec, double eindSec)
{
    if (captureSampleRate <= 0.0 || eindSec - beginSec < 0.01)
    {
        lusBegin.store (0);
        lusEind.store (0);
        return;
    }
    const auto len = (juce::int64) capturedLength.load();
    lusBegin.store (juce::jlimit<juce::int64> (0, len, (juce::int64) (beginSec * captureSampleRate)));
    lusEind.store (juce::jlimit<juce::int64> (0, len, (juce::int64) (eindSec * captureSampleRate)));
}

void OGVPitchProcessor::startAfspelen()
{
    if (capturedLength.load() <= 0 || armed.load()) return;
    if (previewPos.load() >= capturedLength.load()) previewPos.store (0);
    // lus: staat de marker buiten het gehighlighte stuk, dan begint hij aan het begin ervan
    if (heeftLus() && (previewPos.load() < lusBegin.load() || previewPos.load() >= lusEind.load()))
        previewPos.store (lusBegin.load());
    previewStartPos.store (previewPos.load());
    previewBezig.store (true);
}

void OGVPitchProcessor::stopAfspelen()
{
    if (! previewBezig.exchange (false)) return;
    previewPos.store (previewStartPos.load());   // zoals FL: terug naar waar je op play drukte
}

void OGVPitchProcessor::zetAfspeelPositie (double seconden)
{
    if (captureSampleRate <= 0.0) return;
    const auto p = juce::jlimit<juce::int64> (0, capturedLength.load(), (juce::int64) (seconden * captureSampleRate));
    previewPos.store (p);
    // klik je tijdens het afspelen ergens anders, dan wordt dat ook het punt waar hij na stoppen
    // naar terugspringt (zoals in FL)
    if (previewBezig.load() || (hostPlaying.load() && bronIsBestand.load()))
        previewStartPos.store (p);
}

bool OGVPitchProcessor::slaOpInOrigineel (juce::String& melding)
{
    if (! bronIsBestand.load() || ! bestandPad.existsAsFile())
    {
        melding = "Er is geen bestand geopend om in op te slaan. Gebruik de knop Audio.";
        return false;
    }
    auto z = std::atomic_load (&rendered);
    const int len = capturedLength.load();
    if (z == nullptr || z->size() < len || len <= 0)
    {
        melding = "Even wachten: OGV Pitch is nog bezig met rekenen.";
        return false;
    }

    // Links/rechts, terug naar de sample rate van het origineel (zo verandert er voor FL niets
    // aan het bestand behalve de bewerkingen)
    std::vector<float> l, r;
    bool stereo = false;
    if (! maakKanalen (0, len, l, r, stereo))
    {
        melding = "Er is niets om op te slaan.";
        return false;
    }
    double srDoel = captureSampleRate;
    if (origSampleRate > 0.0 && std::abs (origSampleRate - captureSampleRate) >= 1.0)
    {
        l = pc::herbemonster (l.data(), (int) l.size(), captureSampleRate, origSampleRate);
        if (stereo) r = pc::herbemonster (r.data(), (int) r.size(), captureSampleRate, origSampleRate);
        srDoel = origSampleRate;
    }
    const int kanalen = juce::jmax (stereo ? 2 : 1, origKanalen);
    float piek = 0.0f;
    for (float v : l) piek = juce::jmax (piek, std::abs (v));
    for (float v : r) piek = juce::jmax (piek, std::abs (v));

    const bool wav = bestandPad.hasFileExtension ("wav");
    const bool aiff = bestandPad.hasFileExtension ("aif;aiff");
    juce::File doel = bestandPad;

    if (wav || aiff)
    {
        // reservekopie, maar alleen de eerste keer (anders overschrijf je het echte origineel)
        auto kopie = bestandPad.getSiblingFile (bestandPad.getFileNameWithoutExtension() + " (origineel)"
                                                + bestandPad.getFileExtension());
        if (! kopie.existsAsFile() && ! bestandPad.copyFileTo (kopie))
        {
            melding = "Kon geen reservekopie maken. Er is niets overschreven.";
            return false;
        }
    }
    else
    {
        doel = bestandPad.getSiblingFile (bestandPad.getFileNameWithoutExtension() + " (OGV Pitch).wav");
    }

    // eerst naar een tijdelijk bestand schrijven, dan pas vervangen
    auto tijdelijk = doel.getSiblingFile (doel.getFileNameWithoutExtension() + ".ogvpitch-tmp");
    tijdelijk.deleteFile();
    {
        std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (tijdelijk);
        if (! static_cast<juce::FileOutputStream*> (os.get())->openedOk())
        {
            melding = "Kon niet schrijven in " + doel.getParentDirectory().getFullPathName();
            return false;
        }
        std::unique_ptr<juce::AudioFormat> fmt;
        if (aiff) fmt = std::make_unique<juce::AiffAudioFormat>();
        else      fmt = std::make_unique<juce::WavAudioFormat>();
        // boven 0 dB: WAV als 32-bit float (wordt niet afgekapt); anders 24 bit zoals gewoonlijk
        auto opties = juce::AudioFormatWriterOptions{}.withSampleRate (srDoel).withNumChannels (kanalen).withBitsPerSample (24);
        if (piek > 1.0f && ! aiff)
            opties = opties.withBitsPerSample (32).withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
        auto writer = fmt->createWriterFor (os, opties);
        if (writer == nullptr)
        {
            melding = "Kon het bestand niet maken.";
            return false;
        }
        const float* ch[] = { l.data(), stereo ? r.data() : l.data() };
        writer->writeFromFloatArrays (ch, kanalen, (int) l.size());
    }
    if (! tijdelijk.moveFileTo (doel))
    {
        tijdelijk.deleteFile();
        melding = "Kon het bestand niet vervangen.";
        return false;
    }

    if (doel == bestandPad)
        melding = "Opgeslagen in " + doel.getFileName()
                + ". In FL Studio: klik met rechts op het geluid in de kanaalinstellingen en kies Reload, "
                  "of laad het bestand opnieuw. Het origineel staat ernaast als \"(origineel)\".";
    else
        melding = "Opgeslagen als " + doel.getFileName() + " (naast het origineel). Sleep dat bestand in je playlist.";
    return true;
}

juce::File OGVPitchProcessor::nieuwExportBestand (const juce::String& soort, const juce::String& extensie) const
{
    auto map = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("OGV Pitch");
    map.createDirectory();
    const auto basis = (bronIsBestand.load() && bestandsnaam.isNotEmpty() ? bestandsnaam : juce::String ("OGV Pitch"))
                           .replaceCharacters ("/\\:", "---");
    const auto tijd = juce::Time::getCurrentTime().formatted ("%H.%M.%S");
    return map.getNonexistentChildFile (basis + " " + soort + " " + tijd, extensie, false);
}

// De bewerkte zang als links/rechts (stereo blijft stereo). Voor exporteren en opslaan.
bool OGVPitchProcessor::maakKanalen (juce::int64 van, juce::int64 tot, std::vector<float>& l,
                                     std::vector<float>& r, bool& stereo) const
{
    auto z = std::atomic_load (&rendered);
    const int len = capturedLength.load();
    if (len <= 0 || van < 0 || tot > len || tot <= van) return false;
    const bool heeftRender = z != nullptr && z->size() >= len;
    stereo = heeftRender ? ! z->s.empty() : (heeftSide.load() && (int) captureS.size() >= len);
    const auto n = (size_t) (tot - van);
    l.resize (n);
    r.resize (stereo ? n : 0);
    for (size_t i = 0; i < n; ++i)
    {
        const auto k = (size_t) van + i;
        const float m = heeftRender ? z->m[k] : captureBuf[k];
        const float s = ! stereo ? 0.0f : (heeftRender ? z->s[k] : captureS[k]);
        l[i] = m + s;
        if (stereo) r[i] = m - s;
    }
    return true;
}

bool OGVPitchProcessor::schrijfAudio (const juce::File& bestand)
{
    const int len = capturedLength.load();
    if (len <= 0 || captureSampleRate <= 0.0 || armed.load()) return false;

    // is er een stuk gehighlight? dan alleen dat stuk
    juce::int64 van = 0, tot = len;
    if (heeftLus())
    {
        van = juce::jlimit<juce::int64> (0, len, lusBegin.load());
        tot = juce::jlimit<juce::int64> (van, len, lusEind.load());
        if (tot - van < 16) { van = 0; tot = len; }
    }
    std::vector<float> l, r;
    bool stereo = false;
    if (! maakKanalen (van, tot, l, r, stereo)) return false;

    bestand.deleteFile();
    std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (bestand);
    if (! static_cast<juce::FileOutputStream*> (os.get())->openedOk()) return false;

    // Stereo blijft stereo. Mono: twee gelijke kanalen, net als een gewone vocal in FL
    // (een ingesleept mono-bestand blijft mono).
    // 32-bit float: een noot die na het verschuiven boven 0 dB uitkomt wordt niet afgekapt.
    const int kanalen = stereo ? 2 : (bronIsBestand.load() ? origKanalen : 2);
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}
                                               .withSampleRate (captureSampleRate)
                                               .withNumChannels (kanalen)
                                               .withBitsPerSample (32)
                                               .withSampleFormat (juce::AudioFormatWriterOptions::SampleFormat::floatingPoint));
    if (writer == nullptr) return false;
    const float* ch[] = { l.data(), stereo ? r.data() : l.data() };
    return writer->writeFromFloatArrays (ch, kanalen, (int) l.size());
}

// ===========================================================================
// Mini-golfvorm van de bewerkte zang
// ===========================================================================
bool OGVPitchProcessor::golfvorm (std::vector<float>& pieken, int aantal, GolfSleutel& sleutel) const
{
    auto r = std::atomic_load (&rendered);
    const int len = capturedLength.load();
    const bool klaar = status.load() == Status::Klaar && ! armed.load() && len > 0;
    const bool heeftRender = r != nullptr && r->size() >= len;
    const void* buf = ! klaar ? nullptr : (heeftRender ? (const void*) r.get() : (const void*) captureBuf.data());

    const juce::int64 lb = heeftLus() ? lusBegin.load() : -1, le = heeftLus() ? lusEind.load() : -1;
    if (buf == sleutel.buf && len == sleutel.len && aantal == sleutel.aantal && lb == sleutel.lb && le == sleutel.le)
        return false;
    sleutel = { buf, len, aantal, lb, le };

    pieken.assign ((size_t) juce::jmax (0, aantal), 0.0f);
    if (buf == nullptr || aantal <= 0) return true;
    const float* x = heeftRender ? r->m.data() : captureBuf.data();

    int a = 0, b = len;
    if (lb >= 0 && le > lb)
    {
        // gehighlight stuk: precies dat stuk laten zien (dat is ook wat je eruit sleept)
        a = (int) juce::jlimit<juce::int64> (0, len, lb);
        b = (int) juce::jlimit<juce::int64> (a, len, le);
    }
    else
    {
        // alleen het stuk waar geluid in zit (de stilte ervoor en erna niet)
        const float drempel = 0.003f;
        while (a < b && std::abs (x[a]) < drempel) ++a;
        while (b > a && std::abs (x[b - 1]) < drempel) --b;
    }
    if (b - a < 16) return true;

    const double per = (double) (b - a) / aantal;
    float hoogste = 1.0e-6f;
    for (int i = 0; i < aantal; ++i)
    {
        const int s = a + (int) (i * per);
        const int e = juce::jmin (b, a + (int) ((i + 1) * per) + 1);
        float p = 0.0f;
        for (int k = s; k < e; ++k) p = juce::jmax (p, std::abs (x[k]));
        pieken[(size_t) i] = p;
        hoogste = juce::jmax (hoogste, p);
    }
    for (auto& p : pieken) p = std::sqrt (p / hoogste);   // genormaliseerd, zachte stukken iets zichtbaarder
    return true;
}

// ===========================================================================
// Melodie als MIDI-bestand (om in de piano roll te slepen)
// ===========================================================================
bool OGVPitchProcessor::schrijfMidi (const juce::File& bestand)
{
    std::vector<pc::Note> nn;
    pc::Analysis a;
    {
        const juce::ScopedLock sl (modelLock);
        nn = notes;
        a.sampleRate = analysis.sampleRate;
        a.hop = analysis.hop;
    }
    if (nn.empty() || a.sampleRate <= 0.0) return false;

    const int ppq = 960;
    const double bpm = captureBpm.load() > 0.0 ? captureBpm.load() : 120.0;
    // tijd vanaf het begin van het nummer, zodat het op de goede plek valt
    const double offsetSec = juce::jmax<juce::int64> (0, captureStart.load()) / a.sampleRate;
    auto ticks = [&] (double frame)
    {
        const double sec = offsetSec + frame * a.hop / a.sampleRate;
        return sec * bpm / 60.0 * ppq;
    };

    juce::MidiMessageSequence seq;
    seq.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::round (60000000.0 / bpm)), 0.0);
    for (const auto& n : nn)
    {
        const int toon = juce::jlimit (0, 127, (int) std::round (n.target()));
        seq.addEvent (juce::MidiMessage::noteOn (1, toon, (juce::uint8) 100), ticks (n.outStart));
        seq.addEvent (juce::MidiMessage::noteOff (1, toon), ticks (n.outEnd));
    }
    seq.updateMatchedPairs();

    juce::MidiFile mf;
    mf.setTicksPerQuarterNote (ppq);
    mf.addTrack (seq);

    bestand.deleteFile();
    juce::FileOutputStream out (bestand);
    return out.openedOk() && mf.writeTo (out, 1);
}

juce::AudioProcessorEditor* OGVPitchProcessor::createEditor()
{
    return new OGVPitchEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new OGVPitchProcessor();
}
