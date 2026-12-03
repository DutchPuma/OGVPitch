#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PitchCore.h"

#include <atomic>
#include <memory>

// Toonvorm werkt zoals een grafische pitch-editor:
//  1. Opnemen: druk op "Opnemen" en speel het nummer af. De plugin onthoudt de zang
//     op de tijdlijn van FL Studio en meet ondertussen de pitch.
//  2. Bewerken: in het scherm zie je de noten en kun je ze verslepen.
//  3. Afspelen: op de opgenomen plek speelt de plugin de bewerkte versie af
//     in plaats van het origineel.
class ToonvormProcessor : public juce::AudioProcessor,
                          private juce::Thread
{
public:
    ToonvormProcessor();
    ~ToonvormProcessor() override;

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
    float dichtstbijzijndeToon (float midi) const;   // in de gekozen schaal

    // Tijdlijn
    double getSampleRateOfCapture() const { return captureSampleRate; }
    juce::int64 getCaptureStart() const { return captureStart.load(); }
    int getCapturedLength() const { return capturedLength.load(); }
    double getPlayheadSeconds() const;   // positie t.o.v. het begin van de opname
    bool isHostPlaying() const { return hostPlaying.load(); }
    double getBpm() const { const double b = captureBpm.load(); return b > 0.0 ? b : hostBpm.load(); }
    int getMaatTeller() const { return maatTeller.load(); }   // tellen per maat (meestal 4)
    bool sampleRateKlopt() const;

    // Grootte van het venster (wordt in het project bewaard)
    std::atomic<int> editorBreedte { 1360 }, editorHoogte { 780 };

    // Melodie als MIDI-bestand (noten na bewerking, op de plek in het nummer)
    bool schrijfMidi (const juce::File& bestand);
    int getAantalFrames() const { const juce::ScopedLock sl (modelLock); return (int) analysis.frames.size(); }

    // Live pitch: de laatste samples van de ingang (voor de live grafiek).
    void kopieerLiveAudio (float* dest, int num) const;
    double getLiveSampleRate() const { return currentSampleRate; }

private:
    void run() override;   // achtergrondthread: analyse + render
    void resetCapture();
    void armIntern();
    void maakAnalyserKlaar();

    static constexpr double maxOpnameSeconden = 10.0 * 60.0;

    double currentSampleRate = 44100.0;
    double captureSampleRate = 0.0;

    // Opname (audio thread schrijft, achtergrondthread leest)
    std::vector<float> captureBuf;
    std::atomic<int> capturedLength { 0 };
    std::atomic<juce::int64> captureStart { -1 };
    std::atomic<bool> armed { false };
    std::atomic<bool> captureGestart { false };
    std::atomic<bool> finishRequested { false };
    std::atomic<bool> renderRequested { false };
    std::atomic<Status> status { Status::Leeg };

    // Bewerkte audio, afgespeeld door de audio thread
    std::shared_ptr<const std::vector<float>> rendered;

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

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ToonvormProcessor)
};
