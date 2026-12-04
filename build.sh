#!/usr/bin/env bash
# Bouwt OGV Pitch (VST3 + AU + Standalone) op je Mac.
#
# Gebruik:
#   ./build.sh                  snel: alleen voor deze Mac, zonder LTO (om te testen)
#   ./build.sh --release        voor uitdelen: Apple Silicon + Intel, met LTO (duurt lang)
#   ./build.sh /pad/naar/JUCE   andere JUCE-map (kan samen met --release)
#   ./build.sh --zonder-fl      FL Studio met rust laten (niet afsluiten en opnieuw openen)
#
# Draait FL Studio? Dan sluit dit script FL eerst netjes af (FL vraagt zelf of je wilt
# opslaan), bouwt de plugin en opent FL daarna weer met hetzelfde project. FL houdt een
# geladen plugin namelijk vast tot hij sluit, dus anders zie je de nieuwe versie niet.
set -euo pipefail
# Werk altijd vanuit de map van dit script, waar de repo ook staat of gecloned is.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

RELEASE=0
FL_HERLADEN=1
JUCE_PATH="$HOME/JUCE"
for arg in "$@"; do
  case "$arg" in
    --release)   RELEASE=1 ;;
    --zonder-fl) FL_HERLADEN=0 ;;
    *)           JUCE_PATH="$arg" ;;
  esac
done

if ! command -v cmake >/dev/null 2>&1; then
  echo "CMake ontbreekt. Installeer het met:  brew install cmake"
  exit 1
fi

if ! xcode-select -p >/dev/null 2>&1; then
  echo "De Xcode Command Line Tools ontbreken. Installeer ze met:  xcode-select --install"
  exit 1
fi

# ---------------------------------------------------------------------------
# FL Studio afsluiten (en na het bouwen weer openen)
# ---------------------------------------------------------------------------
FL_APP=""
FL_PROJECT=""
FL_MARKER=""

