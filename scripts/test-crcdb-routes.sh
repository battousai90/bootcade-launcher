#!/bin/bash
# Controle de CrcDb sur la vraie base LolRoms (tools/test_crcdb_routes.cpp) :
# un clone range dans l'archive de son parent se telecharge par l'archive du
# parent, sous son nom. Compile hors de build/, dans un dossier jetable, avec un
# dossier de configuration vide : ni la configuration du joueur ni sa
# bibliotheque ne sont touchees.
#
#   scripts/test-crcdb-routes.sh
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/bootcade-crcdb-test.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/config"
c++ -std=c++17 -O1 -o "$WORK/test" "$ROOT/tools/test_crcdb_routes.cpp" "$ROOT/src/CrcDb.cpp" \
    -I"$ROOT/src" $(pkg-config --cflags --libs libcurl libcrypto)
BOOTCADE_CONFIG_DIR="$WORK/config" "$WORK/test"
