#!/usr/bin/env bash
# Tests of the release pipeline: the published files and how the jobs depend on
# each other.
#
#   test-release.sh                 # fake packages, no network (run by ci.yml)
#   test-release.sh --live v2.1.7   # rebuild the SHA256SUMS of a real release
#                                   # and compare it byte for byte
set -euo pipefail
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
WF="$HERE/../workflows"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
fails=0
check() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; fails=$((fails+1)); fi; }
run() { "$HERE/release-checksums.sh" "$1" >/dev/null 2>&1; }

# A folder as package.sh leaves it, plus the packages given in argument.
folder() {
  local d="$T/$1"; shift; mkdir "$d"
  for f in bootcade-9.9.9-x86_64.AppImage bootcade-9.9.9-x86_64.tar.gz bootcade_9.9.9_amd64.deb; do echo "$f" > "$d/$f"; done
  ( cd "$d" && sha256sum -- *.AppImage *.tar.gz *.deb > SHA256SUMS )
  for f in "$@"; do echo "$f" > "$d/$f"; done
}
names() { sed -E 's/^[0-9a-f]{64} [ *]//' "$T/$1/SHA256SUMS" | tr '\n' ' '; }
FP=bootcade-v9.9.9-x86_64.flatpak; WIN=bootcade-9.9.9-windows-x64.zip
LINUX="bootcade-9.9.9-x86_64.AppImage bootcade-9.9.9-x86_64.tar.gz bootcade_9.9.9_amd64.deb "

folder all $FP $WIN
check "all packages: accepted"            'run "$T/all"'
check "all packages: five lines in order" '[ "$(names all)" = "$LINUX$FP $WIN " ]'
check "all packages: every sum is right"  '( cd "$T/all" && sha256sum -c --strict --quiet SHA256SUMS )'
check "Windows line keeps its format"     'grep -qE "^[0-9a-f]{64} \*$WIN$" "$T/all/SHA256SUMS"'
folder nofp $WIN
check "no Flatpak: the others stay"       'run "$T/nofp" && [ "$(names nofp)" = "$LINUX$WIN " ]'
folder nowin $FP
check "no Windows: the others stay"       'run "$T/nowin" && [ "$(names nowin)" = "$LINUX$FP " ]'
folder linux
check "Linux only"                        'run "$T/linux" && [ "$(names linux)" = "$LINUX" ]'
folder damaged $FP $WIN; echo x >> "$T/damaged/bootcade_9.9.9_amd64.deb"
check "damaged package: refused"          '! run "$T/damaged"'
folder missing $FP $WIN; rm "$T/missing/bootcade_9.9.9_amd64.deb"
check "missing package: refused"          '! run "$T/missing"'
folder nosums; rm "$T/nosums/SHA256SUMS"
check "no SHA256SUMS: refused"            '! run "$T/nosums"'

python3 - "$WF" <<'PY' || fails=$((fails+1))
import sys, yaml
bad = 0
def check(name, ok):
    global bad; bad += not ok; print("ok  " if ok else "FAIL", name)
load = lambda f: yaml.safe_load(open(f"{sys.argv[1]}/{f}", encoding="utf-8"))
r, c = load("release.yml"), load("ci.yml")
j = r["jobs"]
need = lambda n: [j[n]["needs"]] if isinstance(j[n]["needs"], str) else j[n]["needs"]
for n in ("package", "flatpak", "windows"):
    check(f"{n} waits for the version only", need(n) == ["version"])
check("publish waits for everything", set(need("publish")) == {"version", "package", "flatpak", "windows"})
check("publish requires the Linux packages only", j["publish"]["if"] == "${{ !cancelled() && needs.package.result == 'success' }}")
writers = [n for n in j for s in j[n]["steps"] if "action-gh-release" in s.get("uses", "") or "gh release" in s.get("run", "")]
check("a single job writes the release", writers == ["publish"])
arts = [s["with"]["name"] for n in j for s in j[n]["steps"] if "upload-artifact" in s.get("uses", "")]
check("three sets of packages handed over", sorted(arts) == ["release-flatpak", "release-linux", "release-windows"])
# YAML 1.1 lit la cle « on » comme un booleen.
check("a release starts on main, for the same files", r[True]["push"] == {"branches": ["main"], "paths": ["src/**", "CMakeLists.txt", "assets/**", "locale/**", "packaging/**", "scripts/**"]})
check("the code check runs on Dev and on pull requests", c[True]["push"]["branches"] == ["Dev"] and c[True]["pull_request"]["branches"] == ["main"])
sys.exit(bool(bad))
PY

if [ "${1:-}" = --live ]; then
  base="https://github.com/battousai90/bootcade-launcher/releases/download/$2"
  mkdir "$T/live"; curl -fsSL -o "$T/expected" "$base/SHA256SUMS"
  sed -E 's/^[0-9a-f]{64} [ *]//' "$T/expected" | while read -r f; do curl -fsSL -o "$T/live/$f" "$base/$f"; done
  grep -vE '\.flatpak$|windows-x64\.zip$' "$T/expected" > "$T/live/SHA256SUMS"
  check "$2: same SHA256SUMS as the published one" 'run "$T/live" && cmp "$T/live/SHA256SUMS" "$T/expected"'
fi
[ $fails = 0 ] && echo "All good" || { echo "$fails failure(s)"; exit 1; }
