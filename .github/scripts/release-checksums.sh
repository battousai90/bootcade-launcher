#!/usr/bin/env bash
# Complete SHA256SUMS with the packages built by the other jobs.
#
#   release-checksums.sh <folder>
#
# <folder> holds the output of scripts/package.sh (AppImage, .deb, .tar.gz and
# their SHA256SUMS), plus the Flatpak and the Windows zip when they were built.
# Installed launchers verify every download against this file, so its lines keep
# the order and the format they have always had.
set -euo pipefail
cd "$1"
[ -s SHA256SUMS ] || { echo "!! SHA256SUMS is missing or empty" >&2; exit 1; }
# What travelled between two jobs must be what package.sh measured.
sha256sum -c --strict SHA256SUMS
shopt -s nullglob
for f in *.flatpak;         do sha256sum "$f" >> SHA256SUMS; done
for f in *-windows-x64.zip; do sha256sum -b "$f" >> SHA256SUMS; done
cat SHA256SUMS
