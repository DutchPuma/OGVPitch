#pragma once

#include "PluginProcessor.h"
#include "NoteCanvas.h"
#include "LivePitchStrip.h"
#include "Theme.h"

// Exportknop: klikken = opslaan, slepen = bestand rechtstreeks naar FL Studio slepen.
class SleepKnop : public juce::TextButton
{
public:
    // maakPad: geeft een nieuw, uniek bestand (blijft bewaard, zodat FL het later nog vindt)
    // schrijf: schrijft het bestand
    SleepKnop (const juce::String& tekst, std::function<juce::File()> maakPad,
               std::function<bool (const juce::File&)> schrijf)
        : juce::TextButton (tekst), padMaker (std::move (maakPad)), schrijver (std::move (schrijf)) {}

    bool groot = false;   // grote versie met grip-streepjes

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        juce::TextButton::paintButton (g, over, down);
        if (! groot) return;
        // grip-streepjes links: "pak mij vast"
        g.setColour (findColour (juce::TextButton::textColourOffId).withAlpha (isEnabled() ? 0.7f : 0.3f));
        auto r = getLocalBounds().toFloat().reduced (10.0f, 9.0f);
        for (int i = 0; i < 3; ++i)
            g.fillRoundedRectangle (r.getX() + i * 4.0f, r.getY(), 2.0f, r.getHeight(), 1.0f);
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (gesleept || e.getDistanceFromDragStart() < 5 || ! isEnabled()) return;
        gesleept = true;
        auto f = padMaker();
        if (f != juce::File() && schrijver (f))
            juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this);
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        const bool wasSlepen = gesleept;
        gesleept = false;
        if (wasSlepen) { setState (juce::Button::buttonNormal); return; }
        juce::TextButton::mouseUp (e);
    }

    // Als dit gezet is, doet klikken dit in plaats van het opslaan-venster.
    std::function<void()> bijKlik;

    void clicked() override
    {
        if (bijKlik) { bijKlik(); return; }
        bewaarAls();
    }

    void bewaarAls()
    {
        auto voorstel = padMaker();
        chooser = std::make_unique<juce::FileChooser> ("Opslaan", voorstel, "*" + voorstel.getFileExtension());
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                              [this, ext = voorstel.getFileExtension()] (const juce::FileChooser& fc)
        {
            auto f = fc.getResult();
            if (f != juce::File()) schrijver (f.withFileExtension (ext));
        });
    }

private:
    std::function<juce::File()> padMaker;
    std::function<bool (const juce::File&)> schrijver;
    bool gesleept = false;
    std::unique_ptr<juce::FileChooser> chooser;
};

// Knop met een eigen icoontje (rode stip, play-driehoek)
class IcoonKnop : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;
    std::function<void (juce::Graphics&, juce::Rectangle<float>)> icoon;
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        juce::TextButton::paintButton (g, over, down);
        if (icoon) icoon (g, getLocalBounds().toFloat());
    }
};

// Houder voor de menubalken. Schaalt als geheel mee met de breedte van het venster.
class Balken : public juce::Component
{
public:
    std::function<void (juce::Graphics&)> teken;
    void paint (juce::Graphics& g) override { if (teken) teken (g); }
};

// Mini-golfvorm van de bewerkte zang. Pak hem vast en sleep hem naar de playlist van FL.
class GolfSleep : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit GolfSleep (OGVPitchProcessor& p) : proc (p)
    {
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    }

    std::function<void()> bijKlik;

    void ververs()
    {
        const int n = juce::jmax (1, (getWidth() - 30) / 2);
        if (proc.golfvorm (pieken, n, sleutel)) repaint();
    }

    void flits()
    {
        flitsTot = juce::Time::getMillisecondCounter() + 1400;
        repaint();
    }

    bool heeftGeluid() const
    {
        for (float p : pieken) if (p > 0.0f) return true;
        return false;
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        const bool aan = isEnabled() && heeftGeluid();
        const bool licht = juce::Time::getMillisecondCounter() < flitsTot
                           && (juce::Time::getMillisecondCounter() / 200) % 2 == 0;
        g.setColour (kleur::achtergrond.withAlpha (0.6f));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (licht ? kleur::mint : (aan && (boven || gesleept) ? kleur::mint.withAlpha (0.7f) : kleur::lijnC));
        g.drawRoundedRectangle (r, 6.0f, licht ? 2.0f : 1.0f);

        // grip-streepjes links: "pak mij vast"
        auto grip = r.removeFromLeft (18.0f).reduced (5.0f, 9.0f);
        g.setColour (kleur::tekstZacht.withAlpha (aan ? 0.8f : 0.3f));
        for (int i = 0; i < 3; ++i)
            g.fillRoundedRectangle (grip.getX() + (float) i * 3.5f, grip.getY(), 1.6f, grip.getHeight(), 0.8f);

        auto vlak = r.reduced (4.0f, 5.0f);
        if (! aan)
        {
            g.setColour (kleur::tekstZacht.withAlpha (0.6f));
            g.setFont (juce::FontOptions (11.0f));
            g.drawText ("nog geen audio", vlak, juce::Justification::centred);
            return;
        }
        const bool fragment = proc.heeftLus();
        const float mid = vlak.getCentreY(), half = vlak.getHeight() * 0.5f;
        const float stap = vlak.getWidth() / (float) pieken.size();
        const auto kl = fragment ? kleur::amber : kleur::mint;   // fragment = andere kleur, zie je meteen
        g.setColour (kl.withAlpha (boven || gesleept ? 0.95f : 0.75f));
        for (size_t i = 0; i < pieken.size(); ++i)
        {
            const float h = juce::jmax (0.6f, pieken[i] * half);
            g.fillRect (vlak.getX() + (float) i * stap, mid - h, juce::jmax (1.0f, stap * 0.7f), h * 2.0f);
        }
        if (fragment)
        {
            // labeltje: hoe lang het fragment is
            const juce::String tekst = "LUS " + juce::String (proc.getLusEind() - proc.getLusBegin(), 1) + " s";
            g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
            auto lab = vlak.withWidth (juce::jmin (vlak.getWidth(), 56.0f)).withHeight (13.0f).withPosition (vlak.getRight() - 56.0f, vlak.getY() - 2.0f);
            g.setColour (kleur::achtergrond.withAlpha (0.85f));
            g.fillRoundedRectangle (lab, 3.0f);
            g.setColour (kleur::amber);
            g.drawText (tekst, lab, juce::Justification::centred);
        }
    }

    void mouseEnter (const juce::MouseEvent&) override { boven = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { boven = false; repaint(); }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (gesleept || e.getDistanceFromDragStart() < 5 || ! isEnabled() || ! heeftGeluid()) return;
        gesleept = true;
        repaint();
        auto f = proc.nieuwExportBestand (proc.heeftLus() ? "fragment" : "zang", ".wav");
        if (f != juce::File() && proc.schrijfAudio (f))
            juce::DragAndDropContainer::performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this);
    }

    void mouseUp (const juce::MouseEvent&) override
    {
        const bool wasSlepen = gesleept;
        gesleept = false;
        repaint();
        if (! wasSlepen && bijKlik) bijKlik();
    }

