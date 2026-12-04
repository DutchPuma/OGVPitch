# OGV Pitch — grafische pitch-editor (VST3 / AU / app)

Je eigen pitch-correctie voor FL Studio. Je ziet elke gezongen noot als een blokje en
kunt hem met de muis naar de juiste toon slepen. De klankkleur van de stem (de formanten)
blijft daarbij behouden, dus geen chipmunk-geluid.

## Bouwen (Mac)

Nodig: macOS 11 of nieuwer, de Xcode Command Line Tools en CMake.

```bash
xcode-select --install      # alleen als je die nog niet hebt
brew install cmake          # alleen als je die nog niet hebt

git clone https://github.com/DutchPuma/OGVPitch.git
cd OGVPitch
bash build.sh
```

JUCE hoef je niet apart te installeren: staat er geen JUCE in `~/JUCE`, dan haalt CMake
JUCE 8.0.13 zelf op. Heb je JUCE ergens anders staan, geef dat pad dan mee als
`bash build.sh /pad/naar/JUCE`. Een universele build (Apple Silicon + Intel, met LTO) maak je
met `bash build.sh --release`.

Waar je de repo ook neerzet, het maakt niet uit: `build.sh` werkt altijd vanuit de map van
het script en bouwt in `build/` daarnaast. Bevat je pad een apostrof, dan bouwt hij in
`~/Library/Caches/OGVPitch-build`, want daar loopt JUCE's VST3-stap op vast.

Daarna staat de plugin in `~/Library/Audio/Plug-Ins/VST3/OGV Pitch.vst3` (en als AU), en de losse app in `~/Applications/OGV Pitch.app`.
Stond er nog een oude versie met de naam "Toonvorm" in je plugin-mappen? `build.sh` haalt die
automatisch weg, zodat je hem niet dubbel ziet.
Zoek in FL Studio opnieuw naar plugins (**Options → Manage plugins → Find installed plugins**)
en zet een sterretje bij **OGV Pitch**.

### Opnieuw bouwen terwijl FL Studio open staat

FL houdt een geladen plugin vast tot FL sluit, dus een nieuwe versie zie je pas na een
herstart van FL. `build.sh` regelt dat zelf:

1. Draait FL Studio, dan vraagt het script FL om af te sluiten. FL vraagt zelf of je je
   project wilt opslaan: kies **Ja**.
2. De plugin wordt gebouwd.
3. FL Studio gaat weer open, met het project dat je net hebt opgeslagen. Ook als het bouwen
   mislukt gaat FL weer open (dan met de oude versie).

Druk je in FL op **Annuleren**, dan wacht het script maximaal 3 minuten en stopt dan zonder
te bouwen. Wil je FL met rust laten? Gebruik dan `bash build.sh --zonder-fl`.

## Gebruiken in FL Studio

### Manier 1: vanaf je playlist (aanbevolen)

1. Zet **OGV Pitch** op een mixer-track, en zorg dat je vocal-clip naar die track gaat.
   Dubbelklik op de clip in de playlist en zet rechtsboven het mixer-tracknummer op die track.
2. Druk in FL op **play** en laat het stuk met zang één keer afspelen. OGV Pitch luistert
   **vanzelf** mee, je hoeft niets aan te klikken.
3. Druk op **stop**. Na een paar seconden verschijnen je noten, op dezelfde tijd als in je
   playlist.
4. Bewerk. Als je weer op play drukt, hoor je meteen de bewerkte versie op die plek.

Goed om te weten:
- Begin je halverwege met afspelen, of speel je later een ander stuk af? Elk stuk komt op
  de goede plek. Druk wel eerst op **Nieuwe opname** als er al noten staan.
- Hoorde OGV Pitch niets (bijvoorbeeld omdat de clip naar een andere mixer-track gaat)?
  Dan zie je **"Ik hoorde geen zang"** en staat hij meteen weer klaar.
- Schuif je de clip later in de playlist? Druk dan op **Nieuwe opname** en speel hem
  opnieuw af.
- Druk je op **Stop** in OGV Pitch voordat er iets is afgespeeld, dan zet je het
  meeluisteren uit. Met **Opnemen** zet je het weer aan.

