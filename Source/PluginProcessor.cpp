#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
int hopVoor (double sr) { return sr <= 50000.0 ? 256 : 512; }
const char* kMagic = "TVRM";
}

ToonvormProcessor::ToonvormProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      juce::Thread ("OGV Pitch analyse")
{
    startThread (juce::Thread::Priority::normal);
}

ToonvormProcessor::~ToonvormProcessor()
{
    stopThread (4000);
}

void ToonvormProcessor::prepareToPlay (double sampleRate, int)
{
    currentSampleRate = sampleRate;
    voorbereid.store (true);
}

bool ToonvormProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

bool ToonvormProcessor::sampleRateKlopt() const
{
    return captureSampleRate <= 0.0 || std::abs (captureSampleRate - currentSampleRate) < 1.0;
}

// ===========================================================================
// Audio thread
// ===========================================================================
void ToonvormProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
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
    // Zoals FL: na stoppen springt de marker terug naar waar het afspelen begon
    if (! hostPlaying.load() && playing)
        hostStartSample.store (t);
    if (hostPlaying.load() && ! playing && ! previewBezig.load() && ! bronIsBestand.load())
        previewPos.store (juce::jmax<juce::int64> (0, hostStartSample.load() - juce::jmax<juce::int64> (0, captureStart.load())));
    hostPlaying.store (playing);
    hostSample.store (t);

    auto mono = [&] (int i)
    {
        if (numIn <= 0) return 0.0f;
        float s = 0.0f;
        for (int ch = 0; ch < numIn; ++ch) s += buffer.getSample (ch, i);
        return s / (float) numIn;
    };

    // Live ringbuffer (voor de live pitch-grafiek)
    {
        int w = liveWrite.load (std::memory_order_relaxed);
        for (int i = 0; i < n; ++i)
        {
            liveRing[(size_t) w] = mono (i);
            w = (w + 1) % liveSize;
        }
        liveWrite.store (w, std::memory_order_release);
    }

    // Speelt FL? Dan stopt het afspelen in de plugin zelf, zodat er nooit twee dingen
    // tegelijk klinken.
    if (playing && previewBezig.exchange (false))
        previewPos.store (previewStartPos.load());

    // Afspelen in de plugin zelf
    if (previewBezig.load())
    {
        auto r = std::atomic_load (&rendered);
        const float* bron = (r != nullptr && ! r->empty()) ? r->data() : captureBuf.data();
        const juce::int64 len = (r != nullptr && ! r->empty()) ? (juce::int64) r->size() : capturedLength.load();
        const juce::int64 pos = previewPos.load();
        for (int i = 0; i < n; ++i)
        {
            const juce::int64 k = pos + i;
            const float v = (k >= 0 && k < len) ? bron[k] : 0.0f;
            for (int ch = 0; ch < numOut; ++ch)
                buffer.setSample (ch, i, v);
        }
        previewPos.store (pos + n);
        if (pos + n >= len)
        {
            previewBezig.store (false);
            previewPos.store (previewStartPos.load());   // terug naar het startpunt
        }
        return;
    }

    // Een ingesleept bestand speelt alleen af via de afspeelknop
    if (bronIsBestand.load())
        return;

    // Opnemen
    if (armed.load())
    {
        if (playing && ! captureBuf.empty())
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
            for (int i = 0; i < n; ++i)
            {
                const juce::int64 k = idx + i;
                if (k >= 0 && k < cap)
                    captureBuf[(size_t) k] = mono (i);
            }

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
    if (! playing || ! sampleRateKlopt())
        return;

    auto r = std::atomic_load (&rendered);
    if (r == nullptr || r->empty())
        return;

    const juce::int64 idx = t - captureStart.load();
    const int len = (int) r->size();
    if (idx + n <= 0 || idx >= len)
        return;

    for (int i = 0; i < n; ++i)
    {
        const juce::int64 k = idx + i;
        if (k < 0 || k >= len) continue;
        const float v = (*r)[(size_t) k];
        for (int ch = 0; ch < numOut; ++ch)
            buffer.setSample (ch, i, v);
    }
}

