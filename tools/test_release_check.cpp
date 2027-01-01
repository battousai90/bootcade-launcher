// tools/test_release_check.cpp
//
// Controle de FbneoUpdateCheck : la version se lit sans l'API de GitHub, et
// l'API prend le relais quand le fichier manque. Un faux GitHub local sert les
// reponses (scripts/test-release-check.sh le lance et compte les appels).
#include "../src/FbneoChannel.h"
#include "../src/FbneoUpdateCheck.h"

#include <iostream>
#include <string>

static bool g_official = false;
namespace FbneoChannel {
bool official() { return g_official; }
std::string releases_url() { return ""; }
}

static int fails = 0;
static void check(const std::string& name, bool ok) {
    std::cout << (ok ? "ok   " : "FAIL ") << name << "\n";
    if (!ok) ++fails;
}
static bool same(const FbneoUpdateCheck::Result& a, const FbneoUpdateCheck::Result& b) {
    return a.ok == b.ok && a.sha == b.sha && a.tag == b.tag && a.name == b.name && a.published_at == b.published_at;
}

using namespace FbneoUpdateCheck;

// live : contre le vrai GitHub, le chemin sans API doit donner la meme chose que l'API.
static int live(const std::string& tag_expected, const std::string& sums) {
    const auto r = fetch_packages("https://github.com/battousai90/bootcade-launcher/releases", "http://127.0.0.1:1/");
    check("vrai GitHub : tag " + r.tag, r.ok && r.tag == tag_expected);
    std::string got;
    for (const auto& a : r.assets) got += a.name + " " + a.url + " " + a.sha256 + "\n";
    std::cout << got;
    check("vrai GitHub : memes fichiers, adresses et empreintes que l'API", got == sums);
    return fails;
}

int main(int argc, char** argv) {
    if (argc == 4 && std::string(argv[1]) == "live") return live(argv[2], argv[3]);
    const std::string g = argv[1];
    const std::string zip = asset_name();

    const auto api = fetch_build(g + "/absent.json", g + "/api/fork");
    check("fichier absent : l'API repond", api.ok && api.sha == "aaaa" && has_platform_asset(api));
    const auto file = fetch_build(g + "/version.json", g + "/api/interdit");
    check("fichier present : lu sans l'API", file.ok && file.sha == "ca6686892596f26fbd951415f9f16024da0cfe42");
    check("fichier present : commit amont", upstream_commit(file) == "1cddb19");
    check("fichier present : zip de ce systeme et empreinte", has_platform_asset(file) && file.assets[0].sha256 == std::string(64, 'f'));
    check("fichier = API, memes valeurs", same(file, fetch_build(g + "/absent.json", g + "/api/meme")));
    check("fichier illisible : l'API repond", fetch_build(g + "/casse.json", g + "/api/fork").sha == "aaaa");
    check("fichier sans commit : l'API repond", fetch_build(g + "/vide.json", g + "/api/fork").sha == "aaaa");

    const auto limited = fetch_build(g + "/absent.json", g + "/api/quota");
    check("quota atteint : dit comme tel", !limited.ok && limited.limited);
    const auto down = fetch_build("http://127.0.0.1:1/x.json", "http://127.0.0.1:1/api");
    check("serveur injoignable : pas confondu avec le quota", !down.ok && !down.limited);
    check("erreur 500 : pas confondue avec le quota", !fetch_build(g + "/absent.json", g + "/api/500").limited);

    const auto p = fetch_packages(g + "/releases", g + "/api/interdit");
    check("launcher : tag par la redirection", p.ok && p.tag == "v9.9.9");
    check("launcher : fichiers de SHA256SUMS", p.assets.size() == 2 && p.assets[0].name == "bootcade-9.9.9-x86_64.AppImage"
          && p.assets[0].url == g + "/releases/download/v9.9.9/bootcade-9.9.9-x86_64.AppImage" && p.assets[0].sha256 == std::string(64, 'a'));
    check("launcher : ligne en mode binaire (zip Windows)", p.assets.size() == 2 && p.assets[1].name == "bootcade-9.9.9-windows-x64.zip");
    check("launcher : pas de SHA256SUMS, l'API repond", fetch_packages(g + "/sans-sums", g + "/api/fork").sha == "aaaa");
    check("launcher : aucune release, l'API repond", fetch_packages(g + "/sans-tag", g + "/api/fork").sha == "aaaa");

    check("adresse du fichier de version", version_url() == "https://github.com/battousai90/FBNeo/releases/download/latest/"
          + zip.substr(0, zip.size() - 4) + ".json");
    return fails ? 1 : 0;
}
