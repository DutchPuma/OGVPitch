#!/usr/bin/env bash
# Bouwt en draait het test-harnas: de echte OGV Pitch-processor zonder FL, met metingen van
# de geluidskwaliteit (toonhoogte, volume, klankkleur, stereo, sample rate, tikken, transport).
#
# Werkt op Linux (met X11/freetype-headers; draaien met xvfb-run als er geen scherm is).
#   JUCE_DIR=~/JUCE bash tests/bouw_harness.sh          bouwen
#   xvfb-run -a /tmp/ogv-harnas/harness                  draaien
#   xvfb-run -a /tmp/ogv-harnas/harness breed            volumetest met een stem met brede formanten
set -e
cd "$(dirname "$0")/.."
J="${JUCE_DIR:-$HOME/JUCE}/modules"
UIT="${UIT:-/tmp/ogv-harnas}"
mkdir -p "$UIT/mods" "$UIT/src"
D='-DJUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 -DJUCE_STANDALONE_APPLICATION=1 -DJUCE_ALSA=0 -DJUCE_JACK=0 -DJUCE_USE_CURL=0
   -DJUCE_WEB_BROWSER=0 -DJUCE_PLUGINHOST_VST3=0 -DJUCE_PLUGINHOST_LADSPA=0 -DJUCE_PLUGINHOST_LV2=0 -DJUCE_USE_XRANDR=0
   -DJUCE_USE_XINERAMA=0 -DJUCE_USE_XSHM=0 -DJUCE_USE_XRENDER=0 -DJUCE_USE_XCURSOR=0 -DJUCE_DISPLAY_SPLASH_SCREEN=0
   -DJucePlugin_Build_Standalone=0 -DNDEBUG=1 -DJUCE_MODAL_LOOPS_PERMITTED=1'
CXX="g++ -std=c++17 -O2 -fPIC -I$J -I/usr/include/freetype2 $D"

# JUCE-modules (eenmalig)
for m in juce_core juce_events juce_data_structures juce_graphics juce_gui_basics juce_gui_extra juce_audio_basics \
         juce_audio_formats juce_audio_processors_headless juce_audio_processors juce_audio_devices juce_audio_utils juce_dsp; do
  for f in "$J/$m/$m".cpp "$J/$m/${m}"_[0-9].cpp "$J/$m/${m}"_Harfbuzz.cpp "$J/$m/${m}"_CompilationTime.cpp; do
    [ -f "$f" ] || continue
    o="$UIT/mods/$(basename "$f" .cpp).o"
    [ -f "$o" ] || { echo "  $(basename "$f")"; $CXX -c "$f" -o "$o"; }
  done
done
[ -f "$UIT/mods/sheenbidi.o" ] || gcc -O2 -fPIC -I"$J" -c "$J/juce_graphics/juce_graphics_Sheenbidi.c" -o "$UIT/mods/sheenbidi.o"

# OGV Pitch + harnas
for f in PitchCore PluginProcessor NoteCanvas PluginEditor; do
  $CXX -c "Source/$f.cpp" -o "$UIT/src/$f.o" &
done
$CXX -c tests/harness.cpp -o "$UIT/src/harness.o"
wait
g++ -o "$UIT/harness" "$UIT"/src/*.o "$UIT"/mods/*.o -lfreetype -lfontconfig -lpthread -ldl -lrt
echo "gebouwd: $UIT/harness"
