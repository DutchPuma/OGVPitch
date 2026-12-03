#!/usr/bin/env bash
# Dubbelklik dit bestand in Finder om OGV Pitch te bouwen.
# Het doet hetzelfde als: bash build.sh
# Extra opties kun je meegeven door dit script in Terminal te starten:
#   ./"Build OGV Pitch.command" --release
#   ./"Build OGV Pitch.command" /pad/naar/JUCE
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"
exec bash "$SCRIPT_DIR/build.sh" "$@"
