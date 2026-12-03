// Instellingen die voor ALLE projecten gelden (niet per project), bijv. "uitleg niet meer tonen".
// Opgeslagen in ~/Library/Application Support/OGV Pitch/OGV Pitch.instellingen
#pragma once

#include <juce_data_structures/juce_data_structures.h>

class Instellingen
{
public:
    Instellingen()
    {
        juce::PropertiesFile::Options o;
        o.applicationName = "OGV Pitch";
        o.folderName = "OGV Pitch";
        o.osxLibrarySubFolder = "Application Support";
        o.filenameSuffix = ".instellingen";
        o.millisecondsBeforeSaving = 0;   // meteen opslaan
        bestand = std::make_unique<juce::PropertiesFile> (o);
    }

    bool uitlegVerborgen() const        { return bestand->getBoolValue ("uitlegVerbergen", false); }
    void zetUitlegVerborgen (bool ja)   { bestand->setValue ("uitlegVerbergen", ja); bestand->saveIfNeeded(); }

private:
    std::unique_ptr<juce::PropertiesFile> bestand;
};

// Eén gedeeld exemplaar voor alle OGV Pitch-vensters die open zijn
using GedeeldeInstellingen = juce::SharedResourcePointer<Instellingen>;