// ===========================================================================
// Bediening vanuit het scherm
// ===========================================================================
void ToonvormProcessor::resetCapture()
{
    capturedLength.store (0);
    captureStart.store (-1);
    captureGestart.store (false);
    finishRequested.store (false);
    renderRequested.store (false);
    std::atomic_store (&rendered, std::shared_ptr<const std::vector<float>>());

    const juce::ScopedLock sl (modelLock);
    analysis = {};
    notes.clear();
    targetMidi.clear();
    undoStack.clear();
    redoStack.clear();
    ++modelVersion;
}

void ToonvormProcessor::maakAnalyserKlaar()
{
    analyser = std::make_unique<pc::Analyser> (captureSampleRate, hopVoor (captureSampleRate));
    const juce::ScopedLock sl (modelLock);
    analysis = analyser->result;
}

void ToonvormProcessor::startOpname()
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
void ToonvormProcessor::armIntern()
{
    armed.store (false);
    resetCapture();
    terugGeschreven.store (false);
    analyseTot.store (0);
    captureSampleRate = currentSampleRate;

    const auto nodig = (size_t) (maxOpnameSeconden * captureSampleRate);
    if (captureBuf.size() != nodig)
        captureBuf.assign (nodig, 0.0f);

    maakAnalyserKlaar();
    status.store (Status::KlaarOmOpTeNemen);
    armed.store (true);
}

void ToonvormProcessor::stopOpname()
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

void ToonvormProcessor::wisAlles()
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

void ToonvormProcessor::vraagRender()
{
    renderRequested.store (true);
}

void ToonvormProcessor::bewaarVoorUndo()
{
    const juce::ScopedLock sl (modelLock);
    undoStack.push_back (notes);
    if (undoStack.size() > 200) undoStack.erase (undoStack.begin());
    redoStack.clear();
}

bool ToonvormProcessor::undo()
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

bool ToonvormProcessor::redo()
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

float ToonvormProcessor::dichtstbijzijndeToon (float midi) const
{
    static const int majeur[] = { 0, 2, 4, 5, 7, 9, 11 };
    static const int mineur[] = { 0, 2, 3, 5, 7, 8, 10 };
    const auto s = (Schaal) schaal.load();
    if (s == Schaal::Chromatisch)
        return std::round (midi);

    const int* set = s == Schaal::Majeur ? majeur : mineur;
    const int root = grondtoon.load();
    float best = std::round (midi);
    float bestDist = 1e9f;
    for (int c = (int) std::round (midi) - 3; c <= (int) std::round (midi) + 3; ++c)
    {
        const int pcl = ((c - root) % 12 + 12) % 12;
        bool inSchaal = false;
        for (int k = 0; k < 7; ++k) if (set[k] == pcl) inSchaal = true;
        if (! inSchaal) continue;
        const float d = std::abs ((float) c - midi);
        if (d < bestDist) { bestDist = d; best = (float) c; }
    }
    return best;
}

double ToonvormProcessor::getPlayheadSeconds() const
{
    if (captureSampleRate <= 0.0) return -1.0;
    // speelt FL (en niet de plugin zelf), dan volgen we FL; anders de eigen positiemarker
    if (previewBezig.load() || bronIsBestand.load() || ! hostPlaying.load())
        return (double) previewPos.load() / captureSampleRate;
    if (captureStart.load() < 0) return -1.0;
    return (double) (hostSample.load() - captureStart.load()) / captureSampleRate;
}

void ToonvormProcessor::kopieerLiveAudio (float* dest, int num) const
{
    num = juce::jmin (num, liveSize);
    const int w = liveWrite.load (std::memory_order_acquire);
    for (int i = 0; i < num; ++i)
        dest[i] = liveRing[(size_t) ((w - num + i + liveSize) % liveSize)];
}

