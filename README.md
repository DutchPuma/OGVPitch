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
3. Pak de mint knop **Sleep naar FL** vast en sleep hem naar je playlist. Dan staat de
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

### Gereedschappen (tweede balk)

| Knop | Toets | Wat het doet |
|---|---|---|
| **Pitch** | 1 | Noten omhoog/omlaag slepen (klikt vast op de toonsoort, **Option ⌥** = vrij). Dubbelklik = op toon. |
| **Tijd** | 2 | Een noot in het midden pakken = verplaatsen in de tijd. Een **rand** pakken = langer of korter maken. Een noot die er direct tegenaan zit rekt mee. |
| **Knip** | 3 | Klik in een noot om hem op die plek in tweeën te knippen. |

### Tijdlijn (werkt zoals de FL-playlist)

| Wat | Hoe |
|---|---|
| Maten en tellen | De lineaal telt in **maten (1, 2, 3 ...)** op het tempo van je project, net als FL. Het raster toont maten, tellen en stappen. |
| Positie kiezen | **Klik of sleep in de lineaal**: het mint driehoekje is waar ▶ Afspelen begint. **Home** = naar het begin, **End** = naar de laatste noot. |
| Tijdselectie | **Cmd + slepen in de lineaal**: alle noten in dat stuk worden geselecteerd. Dubbelklik in de lineaal of **Esc** haalt hem weg. |
| Zoomen | **Cmd + scrollen** (rond de muis), **Page Up / Page Down**, of knijpen op het trackpad |
| Zoomen op een vak | **Cmd + rechts slepen**. Cmd + rechtsklik zonder slepen = terug naar de vorige zoom. |
| Zoomen op de selectie | **Shift + Z** |
| Schuifbalk bovenaan | Sleep de greep om te scrollen, sleep een **rand** om te zoomen, en klik ernaast om ernaartoe te springen. Je ziet er al je noten klein in. |
| Schuiven | Scrollen = omhoog/omlaag, **Shift + scrollen** = links/rechts, **middelste muisknop slepen** = alle kanten op |
| Snap | Keuzemenu in de tweede balk: uit, stap (1/16), halve tel, tel of maat. Geldt voor verplaatsen, oprekken, knippen en de positie. **Option (Alt)** ingedrukt = tijdelijk vrij. |

Een plugin kan de afspeelpositie van FL zelf niet verzetten. Klikken in de lineaal kiest
dus waar **▶ Afspelen in OGV Pitch** begint. Net als in FL springt de marker na het stoppen
terug naar waar je op play drukte (zowel bij ▶ Afspelen als bij afspelen in FL).

### Schuiven

Ze werken op de geselecteerde noten, of op alles als er niets geselecteerd is. Als je een
noot selecteert, laten de schuiven de waarde van die noot zien.

| Schuif | Wat het doet |
|---|---|
| **Rechttrekken** | Vibrato en uitschieters binnen de noot rechttrekken (0–100 %) |
| **Overgang** | Hoe lang de toon vanaf de vorige noot glijdt (0 = natuurlijk, tot 400 ms). In de noot zie je een mint wigje. |
| **Formant** | Klankkleur: min = donkerder en voller, plus = lichter en jonger. De toon blijft hetzelfde. Dubbelklik zet hem terug op 0. |

### Klaar? Sleep het resultaat in je playlist

Pak de mint knop **Sleep naar FL** (rechts in de tweede balk) vast en laat hem los in je
playlist. Dan staat de bewerkte zang erin als nieuwe clip.

- Opgenomen vanaf je playlist? Het bestand begint bij het **begin van je nummer**. Laat het dus
  los bij **maat 1**, dan valt alles precies op de goede plek.
- Ingesleept bestand? Dan begint het waar het originele bestand begon.
- Elke keer slepen maakt een **nieuw** bestand in **Muziek → OGV Pitch**, zodat FL het altijd
  terugvindt. Klikken op de knop = zelf kiezen waar je het opslaat.
- **MIDI** werkt hetzelfde, maar dan met de melodie als noten.

### Spatiebalk

De **spatiebalk is van FL**: die speelt je project af, ook als OGV Pitch open staat. OGV Pitch
doet er zelf niets mee, zodat één toets nooit twee dingen tegelijk doet. Wil je alleen de
bewerkte zang horen, gebruik dan **▶ Afspelen**. Druk je daarna op play in FL, dan stopt
▶ Afspelen vanzelf. (In de losse OGV Pitch-app, zonder FL, werkt de spatiebalk wel voor
▶ Afspelen.)

### Uitleg-vak uitzetten

Het grote uitleg-vak in het midden heeft rechtsboven een **kruisje** (alleen nu weg) en
onderaan **Niet meer tonen**. Kies je dat laatste, dan komt het vak nooit meer terug, ook niet
in nieuwe projecten. Je ziet dan alleen nog een klein regeltje linksboven, en alleen als er
echt iets is, zoals "Ik hoorde geen zang". Wil je het vak terug? Klik met rechts in het
notenscherm en kies **Uitleg weer tonen**.

### Venster vrij schalen

Sleep aan de **hoek rechtsonder** (of aan de rand van het FL-venster) om OGV Pitch zo groot of
klein te maken als je wilt, tot 560 × 380. Maak je hem smaller, dan schuiven de knoppen
vanzelf door naar een extra rij. Is hij laag, dan wordt de live-strook kleiner of verdwijnt
hij. Het formaat wordt per project onthouden.

### Overige bediening

| Wat | Hoe |
|---|---|
| Alles (of de selectie) op toon | Knop **Op toon** |
| Noten samenvoegen | Selecteer ze en druk op **Samenvoegen** (of **J**) |
| Meer opties (octaaf, overgang, formant, knippen, timing terugzetten) | **Rechtermuisklik** op een noot |
| Meerdere noten kiezen | Shift-klik, of een vak trekken over lege ruimte |
| Alles selecteren | Cmd+A |
| Per halve toon / per 10 cent | Pijltjes ↑↓ / Option+↑↓ |
| Alles van een noot terug naar origineel | Backspace |
| Ongedaan maken / opnieuw | Cmd+Z / Cmd+Shift+Z |
| Hoogte zoomen | Option + scrollen |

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
- Een ingesleept bestand wordt omgezet naar mono, op de sample rate van FL.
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

De test draaien:

```bash
g++ -O2 -std=c++17 tests/core_test.cpp Source/PitchCore.cpp -o /tmp/toonvorm_test && /tmp/toonvorm_test
```

### Ideeën voor een volgende versie

- Volume per noot
- Meerdere noten tegelijk verplaatsen in de tijd (nu één tegelijk)
- Een **ARA**-versie, zodat FL de audio direct doorgeeft en "opnemen" niet meer nodig is
