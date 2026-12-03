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

    void clicked() override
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

class ToonvormEditor : public juce::AudioProcessorEditor,
                       public juce::FileDragAndDropTarget,
                       private juce::Timer
{
public:
    explicit ToonvormEditor (ToonvormProcessor&);
    ~ToonvormEditor() override;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

    // audiobestand erin slepen
    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void fileDragEnter (const juce::StringArray&, int, int) override { sleepErboven = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override { sleepErboven = false; repaint(); }
    void filesDropped (const juce::StringArray& files, int, int) override;

private:
    void timerCallback() override;
    void werkKnoppenBij();

    struct Stuk
    {
        juce::Component* c = nullptr;
        int min = 80;              // kleinste breedte
        bool rek = false;          // mag breder worden
        int extraVoor = 0;         // extra ruimte ervoor (groepjes)
        juce::Label* label = nullptr;
    };
    int legUit (const std::vector<Stuk>& stukken, juce::Rectangle<int> gebied);
    juce::Component logoPlek;
    juce::Rectangle<int> kopGebied, balkGebied;
    void werkSchuivenBij();
    void maakSchuif (juce::Slider&, juce::Label&, NoteCanvas::Eigenschap, double min, double max,
                     double stap, const juce::String& suffix, const juce::String& tip);

    ToonvormProcessor& proc;
    ToonvormLook look;

    NoteCanvas canvas;
    LivePitchStrip live;

    // bovenste balk
    void laad (const juce::File&);

    juce::TextButton opnemen { "Opnemen" };
    juce::TextButton openKnop { "Openen" };
    juce::TextButton opslaanKnop { "Opslaan" };
    juce::TextButton afspeelKnop { "Afspelen" };
    std::unique_ptr<juce::FileChooser> openChooser;
    bool sleepErboven = false;
    juce::TextButton opToon { "Op toon" };
    juce::TextButton undoKnop { "Ongedaan" }, redoKnop { "Opnieuw" };
    juce::TextButton passendKnop { "Passend" }, wisKnop { "Wissen" };
    juce::ComboBox toonsoort, schaal;
    juce::Label statusLabel;

    // gereedschapsbalk
    juce::TextButton pitchKnop { "Pitch" }, tijdKnop { "Tijd" }, knipKnop { "Knip" };
    juce::Slider recht, overgang, formant;
    juce::Label rechtLabel { {}, "Rechttrekken" }, overgangLabel { {}, "Overgang" }, formantLabel { {}, "Formant" };
    juce::TextButton samenKnop { "Samenvoegen" };
    juce::ComboBox snapKeuze;
    SleepKnop midiKnop, audioKnop;

    juce::TooltipWindow tips { this, 600 };
    bool schuivenVerversen = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ToonvormEditor)
};