// ===========================================================================
// Achtergrondthread
// ===========================================================================
void ToonvormProcessor::run()
{
    std::shared_ptr<const std::vector<float>> vorigeRender;

    while (! threadShouldExit())
    {
        wait (20);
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

        // Automatisch meeluisteren: is Toonvorm leeg, dan staat hij vanzelf klaar.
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
        if (finishRequested.exchange (false) && analyser != nullptr)
        {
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
            pc::Analysis a;
            std::vector<pc::Note> nn;
            {
                const juce::ScopedLock sl (modelLock);
                a = analysis;
                nn = notes;
            }
            const int len = capturedLength.load();
            if (a.frames.empty() || len <= 0)
                continue;

            std::vector<float> ratio, formant, tgt;
            pc::bouwCorrectie (a, nn, ratio, &formant, &tgt);
            const auto kaart = pc::bouwTijdKaart (nn, (int) a.frames.size());
            auto out = std::make_shared<const std::vector<float>> (
                pc::render (captureBuf.data(), len, a, ratio, &formant, &kaart));

            // de oude versie hier opruimen (niet op de audio thread)
            vorigeRender = std::atomic_exchange (&rendered, std::shared_ptr<const std::vector<float>> (out));
            {
                const juce::ScopedLock sl (modelLock);
                targetMidi = std::move (tgt);
                ++modelVersion;
            }
            if (! armed.load())
                status.store (Status::Klaar);
        }
    }
}

// ===========================================================================
// Opslaan in het FL-project
// ===========================================================================
void ToonvormProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    const juce::ScopedLock wl (workLock);

    juce::XmlElement xml ("Toonvorm");
    xml.setAttribute ("versie", 1);
    xml.setAttribute ("grondtoon", grondtoon.load());
    xml.setAttribute ("schaal", schaal.load());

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
                                                   .withNumChannels (1)
                                                   .withBitsPerSample (24));
        if (writer != nullptr)
        {
            const float* ch[] = { captureBuf.data() };
            writer->writeFromFloatArrays (ch, 1, len);
        }
    }
    out.writeInt64 ((juce::int64) flac.getSize());
    out.write (flac.getData(), flac.getSize());
}

void ToonvormProcessor::setStateInformation (const void* data, int sizeInBytes)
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
    const auto nodig = (size_t) juce::jmax ((double) len, maxOpnameSeconden * sr);
    if (captureBuf.size() != nodig)
        captureBuf.assign (nodig, 0.0f);

    juce::AudioBuffer<float> tmp (1, len);
    reader->read (&tmp, 0, len, 0, true, false);
    std::copy (tmp.getReadPointer (0), tmp.getReadPointer (0) + len, captureBuf.begin());

    captureStart.store (xml->getStringAttribute ("start").getLargeIntValue());
    capturedLength.store (len);
    status.store (Status::Analyseren);
    herstelNaLaden.store (true);
}

// ===========================================================================
// Bestand inladen, afspelen in de plugin, audio exporteren
// ===========================================================================
bool ToonvormProcessor::laadBestand (const juce::File& bestand, juce::String& fout)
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

    // inlezen en naar mono mixen
    const int nch = (int) juce::jmax (1u, reader->numChannels);
    juce::AudioBuffer<float> buf (nch, lenIn);
    reader->read (&buf, 0, lenIn, 0, true, true);
    std::vector<float> mono ((size_t) lenIn + 16, 0.0f);
    for (int ch = 0; ch < nch; ++ch)
    {
        const float* d = buf.getReadPointer (ch);
        for (int i = 0; i < lenIn; ++i) mono[(size_t) i] += d[i] / (float) nch;
    }

    // naar de sample rate van FL omzetten, zodat het op de juiste snelheid afspeelt
    const double srUit = currentSampleRate;
    std::vector<float> audio;
    if (std::abs (srIn - srUit) < 1.0)
    {
        mono.resize ((size_t) lenIn);
        audio = std::move (mono);
    }
    else
    {
        const int lenUit = (int) std::floor ((double) lenIn * srUit / srIn);
        audio.assign ((size_t) lenUit, 0.0f);
        juce::LagrangeInterpolator li;
        li.process (srIn / srUit, mono.data(), audio.data(), lenUit);
    }

    previewBezig.store (false);
    armed.store (false);
    const juce::ScopedLock wl (workLock);
    resetCapture();

    captureSampleRate = srUit;
    captureBuf = std::move (audio);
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

