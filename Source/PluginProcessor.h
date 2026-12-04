#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PitchCore.h"

#include <atomic>
#include <array>
#include <memory>

// OGV Pitch werkt zoals een grafische pitch-editor:
//  1. Opnemen: druk op "Opnemen" en speel het nummer af. De plugin onthoudt de zang
//     op de tijdlijn van FL Studio en meet ondertussen de pitch.
//  2. Bewerken: in het scherm zie je de noten en kun je ze verslepen.
//  3. Afspelen: op de opgenomen plek speelt de plugin de bewerkte versie af
//     in plaats van het origineel.
class OGVPitchProcessor : public juce::AudioProcessor,
                          private juce::Thread
{
public:
    OGVPitchProcessor();
    ~OGVPitchProcessor() override;

    // --- AudioProcessor ---------------------------------------------------
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OGV Pitch"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // --- Voor het scherm (message thread) ---------------------------------
    enum class Status { Leeg, KlaarOmOpTeNemen, Opnemen, Analyseren, Klaar };
    Status getStatus() const { return status.load(); }
    int getFase() const { return fase.load(); }   // 1 = noten meten, 2 = bewerking uitrekenen

    // Een audiobestand inladen (erin gesleept of via "Openen"). Geeft false + uitleg bij een fout.
    bool laadBestand (const juce::File& bestand, juce::String& fout);
    bool isBestandsModus() const { return bronIsBestand.load(); }
    juce::String getBestandsnaam() const { return bestandsnaam; }

    // Bewerkte zang terugschrijven naar het originele bestand (zoals een audio-editor
    // die FL Studio opent). Van het origineel wordt eerst een reservekopie gemaakt.
    // Is het origineel geen WAV/AIFF, dan komt er een nieuw WAV-bestand naast.
    bool slaOpInOrigineel (juce::String& melding);

    // Afspelen in de plugin zelf (voor een ingesleept bestand, of om te luisteren zonder FL)
    void startAfspelen();
    void stopAfspelen();
    bool isAanHetAfspelen() const { return previewBezig.load(); }
    void zetAfspeelPositie (double seconden);

    // Bewerkte zang als WAV (om terug in de playlist te slepen)
    bool schrijfAudio (const juce::File& bestand);
    bool maakKanalen (juce::int64 van, juce::int64 tot, std::vector<float>& l, std::vector<float>& r, bool& stereo) const;

    // Nieuw, uniek bestand in Muziek/OGV Pitch (blijft bewaard, zodat FL het altijd terugvindt)
    juce::File nieuwExportBestand (const juce::String& soort, const juce::String& extensie) const;

    void startOpname();          // "Opnemen" aan: wacht tot de transport speelt
    void stopOpname();           // handmatig stoppen
    bool hoordeGeenZang() const { return geenZangGehoord.load(); }
    void wisAlles();

    // Het model. Lees/schrijf altijd met de lock vast.
    juce::CriticalSection modelLock;
    pc::Analysis analysis;               // pitch per frame (groeit tijdens opnemen)
    std::vector<pc::Note> notes;         // bewerkbare noten
    std::vector<float> targetMidi;       // pitch na bewerking (voor de groene lijn)
    juce::uint32 modelVersion = 0;       // gaat omhoog bij elke wijziging

    // Na een bewerking aanroepen: rekent de nieuwe audio uit op de achtergrond.
    void vraagRender();

    // Ongedaan maken: roep bewaarVoorUndo() aan vóór een bewerking.
    void bewaarVoorUndo();
    bool undo();
    bool redo();

    // Toonsoort voor "op toon trekken" (0 = C .. 11 = B) en schaal.
    enum class Schaal { Chromatisch = 0, Majeur, Mineur };
    std::atomic<int> grondtoon { 0 };
    std::atomic<int> schaal { (int) Schaal::Chromatisch };
    std::atomic<bool> snapNaarSchaal { true };   // slepen klikt vast op de toonsoort (uit = elke halve toon)
    float dichtstbijzijndeToon (float midi) const;   // in de gekozen schaal

    // Tijdlijn
    double getSampleRateOfCapture() const { return captureSampleRate; }
    juce::int64 getCaptureStart() const { return captureStart.load(); }
    int getCapturedLength() const { return capturedLength.load(); }
    double getPlayheadSeconds() const;   // positie t.o.v. het begin van de opname

    // Lus: het gehighlighte stuk van de tijdlijn. Afspelen herhaalt alleen dat stuk, en
    // exporteren (slepen naar FL) geeft alleen dat stuk. eind <= begin = geen lus.
    void zetLus (double beginSec, double eindSec);
    bool heeftLus() const { return lusEind.load() > lusBegin.load(); }
    double getLusBegin() const { return captureSampleRate > 0.0 ? (double) lusBegin.load() / captureSampleRate : 0.0; }
    double getLusEind() const  { return captureSampleRate > 0.0 ? (double) lusEind.load() / captureSampleRate : 0.0; }
    bool isHostPlaying() const { return hostPlaying.load(); }
    double getBpm() const { const double b = captureBpm.load(); return b > 0.0 ? b : hostBpm.load(); }
    int getMaatTeller() const { return maatTeller.load(); }   // tellen per maat (meestal 4)
    bool sampleRateKlopt() const;

    // Grootte van het venster (wordt in het project bewaard)
    std::atomic<int> editorBreedte { 1360 }, editorHoogte { 780 };

    // Melodie als MIDI-bestand (noten na bewerking, op de plek in het nummer)
    bool schrijfMidi (const juce::File& bestand);

    // Mini-golfvorm van het resultaat (voor het sleepvak). 'sleutel' onthoudt welke versie er al
    // getekend is: geeft false als er niets veranderd is.
    struct GolfSleutel { const void* buf = nullptr; int len = -1; int aantal = -1; juce::int64 lb = -1, le = -1; };
    bool golfvorm (std::vector<float>& pieken, int aantal, GolfSleutel& sleutel) const;
    int getAantalFrames() const { const juce::ScopedLock sl (modelLock); return (int) analysis.frames.size(); }

    // Live pitch: de laatste samples van de ingang (voor de live grafiek).
    void kopieerLiveAudio (float* dest, int num) const;
    double getLiveSampleRate() const { return currentSampleRate; }

private:
    void run() override;   // achtergrondthread: analyse + render
    void verwerk (juce::AudioBuffer<float>&);   // het echte werk van processBlock
    juce::int64 stilSamples = 0;                 // hoe lang FL al "niet speelt" (audio thread)
    juce::int64 verwachteT = 0;                  // waar FL het volgende blokje zou moeten zijn
    int startControle = 0;                       // blokjes na play waarin we het startpunt nog controleren
    void resetCapture();
    void armIntern();
    void maakAnalyserKlaar();

    static constexpr double maxOpnameSeconden = 10.0 * 60.0;

    double currentSampleRate = 44100.0;
    double captureSampleRate = 0.0;

    // Opname (audio thread schrijft, achtergrondthread leest).
    // Stereo wordt bewaard als mid (captureBuf, ook voor de pitch-meting) + side (captureS):
    // links = mid + side, rechts = mid - side. Mono = alleen mid.
    std::vector<float> captureBuf, captureS;
    pc::ToonScheiding scheidingM, scheidingS;   // toon/ruis-scheiding, alleen op de worker-thread gebruikt
    std::atomic<bool> heeftSide { false };          // er zit echt stereo in
    std::vector<juce::uint8> gedekt;                // per blokje van 256: is dit stuk opgenomen?
    static constexpr int dekBlok = 256;
    juce::int64 dekVan = 0, dekTot = -1;            // huidig aaneengesloten stuk opname (audio thread)
    bool isGedekt (juce::int64 k) const
    {
        const auto b = (size_t) (k / dekBlok);
        return gedekt.empty() || (b < gedekt.size() && gedekt[b] != 0);
    }
    std::atomic<int> capturedLength { 0 };
    std::atomic<juce::int64> captureStart { -1 };
    std::atomic<bool> armed { false };
    std::atomic<bool> captureGestart { false };
    std::atomic<bool> finishRequested { false };
    std::atomic<bool> renderRequested { false };
    std::atomic<Status> status { Status::Leeg };

    // Bewerkte audio, afgespeeld door de audio thread
    struct Zang
    {
        std::vector<float> m, s;   // mid en side (s leeg = mono)
        int size() const { return (int) m.size(); }
        void lees (juce::int64 k, float& l, float& r) const
        {
            const float mm = m[(size_t) k];
            const float ss = s.empty() ? 0.0f : s[(size_t) k];
            l = mm + ss; r = mm - ss;
        }
    };
    std::shared_ptr<const Zang> rendered;
    std::atomic<int> fase { 0 };

    // Audio thread: welke versie speelt er nu, en de vorige tijdens het overvloeien (een nieuwe
    // versie komt binnen terwijl je afspeelt: zacht overvloeien i.p.v. een tik).
    std::shared_ptr<const Zang> speelZang, fadeVan;
    int fadeRest = 0;
    static constexpr int fadeLen = 512;
    std::array<std::shared_ptr<const Zang>, 4> wachtOpAfval;   // nooit op de audio thread vrijgeven...
    std::shared_ptr<const Zang> afval;                          // ...maar via hier op de achtergrondthread
    const Zang* kiesZang();
    void weggooien (std::shared_ptr<const Zang>& z);
    inline void leesZang (juce::int64 k, int i, float& l, float& r) const
    {
        speelZang->lees (k, l, r);
        if (fadeRest > 0 && fadeVan != nullptr && k < fadeVan->size())
        {
            const float g = juce::jlimit (0.0f, 1.0f, 1.0f - (float) (fadeRest - i) / (float) fadeLen);
            float lo, ro;
            fadeVan->lees (k, lo, ro);
            l = lo + g * (l - lo);
            r = ro + g * (r - ro);
        }
    }
    double origSampleRate = 0.0;                     // van het geopende bestand (om zo terug te schrijven)

    // Transport
    std::atomic<bool> hostPlaying { false };
    std::atomic<juce::int64> hostSample { 0 };
    std::atomic<double> hostBpm { 120.0 }, captureBpm { 120.0 };
    std::atomic<int> maatTeller { 4 };

    // Bestand en afspelen in de plugin
    std::atomic<bool> bronIsBestand { false };
    std::atomic<bool> voorbereid { false }, autoUit { false }, geenZangGehoord { false }, terugGeschreven { false };
    std::atomic<juce::int64> analyseTot { 0 };
    juce::String bestandsnaam;
    juce::File bestandPad;
    int origKanalen = 1;
    std::atomic<bool> previewBezig { false };
    std::atomic<juce::int64> previewPos { 0 }, previewStartPos { 0 }, hostStartSample { 0 };
    std::atomic<juce::int64> lusBegin { 0 }, lusEind { 0 };
    // speelt 'n' samples van de bewerkte zang vanaf previewPos (met lus), geeft false aan het eind
    bool speelZelf (juce::AudioBuffer<float>& buffer, int numOut, int n, bool stopAanEind);

    // Live ingang (ringbuffer)
    static constexpr int liveSize = 8192;
    std::vector<float> liveRing = std::vector<float> (liveSize, 0.0f);
    std::atomic<int> liveWrite { 0 };

    // Achtergrondwerk
    juce::CriticalSection workLock;
    std::unique_ptr<pc::Analyser> analyser;

    // Undo
    std::vector<std::vector<pc::Note>> undoStack, redoStack;

    // State die na het laden nog geanalyseerd moet worden
    std::vector<pc::Note> notesNaLaden;
    std::atomic<bool> herstelNaLaden { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OGVPitchProcessor)
};
