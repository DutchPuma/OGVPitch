#!/usr/bin/env bash
# Bouwt OGV Pitch (VST3 + AU + Standalone) op je Mac.
#
# Gebruik:
#   ./build.sh                  snel: alleen voor deze Mac, zonder LTO (om te testen)
#   ./build.sh --release        voor iedereen: Apple Silicon + Intel, met LTO (voor de installer, duurt lang)
#   ./build.sh /pad/naar/JUCE   andere JUCE-map (kan samen met --release)
set -euo pipefail
# Werk altijd vanuit de map van dit script, waar de repo ook staat of gecloned is.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

RELEASE=0
JUCE_PATH="$HOME/JUCE"
for arg in "$@"; do
  case "$arg" in
    --release) RELEASE=1 ;;
    *)         JUCE_PATH="$arg" ;;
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

echo ""
echo "Klaar! De plugin staat nu hier:"
echo "  VST3: ~/Library/Audio/Plug-Ins/VST3/OGV Pitch.vst3"
echo "  AU:   ~/Library/Audio/Plug-Ins/Components/OGV Pitch.component"
echo "  App:  $BUILD_DIR/OGVPitch_artefacts/Release/Standalone/OGV Pitch.app"

# De app ook in Programma's zetten (handig voor FL Studio > Tools > External tools)
if [ -d "$BUILD_DIR/OGVPitch_artefacts/Release/Standalone/OGV Pitch.app" ]; then
  mkdir -p "$HOME/Applications"
  rm -rf "$HOME/Applications/OGV Pitch.app"
  cp -R "$BUILD_DIR/OGVPitch_artefacts/Release/Standalone/OGV Pitch.app" "$HOME/Applications/"
  echo "  En:   ~/Applications/OGV Pitch.app"
fi
echo ""
echo "Tip: zie je hem niet in Logic? Draai dan:  killall -9 AudioComponentRegistrar"