# Zoek het project dat FL net heeft opgeslagen (nieuwer dan het moment van afsluiten)
zoek_fl_project() {
  local f
  # 1. Spotlight (snel)
  if command -v mdfind >/dev/null 2>&1; then
    while IFS= read -r f; do
      if [ -f "$f" ] && [ "$f" -nt "$FL_MARKER" ]; then echo "$f"; return; fi
    done < <(mdfind 'kMDItemFSName == "*.flp"c && kMDItemFSContentChangeDate >= $time.now(-900)' 2>/dev/null)
  fi
  # 2. Zelf zoeken in de gebruikelijke mappen en op externe schijven
  local mappen=()
  for d in "$HOME/Documents" "$HOME/Music" "$HOME/Desktop" "$HOME/Downloads" /Volumes/*; do
    [ -d "$d" ] && mappen+=("$d")
  done
  [ "${#mappen[@]}" -eq 0 ] && return
  find "${mappen[@]}" -maxdepth 8 \( -name node_modules -o -name .git -o -name build \) -prune \
       -o -type f -iname "*.flp" -newer "$FL_MARKER" -print 2>/dev/null \
    | while IFS= read -r f; do printf '%s\t%s\n' "$(stat -f %m "$f")" "$f"; done \
    | sort -rn | head -n 1 | cut -f2-
}

heropen_fl() {
  [ -n "$FL_APP" ] || return 0
  echo ""
  if [ -n "$FL_PROJECT" ]; then
    echo "==> FL Studio weer openen met: $(basename "$FL_PROJECT")"
    open -a "$FL_APP" "$FL_PROJECT" || open -a "$FL_APP" || true
  else
    echo "==> FL Studio weer openen (geen opgeslagen project gevonden: open het zelf via File > Recent files)"
    open -a "$FL_APP" || true
  fi
  [ -n "$FL_MARKER" ] && rm -f "$FL_MARKER"
  FL_APP=""
}

if [ "$FL_HERLADEN" = "1" ]; then
  # het hoofdprogramma van FL Studio (bijv. "/Applications/FL Studio 2024.app/Contents/MacOS/OsxFL")
  FL_PID="$(pgrep -o -f '/FL Studio[^/]*\.app/Contents/MacOS/' || true)"
  if [ -n "$FL_PID" ]; then
    FL_EXE="$(ps -o comm= -p "$FL_PID" || true)"
    FL_APP_PAD="${FL_EXE%%.app/*}.app"
    if [ -d "$FL_APP_PAD" ]; then
      echo "==> FL Studio draait: eerst afsluiten, anders laadt FL de nieuwe plugin niet."
      echo "    Sla je project op als FL daarom vraagt."
      FL_MARKER="$(mktemp -t ogvpitch-fl)"
      FL_ID="$(defaults read "$FL_APP_PAD/Contents/Info" CFBundleIdentifier 2>/dev/null || true)"
      if [ -n "$FL_ID" ]; then
        osascript -e "tell application id \"$FL_ID\" to quit" >/dev/null 2>&1 || true
      else
        osascript -e "tell application \"$FL_APP_PAD\" to quit" >/dev/null 2>&1 || true
      fi

      # wachten tot FL echt dicht is (max. 3 minuten, zodat je rustig kunt opslaan)
      gewacht=0
      while kill -0 "$FL_PID" 2>/dev/null; do
        if [ "$gewacht" -ge 180 ]; then
          echo ""
          echo "FL Studio is niet afgesloten (heb je op Annuleren gedrukt?). Er is niets gebouwd."
          rm -f "$FL_MARKER"
          exit 1
        fi
        sleep 1
        gewacht=$((gewacht + 1))
      done
      echo "==> FL Studio is dicht"
      FL_APP="$FL_APP_PAD"
      FL_PROJECT="$(zoek_fl_project || true)"
      # wat er ook gebeurt (ook als het bouwen mislukt): FL gaat daarna weer open
      trap heropen_fl EXIT
    fi
  fi
fi

# JUCE's VST3-stap breekt op een ' in het pad (zoals in "fl vst's").
# Staat de projectmap op zo'n pad, dan bouwen we in een map zonder apostrof.
BUILD_DIR="build"
case "$PWD" in
  *"'"*)
    BUILD_DIR="$HOME/Library/Caches/OGVPitch-build"
    echo "==> Let op: je mapnaam bevat een ' -> bouwen in $BUILD_DIR"
    ;;
esac

if [ "$RELEASE" = "1" ]; then
  ARCHS="arm64;x86_64"; LTO=ON
  echo "==> Release-build: Apple Silicon + Intel, met LTO (dit duurt een tijdje)"
else
  ARCHS="$(uname -m)"; LTO=OFF
  echo "==> Snelle build: alleen $ARCHS, zonder LTO"
fi

cmake -S . -B "$BUILD_DIR" \
  -DCMAKE_BUILD_TYPE=Release \
  -DJUCE_DIR="$JUCE_PATH" \
  -DCMAKE_OSX_ARCHITECTURES="$ARCHS" \
  -DOGVPITCH_LTO="$LTO"

# De plugin heette eerst "Toonvorm": die oude versie weghalen, anders ziet FL hem dubbel.
rm -rf "$HOME/Library/Audio/Plug-Ins/VST3/Toonvorm.vst3" "$HOME/Library/Audio/Plug-Ins/Components/Toonvorm.component" 2>/dev/null || true

echo "==> Bouwen"
cmake --build "$BUILD_DIR" --config Release -j "$(sysctl -n hw.ncpu)"

# De losse app krijgt van JUCE alleen een linker-handtekening (flags=adhoc,linker-signed),
# zonder _CodeSignature. macOS keurt zo'n bundel af met "code has no resources but signature
# indicates they must be present", ook bij Rechtermuisknop > Open. Daarom ondertekenen we de
# bundel hier ad-hoc; notariseren doet dit project niet (de eerste start blijft dus een
# waarschuwing geven).
APP="$BUILD_DIR/OGVPitch_artefacts/Release/Standalone/OGV Pitch.app"
if [ -d "$APP" ]; then
  codesign --force --deep --sign - "$APP"
fi

echo ""
echo "Klaar! De plugin staat nu hier:"
echo "  VST3: ~/Library/Audio/Plug-Ins/VST3/OGV Pitch.vst3"
echo "  AU:   ~/Library/Audio/Plug-Ins/Components/OGV Pitch.component"
echo "  App:  $BUILD_DIR/OGVPitch_artefacts/Release/Standalone/OGV Pitch.app"

# De app ook in Programma's zetten (handig voor FL Studio > Tools > External tools)
if [ -d "$APP" ]; then
  mkdir -p "$HOME/Applications"
  rm -rf "$HOME/Applications/OGV Pitch.app"
  cp -R "$APP" "$HOME/Applications/"
  echo "  En:   ~/Applications/OGV Pitch.app"
fi
echo ""
echo "Tip: zie je hem niet in Logic? Draai dan:  killall -9 AudioComponentRegistrar"
