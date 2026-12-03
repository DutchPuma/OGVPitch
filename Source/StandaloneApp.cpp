// De losse app "OGV Pitch.app".
// Verschil met de standaard JUCE-app: als je hem een audiobestand meegeeft
// (bijvoorbeeld vanuit FL Studio > Tools, of met "Open met" in Finder),
// laadt hij dat bestand meteen.
#include "PluginProcessor.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_audio_plugin_client/juce_audio_plugin_client.h>
#include <juce_audio_plugin_client/Standalone/juce_StandaloneFilterWindow.h>

namespace
{
juce::StringArray bestandenUit (const juce::String& commandLine)
{
    juce::StringArray uit;
    juce::StringArray delen;
    delen.addTokens (commandLine, true);   // respecteert "aanhalingstekens"
    for (auto d : delen)
    {
        d = d.unquoted().trim();
        if (d.isEmpty() || d.startsWith ("-")) continue;
        juce::File f (d);
        if (juce::File::isAbsolutePath (d) && f.existsAsFile())
            uit.add (f.getFullPathName());
    }
    // hele regel als één pad (spaties zonder aanhalingstekens)
    if (uit.isEmpty())
    {
        const auto heel = commandLine.unquoted().trim();
        if (juce::File::isAbsolutePath (heel) && juce::File (heel).existsAsFile())
            uit.add (heel);
    }
    return uit;
}
} // namespace

class OGVPitchApp final : public juce::JUCEApplication
{
public:
    OGVPitchApp()
    {
        juce::PropertiesFile::Options opties;
        opties.applicationName = "OGV Pitch";
        opties.filenameSuffix = ".settings";
        opties.osxLibrarySubFolder = "Application Support";
        instellingen.setStorageParameters (opties);
    }

    const juce::String getApplicationName() override    { return "OGV Pitch"; }
    const juce::String getApplicationVersion() override { return JucePlugin_VersionString; }
    bool moreThanOneInstanceAllowed() override          { return false; }

    void initialise (const juce::String& commandLine) override
    {
        venster = std::make_unique<juce::StandaloneFilterWindow> (
            getApplicationName(), juce::Colour (0xff0b0f14),
            std::make_unique<juce::StandalonePluginHolder> (instellingen.getUserSettings(), false));
        venster->setVisible (true);
        openBestanden (commandLine);
    }

    // Tweede keer gestart met een bestand (of "Open met" terwijl de app al open is)
    void anotherInstanceStarted (const juce::String& commandLine) override
    {
        openBestanden (commandLine);
        if (venster != nullptr) venster->toFront (true);
    }

    void shutdown() override
    {
        venster = nullptr;
        instellingen.saveIfNeeded();
    }

    void systemRequestedQuit() override
    {
        if (venster != nullptr) venster->pluginHolder->savePluginState();
        quit();
    }

private:
    void openBestanden (const juce::String& commandLine)
    {
        const auto bestanden = bestandenUit (commandLine);
        if (bestanden.isEmpty() || venster == nullptr) return;

        if (auto* proc = dynamic_cast<ToonvormProcessor*> (venster->getAudioProcessor()))
        {
            juce::String fout;
            if (! proc->laadBestand (juce::File (bestanden[0]), fout))
                juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Kan niet laden", fout);
        }
    }

    juce::ApplicationProperties instellingen;
    std::unique_ptr<juce::StandaloneFilterWindow> venster;
};

#if JucePlugin_Build_Standalone
juce::JUCEApplicationBase* juce_CreateApplication();
juce::JUCEApplicationBase* juce_CreateApplication() { return new OGVPitchApp(); }
#endif