### Manier 2: een bestand erin slepen

1. Sleep een audiobestand (wav, mp3, flac, aiff) uit de **FL-browser** of uit **Finder**
   in het OGV Pitch-venster, of klik op **Openen**.
2. Bewerk, en luister met **▶ Afspelen**. Klik in de tijdbalk
   bovenaan om te kiezen waar het afspelen begint.
3. Pak de **golfvorm** (naast **Export naar playlist**, bovenste balk) vast en sleep hem naar je playlist. Dan staat de
   bewerkte zang erin als nieuwe clip.

> Waarom kan ik een clip niet rechtstreeks uit de playlist in OGV Pitch slepen?
> Daarvoor is **ARA** nodig, en dat heeft FL Studio (nog) niet. Manier 1 is het
> alternatief: je drukt alleen op play.

### Manier 3: vanuit het klikmenu van je clip in FL Studio

FL Studio laat andere makers geen eigen regels toevoegen aan het klikmenu van een audio-clip
(daar staan alleen FL's eigen tools). Wel kun je OGV Pitch als **externe audio-editor**
instellen, zodat FL hem opent met de sample van je clip:

1. In FL: **Tools → External tools…**
2. Klik op een lege regel in de lijst. Kies bij **File location** het bestand
   `~/Applications/OGV Pitch.app` en zet de naam op **OGV Pitch**.
3. Kies **Launch with sample**.
   - Zet je ook **Default editor** aan, dan opent **Edit sample** in het clipmenu
     voortaan OGV Pitch in plaats van Edison.
   - Laat je dat uit, dan staat **OGV Pitch** in het menu **Tools**.
4. Bewerk in OGV Pitch en klik op **Opslaan**. De bewerkte zang wordt teruggeschreven in
   hetzelfde bestand, en het origineel blijft ernaast staan als "(origineel)". Laat FL het
   geluid daarna opnieuw laden (kanaalinstellingen → klik met rechts op het geluid → Reload).
   Is de sample geen WAV of AIFF, dan komt er een nieuw WAV-bestand naast te staan, dat je
   in je playlist sleept.

### De vier menubalken

Alle knoppen staan op een **vaste plek**: ze verspringen niet als je het venster groter of
kleiner maakt.

| Balk | Wat erin staat |
|---|---|
| **1 — bestand en export** | Opnemen, Openen, Opslaan, **Export naar playlist** + de golfvorm, MIDI, statusregel |
| **2 — toonsoort en bewerken** | Schaal, grondtoon, Op toon, Auto + Sterkte, Snap, Samenvoegen, Ongedaan/Opnieuw, Passend, Wissen |
| **3 — gereedschap** | Afspelen, Pitch/Tijd/Knip, de schuiven (Rechttrekken, Overgang, Formant, Vibrato) |
| **4 — volume en macro** | Volume, Fade in, Fade uit per noot, en de Macro (Op toon %, Drift %) |

### Gereedschappen (derde balk)

| Knop | Toets | Wat het doet |
|---|---|---|
| **Pitch** | 1 | Noten omhoog/omlaag slepen (klikt vast op de toonsoort, **Option ⌥** = vrij). Dubbelklik = op toon. |
| **Tijd** | 2 | Een noot in het midden pakken = verplaatsen in de tijd. Een **rand** pakken = langer of korter maken. Een noot die er direct tegenaan zit rekt mee. |
| **Knip** | 3 | Klik in een noot om hem op die plek in tweeën te knippen. |

### Auto-correctie

Klik op **Auto** (bovenin, naast Op toon). OGV Pitch doet dan in één keer:

1. **Toonsoort herkennen** uit je zang (lange noten tellen zwaarder) en die invullen bij
   Schaal en Grondtoon. In de statusregel zie je welke het is. Twijfelt hij, dan staat er
   "check even" bij.
2. **Elke noot op de goede toon zetten** in die toonsoort.
3. **Een beetje rechttrekken**, net zoveel als past bij de Sterkte.

Met de schuif **Sterkte** kies je hoe hard hij corrigeert. Schuiven past het meteen aan:
- **~40 %**: subtiel. Noten schuiven een stuk richting de toon en vibrato blijft.
- **~70 %** (standaard): natuurlijk, maar strak op toon.
- **100 %**: hard, zonder wiebelen (de "robot-sound").

Werkt op de **selectie**, of op alles als er niets geselecteerd is. Ongedaan maken (Cmd+Z)
werkt gewoon. Kiest hij ergens de verkeerde toon, versleep die noot dan zelf. Klopt de
toonsoort niet, kies dan zelf de goede bij Schaal en Grondtoon en schuif even aan Sterkte.

### Tijdlijn (werkt zoals de FL-playlist)

| Wat | Hoe |
|---|---|
| Maten en tellen | De lineaal telt in **maten (1, 2, 3 ...)** op het tempo van je project, net als FL. Het raster toont maten, tellen en stappen. |
| Positie kiezen | **Klik in de lineaal**: het mint driehoekje is waar ▶ Afspelen begint. **Home** = naar het begin, **End** = naar de laatste noot. |
| Stuk highlighten (lus) | **Slepen in de lineaal**, net als in de FL-playlist. Zie hieronder. Dubbelklik in de lineaal of **Esc** haalt hem weg. |
| Zoomen | **Cmd + scrollen** (rond de muis), **Page Up / Page Down**, of knijpen op het trackpad |
| Zoomen op een vak | **Cmd + rechts slepen**. Cmd + rechtsklik zonder slepen = terug naar de vorige zoom. |
| Zoomen op de selectie | **Shift + Z** |
| Schuifbalk bovenaan | Sleep de greep om te scrollen, sleep een **rand** om te zoomen, en klik ernaast om ernaartoe te springen. Je ziet er al je noten klein in. |
| Schuiven | Scrollen = omhoog/omlaag, **Shift + scrollen** = links/rechts, **middelste muisknop slepen** = alle kanten op |
| Snap | Keuzemenu in de middelste balk: uit, stap (1/16), halve tel, tel of maat. Geldt voor verplaatsen, oprekken, knippen en de positie. **Option (Alt)** ingedrukt = tijdelijk vrij. |

Een plugin kan de afspeelpositie van FL zelf niet verzetten. Klikken in de lineaal kiest
dus waar **▶ Afspelen in OGV Pitch** begint. Net als in FL springt de marker na het stoppen
terug naar waar je op play drukte (zowel bij ▶ Afspelen als bij afspelen in FL).

#### Een stuk highlighten: lus en fragment exporteren

Sleep in de lineaal over het stuk dat je wilt. Het wordt mint gekleurd, met haakjes aan de
randen, en de noten in dat stuk worden geselecteerd. Dan:

- **Afspelen herhaalt alleen dat stuk** (een lus), met ▶ Afspelen en ook als FL afspeelt met
  een ingesleept bestand. Het afspelen begint aan het begin van de lus.
- **De golfvorm bovenin laat alleen dat stuk zien**, in oranje met "LUS x s" erbij.
- **Slepen naar je playlist geeft alleen dat fragment** (een bestand "fragment" in
  Muziek → OGV Pitch). Handig voor losse adlibs of één zin. Laat het los waar je het hebben wilt.
- Dubbelklik in de lineaal of **Esc**: lus weg, alles weer de hele zang.

Zang die je vanaf de playlist hebt opgenomen speelt in FL mee op de plek van FL zelf. Daar
kan OGV Pitch FL niet laten herhalen: gebruik dan ▶ Afspelen om de lus te horen, of de
loop van FL zelf.

### Schuiven

Ze werken op de geselecteerde noten, of op alles als er niets geselecteerd is. Als je een
noot selecteert, laten de schuiven de waarde van die noot zien.

| Schuif | Wat het doet |
|---|---|
| **Rechttrekken** | Vibrato en uitschieters binnen de noot rechttrekken (0–100 %) |
| **Overgang** | Hoe lang de toon vanaf de vorige noot glijdt (0 = natuurlijk, tot 400 ms). In de noot zie je een mint wigje. |
| **Formant** | Klankkleur: min = donkerder en voller, plus = lichter en jonger. De toon blijft hetzelfde. Dubbelklik zet hem terug op 0. |
| **Vibrato** | Hoeveel vibrato er blijft: 0 % = weg, 100 % = zoals gezongen, 200 % = dubbel zo veel. Dubbelklik zet hem terug op 100 %. |
| **Volume** | Volume van de noot, −24 tot +12 dB (0 = zoals gezongen). In de noot staat dan bv. "−6.0 dB". Dubbelklik = 0. |
| **Fade in / Fade uit** | De noot zacht laten beginnen of uitklinken (0–2000 ms). |

### Macro (vierde balk)

Zoals de "Correct Pitch"-macro in Melodyne, met twee losse knoppen. Gebruikt de toonsoort
uit de tweede balk en werkt op de selectie (of alles):

- **Op toon**: hoeveel het midden van elke noot naar de juiste toon gaat. 0 % = zoals
  gezongen, 100 % = precies op toon.
- **Drift**: hoeveel het langzame wiebelen binnen de noot wordt rechtgetrokken. Vibrato
  blijft (dat regel je met de Vibrato-schuif).

Schuiven past het meteen toe en gaat steeds uit van wat er gezongen is, dus 50 % na 100 %
is gewoon 50 %. Verschil met **Auto**: Auto doet beide met één knop; de macro laat je ze
apart kiezen.

Verschil met Rechttrekken: **Rechttrekken** haalt alles weg wat de toon laat zweven (ook langzaam
afzakken), **Vibrato** werkt alleen op het snelle trillen en kan het ook groter maken.

### Klaar? Sleep het resultaat in je playlist

In de bovenste balk staat **Export naar playlist** met daarnaast een **mini-golfvorm** van je
getunede zang. Pak de golfvorm (of de knop) vast en laat hem los in je playlist. Dan staat de
bewerkte zang erin als nieuwe clip. Klik je er alleen op, dan knippert de golfvorm om te laten
zien wat je moet slepen. Een plugin kan zelf niets in de playlist van FL zetten, slepen is dus
de snelste weg.

- Opgenomen vanaf je playlist? Het bestand begint bij het **begin van je nummer**. Laat het dus
  los bij **maat 1**, dan valt alles precies op de goede plek.
- Ingesleept bestand? Dan begint het waar het originele bestand begon.
- Elke keer slepen maakt een **nieuw** bestand in **Muziek → OGV Pitch**, zodat FL het altijd
  terugvindt. Zelf kiezen waar je het opslaat: rechtermuisklik in het notenscherm →
  **Exporteer als audio**.
- **MIDI** gaat hetzelfde, maar dan met de melodie als noten. Die export gaat altijd over de
  hele opname, ook als er een lus staat.

### Spatiebalk

De **spatiebalk is van FL**. FL pakt hem altijd zelf, ook als het OGV Pitch-venster voorop
staat; een plugin kan dat niet tegenhouden. OGV Pitch volgt dan FL. Een **ingesleept bestand**
speelt mee vanaf de marker in OGV Pitch (klik in de lineaal om die te verzetten) en speelt gewoon
door, ook als FL op **PAT** staat en het patroon steeds opnieuw begint.

Wil je alleen de bewerkte zang horen, zonder dat FL meeloopt, gebruik dan **▶ Afspelen** in
OGV Pitch. Druk je daarna op play in FL, dan stopt ▶ Afspelen vanzelf. (In de losse OGV
Pitch-app, zonder FL, bedient de spatiebalk wel ▶ Afspelen.)

### Uitleg-vak uitzetten

Het grote uitleg-vak in het midden heeft rechtsboven een **kruisje** (alleen nu weg) en
onderaan **Niet meer tonen**. Kies je dat laatste, dan komt het vak nooit meer terug, ook niet
in nieuwe projecten. Je ziet dan alleen nog een klein regeltje linksboven, en alleen als er
echt iets is, zoals "Ik hoorde geen zang". Wil je het vak terug? Klik met rechts in het
notenscherm en kies **Uitleg weer tonen**.

### Venster vrij schalen

Sleep aan de **hoek rechtsonder** (of aan de rand van het FL-venster) om OGV Pitch zo groot of
klein te maken als je wilt, vanaf **660 × 440**. De knoppen blijven op hun vaste plek staan:
is het venster smaller dan de vier balken samen (ongeveer 1500 px), dan schaalt de bovenbalk in
zijn geheel mee naar beneden, zodat er niets wegvalt. Op het minimumformaat zijn de knoppen
daardoor wel klein. Is hij laag, dan wordt de live-strook kleiner of verdwijnt hij. Het formaat
wordt per project onthouden.

### Overige bediening

| Wat | Hoe |
|---|---|
| Alles (of de selectie) op toon | Knop **Op toon** |
| Noten samenvoegen | Selecteer ze en druk op **Samenvoegen** (of **J**) |
| Meer opties | **Rechtermuisklik** op een noot (zie hieronder) |
| Meerdere noten kiezen | Shift-klik, of een vak trekken over lege ruimte |
| Alles selecteren | Cmd+A |
| Per halve toon / per 10 cent | Pijltjes ↑↓ / Option+↑↓ |
| Noot dempen / weer laten klinken | Backspace of Delete |
| Bewerking kopiëren / plakken | Cmd+C / Cmd+V |
| Tijd kwantiseren (op het raster) | Q |
| Knipmodus aan/uit | C |
| Ongedaan maken / opnieuw | Cmd+Z / Cmd+Shift+Z |
| Hoogte zoomen | Option + scrollen |

### Rechtermuisklik-menu

Werkt op de geselecteerde noten, of op alles als niets geselecteerd is.

| Optie | Wat het doet |
|---|---|
| **Ongedaan maken / Opnieuw** | Zelfde als Cmd+Z / Cmd+Shift+Z |
| **Bewerking kopiëren / plakken** | Neemt de instellingen van een noot over (rechttrekken, vibrato, formant, overgang, gedempt, en of hij op toon stond) en zet ze op andere noten |
| **Dempen** | De noot klinkt niet meer, maar blijft grijs doorgestreept staan. Nog een keer = weer terug |
| **Tijd kwantiseren** | Zet het begin van de noten op het raster van **Snap** (staat Snap uit, dan op 1/16). Is de noot lang genoeg, dan komt ook het eind op het raster; anders blijft de lengte zoals hij was |
| **Op toon trekken** | Zelfde als de knop Op toon |
| **Wiebelen (toon)** | Niet / half / helemaal rechttrekken |
| **Vibrato** | 0 %, 50 %, 100 %, 150 % of 200 % |
| **Overgang / Formant / Octaaf** | Snelle standaardwaarden |
| **Knipmodus** | Wisselt naar het knipgereedschap (of terug) |
| **Knip hier / Samenvoegen / Timing terugzetten** | Noten knippen, samenvoegen, of de tijdbewerking ongedaan maken |
| **Vastklikken aan toonsoort** | Aan: noten klikken alleen vast op tonen uit de toonsoort. Uit: op elke halve toon |
| **Toonsoort** | Kies Majeur of Mineur en de grondtoon, of Chromatisch |
| **Snap (raster)** | Zelfde als de snap-keuze in de balk |
| **Exporteer als audio / MIDI** | Opslaan om in je playlist of piano roll te zetten (slepen met de golfvorm of **MIDI** kan ook) |
| **Alles terug naar origineel** | Alle bewerkingen van de noot weg |

Een plugin kan in FL niet zelf iets in de playlist, de piano roll of het klembord van FL zetten.
Daarom gaat dat via exporteren of slepen.

Kies bovenin de **schaal** (Majeur/Mineur) en de **grondtoon** van je beat. Dan klikken
noten alleen vast op tonen die in de toonsoort passen. Bij **Chromatisch** klikken ze
op elke halve toon vast.

### In beeld

- **Oranje blokjes**: de noten. De naam staat erin, en de afwijking in cent als die
  groter is dan 5 cent.
- **Grijze lijn**: wat er echt gezongen is, op de originele plek.
- **Mint lijn**: wat je na de bewerking hoort, op de nieuwe plek.
- **Stippellijn**: de oorspronkelijke plek (toon en tijd) van een bewerkte noot.
- **F+2** in een noot: de formant is verschoven.
- **Live** (onderin): de toon die nu binnenkomt. Mint betekent zuiver (minder dan 15 cent
  ernaast), amber betekent ernaast.

Notennamen volgen FL Studio: MIDI 60 = C5.

### Goed om te weten

- De opname en je bewerkingen worden **in je FL-project opgeslagen** (verliesvrij als FLAC).
- **Schuif je de vocal-clip** in de playlist naar een andere plek, of verander je hem?
  Neem dan opnieuw op: OGV Pitch speelt de bewerkte versie af op de plek waar hij
  opgenomen is.
- Werkt voor **één stem tegelijk** (lead, adlib, enz.), niet voor akkoorden of een hele mix.
- Maximaal 10 minuten per OGV Pitch.
- **Stereo blijft stereo.** Links en rechts worden met precies dezelfde pitch-markers bewerkt,
  dus het stereobeeld (panning, stereo-galm, dubbels) blijft zoals het was.
- Een ingesleept bestand met een andere sample rate dan FL wordt netjes omgezet (zonder
  aliasing of doffe hoogte). **Opslaan** schrijft het terug op de sample rate en met het aantal
  kanalen van het origineel.
- Heb je maar een stuk van je nummer laten meespelen bij het opnemen? Dan klinkt de rest
  gewoon zoals hij binnenkomt (die wordt niet stil gemaakt).
- Bewerk je terwijl het afspeelt, dan vloeit de nieuwe versie zacht in (geen tik).
- Exporteren (slepen naar FL) gebeurt in **32-bit float**: een noot die na het verschuiven
  boven 0 dB uitkomt wordt niet afgekapt.
- Verander je de sample rate van FL na het opnemen, dan speelt OGV Pitch het origineel af
  tot je hem terugzet.

## Hoe het werkt (voor later)

| Bestand | Wat het doet |
|---|---|
| `Source/PitchCore.*` | De rekenkern, los van JUCE: pitch meten (YIN), noten opknippen, knippen en samenvoegen, een tijdkaart voor verplaatsen en oprekken, overgangen, en pitch, timing en formant verschuiven met TD-PSOLA. Stukken die je niet aanraakt blijven bit-voor-bit origineel. |
| `Source/PluginProcessor.*` | Opnemen op de FL-tijdlijn, analyse en render op een achtergrondthread, afspelen, opslaan in het project. |
| `Source/NoteCanvas.*` | Het notenscherm (tekenen, slepen, menu's). |
| `Source/LivePitchStrip.h` | De live pitch-grafiek. |
| `Source/Theme.h` | Kleuren en look. |
| `tests/core_test.cpp` | Test van de rekenkern met een nagemaakte stem. |
| `tests/harness.cpp` | Test van de hele plugin zonder FL: meet toonhoogte, volume en klankkleur t.o.v. een "echt gezongen" ideaal, stereo, sample rate, opslaan, tikken, transport, lus en zoomen. Bouwen met `tests/bouw_harness.sh` (Linux). |

De test van de rekenkern draaien:

```bash
g++ -O2 -std=c++17 tests/core_test.cpp Source/PitchCore.cpp -o /tmp/toonvorm_test && /tmp/toonvorm_test
```

#### Gemeten geluidskwaliteit (test-harnas)

| Wat | Resultaat |
|---|---|
| Toonhoogte na verschuiven (-12 t/m +12 halve tonen) | binnen 0,1 cent |
| Klankkleur t.o.v. dezelfde stem echt op die toon gezongen | 0 – 2,7 dB spectraal verschil |
| Formant ±3 t.o.v. een stem met echt verschoven formanten | 0,4 – 2,2 dB (zonder bewerking: 2 – 6 dB) |
| Vibrato na verschuiven | diepte binnen ~1,5 cent van het ideaal |
| Onbewerkte stukken | bit-voor-bit het origineel |
| Stereobeeld na verschuiven | 120 dB scheiding (blijft exact) |
| Sample rate omzetten (48 → 44,1 kHz) | aliasing -96 dB, hoogte vlak tot ~20 kHz |
| Opslaan in het origineel (48 kHz in 44,1 kHz-project) | 107 dB signaal/verschil (tot 19 kHz) |
| Bewerken tijdens afspelen | geen tik (was 25× te hoog) |
| **Echte zang** (3 acapella's, R&B/pop, elk ~4 min) | |
| Volume na verschuiven (−7 t/m +7) | binnen 0,2 dB van het origineel (was tot −3 dB) |
| Toonhoogte na verschuiven | mediaan 2,5–3,5 cent: even goed als de meetnauwkeurigheid zelf |
| Adem en s-klanken buiten noten | ongemoeid (niveau ±0,05 dB) |
| Tikken | geen (1,01–1,03× het origineel) |
| Analyse van 4 minuten zang | blijft niet hangen; ~18 s op een trage testcomputer |
| Zachte uitklinkers (bv. Whitney, 0:39) | worden nu meegenomen (stiltegrens −40 dB onder de luidste plek, was −28 dB) |
| **Adem en s-klanken binnen een noot** | |
| Hese stem, adem die niet meepulseert | blijft adem: "zoem" 0,00–0,03 (zonder scheiding 0,29–0,62); klankkleur 1,2–1,9 dB van ideaal (was 1,8–2,6) |
| Adem die op de stembanden meepulseert (echte zang) | pulseert mee op de nieuwe toon (0,69/0,74), niet op de oude (0,00) |
| **Meerdere stemmen** (Dru Hill, groep) | sprongen van een octaaf tussen aansluitende noten: 37 → 25 |
| Render van een hele song (272 s, stereo), eerste keer | ~5 s; daarna ~1,5 s (de scheiding wordt bewaard) |

Hoge noten (boven ~400 Hz) een flink stuk verschuiven blijft lastiger: zo'n stem "vertelt"
maar om de paar honderd Hz iets over zijn klankkleur, dus dat volume kan een paar dB afwijken.
Dat geldt voor elke pitch-editor die de klankkleur bewaart.

#### Adem en s-klanken binnen een noot

Een noot is niet alleen toon: er zit adem in, en soms een "s" of "f" midden in. Als je die
mee door PSOLA haalt, gaat adem zoemen op de toon en schuift een "s" mee. OGV Pitch haalt
daarom per stukje van 46 ms de toon uit het spectrum (alles wat bij k × de grondtoon duidelijk
boven de ruis uitsteekt) en laat de ruis staan. Maar echte adem wordt door de stembanden in
pulsjes geknipt (één per trilling); die moet juist **mee** met de nieuwe toon, anders pulseert
het hoog nog op de oude toon. Dat wordt per stukje gemeten: pulserende ruis gaat mee, de rest
(een "s", fluisteradem) blijft ongemoeid.

Gemeten op Whitney (−5): het hoog (5–10 kHz) pulseert op de nieuwe toon 0,34 en op de oude
0,02. Ter vergelijking: zonder scheiding 0,36 / 0,00, Melodyne 0,18 / 0,02.

#### Vergelijking met Melodyne (Whitney 0:30–1:15, −5 halve tonen)

Zelfde metingen op beide uitkomsten:

| | OGV Pitch | Melodyne 5 |
|---|---|---|
| Toonhoogte, mediaan / 99 % | 2,3 / 30,7 cent | 1,9 / 69,7 cent |
| Klankkleur t.o.v. origineel (formanten) | 2,4 dB | 4,4 dB |
| Hoog 12–20 kHz | −0,8 dB | −15 dB |
| Volumeschommeling (p90–p10) | 0,9 dB | 1,0 dB |

Wat cijfers niet vangen (hoe natuurlijk het klinkt) moet je met je oren beslissen.

### Ideeën voor een volgende versie

- Heel hese/fluisterende zang wordt nog niet als toon herkend (een kunstmatige hese stem met
  veel adem gaf 0 noten): de toonherkenning ruisbestendiger maken
- Meerdere noten tegelijk verplaatsen in de tijd (nu één tegelijk)
- Een **ARA**-versie, zodat FL de audio direct doorgeeft en "opnemen" niet meer nodig is