private:
    OGVPitchProcessor& proc;
    std::vector<float> pieken;
    OGVPitchProcessor::GolfSleutel sleutel;
    juce::uint32 flitsTot = 0;
    bool boven = false, gesleept = false;
};

class OGVPitchEditor : public juce::AudioProcessorEditor,
                       public juce::FileDragAndDropTarget,
                       private juce::Timer
{
public:
    explicit OGVPitchEditor (OGVPitchProcessor&);
    ~OGVPitchEditor() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void tekenBalken (juce::Graphics&);
    void mouseDown (const juce::MouseEvent&) override;   // ook voor klikken op uitgeschakelde knoppen
    bool keyPressed (const juce::KeyPress&) override;     // spatiebalk = afspelen in OGV Pitch
    void resized() override;

    // audiobestand erin slepen
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { sleepErboven = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { sleepErboven = false; repaint(); }
    void filesDropped (const juce::StringArray& files, int, int) override;

private:
    void timerCallback() override;
    void werkKnoppenBij();

    // Vaste plekken in de menubalken: niets verspringt als je het venster groter of kleiner maakt.
    struct Plek
    {
        juce::Component* c = nullptr;
        int breedte = 80;
        int gat = 6;                   // ruimte ervoor (groter tussen groepjes)
        juce::Label* label = nullptr;
        int labelBreedte = 0;
    };
    int zetRij (const std::vector<Plek>& rij, int y);   // geeft de rechterkant terug
    static constexpr int minBreedte = 660;   // daaronder worden de knoppen te klein om te lezen
    Balken balken;
    juce::Component logoPlek;
    int rij1Onder = 0, rij2Onder = 0, rij3Onder = 0, rij4Onder = 0;
    void werkSchuivenBij();
    void maakSchuif (juce::Slider&, juce::Label&, NoteCanvas::Eigenschap, double min, double max,
                     double stap, const juce::String& suffix, const juce::String& tip);

    OGVPitchProcessor& proc;
    OGVPitchLook look;

    NoteCanvas canvas;
    LivePitchStrip live;

    // bovenste balk
    void laad (const juce::File&);

    IcoonKnop opnemen { "Opnemen" };
    juce::TextButton openKnop { "Openen" };
    juce::TextButton opslaanKnop { "Opslaan" };
    IcoonKnop afspeelKnop { "Afspelen" };
    std::unique_ptr<juce::FileChooser> openChooser;
    bool sleepErboven = false;
    juce::TextButton opToon { "Op toon" };
    juce::TextButton autoKnop { "Auto" };
    juce::Slider sterkte;
    juce::Label sterkteLabel { {}, "Sterkte" };
    juce::String melding;            // korte melding in de statusregel (bijv. herkende toonsoort)
    juce::uint32 meldingTot = 0;
    juce::TextButton undoKnop { "Ongedaan" }, redoKnop { "Opnieuw" };
    juce::TextButton passendKnop { "Passend" }, wisKnop { "Wissen" };
    juce::ComboBox toonsoort, schaal;
    juce::Label statusLabel;

    // gereedschapsbalk
    juce::TextButton pitchKnop { "Pitch" }, tijdKnop { "Tijd" }, knipKnop { "Knip" };
    juce::Slider recht, overgang, formant, vibrato;
    juce::Label rechtLabel { {}, "Rechttrekken" }, overgangLabel { {}, "Overgang" }, formantLabel { {}, "Formant" },
                vibratoLabel { {}, "Vibrato" };
    // rij 4: volume per noot en de macro
    juce::Slider volume, fadeIn, fadeUit, macroToon, macroDrift;
    juce::Label volumeLabel { {}, "Volume" }, fadeInLabel { {}, "Fade in" }, fadeUitLabel { {}, "Fade uit" },
                macroLabel { {}, "Macro:" }, macroToonLabel { {}, "Op toon" }, macroDriftLabel { {}, "Drift" };
    juce::TextButton samenKnop { "Samenvoegen" };
    juce::ComboBox snapKeuze;
    SleepKnop midiKnop, audioKnop;
    GolfSleep golf;

    juce::TooltipWindow tips { this, 600 };
    bool schuivenVerversen = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (OGVPitchEditor)
};