void ToonvormProcessor::startAfspelen()
{
    if (capturedLength.load() <= 0 || armed.load()) return;
    if (previewPos.load() >= capturedLength.load()) previewPos.store (0);
    previewStartPos.store (previewPos.load());
    previewBezig.store (true);
}

void ToonvormProcessor::stopAfspelen()
{
    if (! previewBezig.exchange (false)) return;
    previewPos.store (previewStartPos.load());   // zoals FL: terug naar waar je op play drukte
}

void ToonvormProcessor::zetAfspeelPositie (double seconden)
{
    if (captureSampleRate <= 0.0) return;
    previewPos.store (juce::jlimit<juce::int64> (0, capturedLength.load(), (juce::int64) (seconden * captureSampleRate)));
}

bool ToonvormProcessor::slaOpInOrigineel (juce::String& melding)
{
    if (! bronIsBestand.load() || ! bestandPad.existsAsFile())
    {
        melding = "Er is geen bestand geopend om in op te slaan. Gebruik de knop Audio.";
        return false;
    }
    auto r = std::atomic_load (&rendered);
    const int len = capturedLength.load();
    if (r == nullptr || (int) r->size() < len || len <= 0)
    {
        melding = "Even wachten: OGV Pitch is nog bezig met rekenen.";
        return false;
    }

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
        auto writer = fmt->createWriterFor (os, juce::AudioFormatWriterOptions{}
                                                    .withSampleRate (captureSampleRate)
                                                    .withNumChannels (origKanalen)
                                                    .withBitsPerSample (24));
        if (writer == nullptr)
        {
            melding = "Kon het bestand niet maken.";
            return false;
        }
        const float* ch[] = { r->data(), r->data() };
        writer->writeFromFloatArrays (ch, origKanalen, len);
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

juce::File ToonvormProcessor::nieuwExportBestand (const juce::String& soort, const juce::String& extensie) const
{
    auto map = juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("OGV Pitch");
    map.createDirectory();
    const auto basis = (bronIsBestand.load() && bestandsnaam.isNotEmpty() ? bestandsnaam : juce::String ("OGV Pitch"))
                           .replaceCharacters ("/\\:", "---");
    const auto tijd = juce::Time::getCurrentTime().formatted ("%H.%M.%S");
    return map.getNonexistentChildFile (basis + " " + soort + " " + tijd, extensie, false);
}

bool ToonvormProcessor::schrijfAudio (const juce::File& bestand)
{
    auto r = std::atomic_load (&rendered);
    const int len = capturedLength.load();
    if (len <= 0 || captureSampleRate <= 0.0 || armed.load()) return false;
    const float* bron = (r != nullptr && (int) r->size() >= len) ? r->data() : captureBuf.data();

    bestand.deleteFile();
    std::unique_ptr<juce::OutputStream> os = std::make_unique<juce::FileOutputStream> (bestand);
    if (! static_cast<juce::FileOutputStream*> (os.get())->openedOk()) return false;

    // stereo (twee gelijke kanalen), net als een gewone vocal in FL;
    // een ingesleept mono-bestand blijft mono
    const int kanalen = bronIsBestand.load() ? origKanalen : 2;
    juce::WavAudioFormat wav;
    auto writer = wav.createWriterFor (os, juce::AudioFormatWriterOptions{}
                                               .withSampleRate (captureSampleRate)
                                               .withNumChannels (kanalen)
                                               .withBitsPerSample (24));
    if (writer == nullptr) return false;
    const float* ch[] = { bron, bron };
    return writer->writeFromFloatArrays (ch, kanalen, len);
}

// ===========================================================================
// Melodie als MIDI-bestand (om in de piano roll te slepen)
// ===========================================================================
bool ToonvormProcessor::schrijfMidi (const juce::File& bestand)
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

juce::AudioProcessorEditor* ToonvormProcessor::createEditor()
{
    return new ToonvormEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ToonvormProcessor();
}
