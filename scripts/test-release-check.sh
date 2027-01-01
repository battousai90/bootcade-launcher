#!/bin/bash
# Controle de la verification des versions (tools/test_release_check.cpp),
# contre un faux GitHub local : rien n'est demande au vrai. Compile hors de
# build/, dans un dossier jetable.
#
#   scripts/test-release-check.sh          # faux GitHub
#   scripts/test-release-check.sh --live   # en plus : le vrai, un appel d'API
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="$(mktemp -d "${TMPDIR:-/tmp}/bootcade-release-test.XXXXXX")"
PID=""
trap '[ -n "$PID" ] && kill "$PID" 2>/dev/null; rm -rf "$WORK"' EXIT
c++ -std=c++17 -O1 -o "$WORK/test" "$ROOT/tools/test_release_check.cpp" "$ROOT/src/FbneoUpdateCheck.cpp" \
    -I"$ROOT/src" $(pkg-config --cflags --libs libcurl)
cat > "$WORK/github.py" <<'EOF'
import http.server, json, sys
ZIP = "linux-sdl2-x86_64.zip"
def rel(sha, name="FBNeo-sdl (upstream 1cddb199e, 2027-01-01)", digest="f" * 64):
    return json.dumps({"tag_name": "latest", "target_commitish": sha, "name": name, "published_at": "2027-01-01T21:11:51Z",
                       "assets": [{"name": ZIP, "browser_download_url": "http://x/" + ZIP, "digest": "sha256:" + digest}]})
REAL = "ca6686892596f26fbd951415f9f16024da0cfe42"
SUMS = "a" * 64 + "  bootcade-9.9.9-x86_64.AppImage\n" + "b" * 64 + " *bootcade-9.9.9-windows-x64.zip\n"
PAGES = {"/version.json": (200, rel(REAL)), "/api/meme": (200, rel(REAL)), "/api/fork": (200, rel("aaaa")),
         "/casse.json": (200, "{pas du json"), "/vide.json": (200, '{"tag_name":"latest"}'),
         "/api/quota": (403, '{"message":"API rate limit exceeded"}'), "/api/500": (500, ""),
         "/releases/tag/v9.9.9": (200, "page"), "/releases/download/v9.9.9/SHA256SUMS": (200, SUMS),
         "/sans-sums/releases/tag/v1": (200, "page"), "/sans-tag/rien": (200, "page")}
MOVED = {"/releases/latest": "/releases/tag/v9.9.9", "/sans-sums/latest": "/sans-sums/releases/tag/v1", "/sans-tag/latest": "/sans-tag/rien"}
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        print(self.path, file=sys.stderr, flush=True)
        if self.path in MOVED:
            self.send_response(302); self.send_header("Location", MOVED[self.path]); self.send_header("Content-Length", "0"); self.end_headers(); return
        code, body = PAGES.get(self.path, (404, "")); body = body.encode()
        self.send_response(code); self.send_header("Content-Length", str(len(body))); self.end_headers()
        if self.command == "GET": self.wfile.write(body)
    do_HEAD = do_GET
    def log_message(self, *a): pass
s = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
print(s.server_port, flush=True); s.serve_forever()
EOF
python3 "$WORK/github.py" > "$WORK/port" 2> "$WORK/calls" &
PID=$!
for _ in $(seq 50); do [ -s "$WORK/port" ] && break; sleep 0.1; done
rc=0
"$WORK/test" "http://127.0.0.1:$(cat "$WORK/port")" || rc=1
if grep -q '/api/interdit' "$WORK/calls"; then echo "FAIL l'API a ete appelee alors que le fichier etait la"; rc=1
else echo "ok   aucun appel a l'API quand le fichier est la"; fi
if [ "${1:-}" = --live ]; then
    API="$(curl -fsS ${GITHUB_TOKEN:+-H "Authorization: Bearer $GITHUB_TOKEN"} https://api.github.com/repos/battousai90/bootcade-launcher/releases/latest)"
    TAG="$(python3 -c 'import json,sys; print(json.loads(sys.argv[1])["tag_name"])' "$API")"
    # Dans l'ordre de SHA256SUMS, qui n'est pas celui de l'API.
    LIST="$(python3 - "$API" "$(curl -fsSL "https://github.com/battousai90/bootcade-launcher/releases/download/$TAG/SHA256SUMS")" <<'EOF'
import json, sys
a = {x["name"]: x for x in json.loads(sys.argv[1])["assets"] if x["name"] != "SHA256SUMS"}
names = [l.split()[1].lstrip("*") for l in sys.argv[2].splitlines()]
assert sorted(names) == sorted(a), (names, list(a))
for n in names: print(n, a[n]["browser_download_url"], a[n]["digest"].split(":")[1])
EOF
)"
    "$WORK/test" live "$TAG" "$LIST"$'\n' || rc=1
fi
exit $rc
