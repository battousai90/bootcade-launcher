// tools/test_crcdb_routes.cpp
//
// Controle de CrcDb sur la vraie base LolRoms publiee : une source « merged »
// range les ROMs d'un clone dans l'archive de son parent, et le launcher doit
// alors telecharger l'archive du parent, sous son nom.
//
// Lance par scripts/test-crcdb-routes.sh (compile hors de build/, dossier de
// configuration jetable). Ne touche ni a la configuration du joueur ni a sa
// bibliotheque : il lit seulement lolroms.json sur le reseau.
#include "../src/AppContext.h"
#include "../src/CrcDb.h"

#include <openssl/evp.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

// Ce que CrcDb.cpp emprunte au reste du launcher, en version minimale.
std::string AppContext::get_user_config_dir() {
    const char* d = std::getenv("BOOTCADE_CONFIG_DIR");
    return d ? d : "";
}
namespace DatSource {
std::string sha256_of(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    const std::string data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    EVP_Digest(data.data(), data.size(), md, &n, EVP_sha256(), nullptr);
    std::string hex;
    char b[3];
    for (unsigned int i = 0; i < n; ++i) { std::snprintf(b, sizeof b, "%02x", md[i]); hex += b; }
    return hex;
}
}

namespace {
int failures = 0;

void expect(bool ok, const std::string& what) {
    std::cout << (ok ? "  ok    " : "  ECHEC ") << what << "\n";
    if (!ok) ++failures;
}

// Un jeu : son emulateur, son systeme dans le DAT, son nom, et le fichier attendu chez LolRoms.
void route(const CrcDb::Db& db, const std::string& emu, const std::string& system, const std::string& name,
           const std::string& want_parent) {
    const std::string key = db.key_for(emu, system, name);
    const std::string parent = db.parent_of(key);
    const std::string file = want_parent.empty() ? name : want_parent;
    const std::string url = db.url_for(db.file_key(key));
    const std::string tail = "/" + file + ".7z";
    expect(!key.empty() && db.has(key), emu + " " + system + " " + name + " : propose");
    expect(parent == want_parent, "  parent = « " + parent + " » (attendu « " + want_parent + " »)");
    expect(url.size() > tail.size() && url.compare(url.size() - tail.size(), tail.size(), tail) == 0,
           "  telecharge " + url);
}
}

int main() {
    CrcDb::Db db;
    std::string err;
    if (!db.load("lolroms.json", &err) || !db.routed()) {
        std::cerr << "base LolRoms illisible : " << err << "\n";
        return 2;
    }
    std::cout << "lolroms.json du " << db.generated() << ", " << db.size() << " entrees\n";
    // FinalBurn Neo Arcade : clones ranges chez leur parent (signales le 2026-12-03)
    route(db, "fbneo", "Arcade", "cybotsex", "cybots");
    route(db, "fbneo", "Arcade", "cybotsexj", "cybots");
    route(db, "fbneo", "Arcade", "sfare", "sfa");
    route(db, "fbneo", "Arcade", "sfzrea", "sfa");
    route(db, "fbneo", "Arcade", "ssf2tbre", "ssf2");
    route(db, "fbneo", "Arcade", "nwarrre", "nwarr");
    route(db, "fbneo", "Arcade", "sf2ua", "sf2");
    route(db, "fbneo", "Neo Geo", "turfmastplus", "turfmast");   // Neo Geo : meme dossier qu'Arcade
    // Consoles FinalBurn Neo
    route(db, "fbneo", "Megadrive", "16tongnk", "16ton");
    route(db, "fbneo", "NES", "1942c", "1942");
    route(db, "fbneo", "SNES", "2020sb", "sb2020");
    // MAME
    route(db, "mame", "Arcade", "pacman", "puckman");
    route(db, "mame", "Arcade", "puckmana", "puckman");
    route(db, "mame", "Arcade", "kof98a", "kof98");
    // Des jeux avec leur propre fichier : rien ne change pour eux
    route(db, "fbneo", "Arcade", "sf2", "");
    route(db, "fbneo", "Arcade", "sf2ce", "");
    route(db, "mame", "Arcade", "puckman", "");
    route(db, "mame", "Arcade", "mspacman", "");
    // Un nom inconnu : pas de parent, aucune adresse inventee
    const std::string none = db.key_for("fbneo", "Arcade", "nexistepas");
    expect(!db.has(none) && db.parent_of(none).empty() && db.file_key(none) == none, "fbneo Arcade nexistepas : absent, sans parent");
    std::cout << (failures ? "ECHECS : " + std::to_string(failures) : std::string("tout est conforme")) << "\n";
    return failures ? 1 : 0;
}
