#!/bin/bash
# Controle de la regle des samples de FinalBurn Neo (tools/test_samples.cpp) :
# DAT, recherche comme FinalBurn Neo, rangement dans samples/<set>.zip, dossier.
# Compile hors de build/, dans un dossier jetable : ni la configuration du
# joueur ni sa bibliotheque ne sont touchees.
#
#   scripts/test-samples.sh
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/bootcade-samples-test.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
c++ -std=c++17 -O1 -o "$WORK/test" "$ROOT/tools/test_samples.cpp" "$ROOT/src/SampleFiles.cpp" "$ROOT/src/RomArchive.cpp" \
    -I"$ROOT/src" $(pkg-config --cflags --libs libarchive libzip zlib pugixml sqlite3)
WORK="$WORK" TMPDIR="$WORK" "$WORK/test"
