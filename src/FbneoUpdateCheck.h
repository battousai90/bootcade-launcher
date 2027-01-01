// src/FbneoUpdateCheck.h
//
// Checks whether battousai90/FBNeo's "latest" release (our SDL2/Linux fork,
// synced from upstream daily by its own CI : see the landing page's FBNeo
// section) has moved past whatever build the user last downloaded through
// this launcher. Blocking network call; callers run it off the GTK thread.
#pragma once
#include <ctime>
#include <string>
#include <utility>
#include <vector>

namespace FbneoUpdateCheck {

struct Result {
    bool ok = false;          // false on any network/parse failure
    std::string sha;          // target_commitish : the exact commit this build is
    std::string tag;          // release tag_name, e.g. "latest"
    std::string name;         // release name : « FBNeo-sdl (upstream 66adff745, 2026-10-18) » pour le fork
    std::string published_at; // ISO 8601, for display
    std::string error;        // set when ok == false
    bool limited = false;     // GitHub joint, mais son quota par adresse IP est atteint
    // Les fichiers joints a la release : la mise a jour automatique y choisit
    // celui de son mode d'installation. sha256 est l'empreinte que GitHub
    // calcule lui-meme a la mise en ligne (vide sur une release ancienne).
    struct Asset { std::string name, url, sha256; };
    std::vector<Asset> assets;
};

// La derniere version, pour la version de FinalBurn Neo choisie.
//
// L'API de GitHub n'accepte que 60 requetes par heure et par adresse IP : une
// connexion partagee l'epuise, et le launcher ne savait alors plus rien. La
// version se lit donc dans un fichier ordinaire, sans cette limite ; l'API ne
// sert que si ce fichier manque.
Result fetch_latest();

// Le fichier de version joint a la release du fork (meme nom que le zip de ce
// systeme, en .json, memes champs que l'API), sinon l'API.
Result fetch_build(const std::string& file_url, const std::string& api_url);

// La derniere release de `releases_url` : son tag par la redirection de
// /latest, ses fichiers et leurs empreintes par SHA256SUMS, sinon l'API.
Result fetch_packages(const std::string& releases_url, const std::string& api_url);

// Le commit de finalburnneo/FBNeo que ce build contient, 7 caracteres. Le fork
// l'ecrit dans le nom de sa release (« upstream 66adff745 ») ; la release
// officielle est construite sur ce commit lui-meme.
std::string upstream_commit(const Result& release);

// Le fichier a telecharger pour installer FinalBurn Neo, et le nom de son
// executable une fois extrait : le meme port SDL2 du fork partout, un zip par
// systeme dans la release « latest ».
std::string download_url();
std::string asset_name();
std::string version_url();
std::string executable_name();

// La release publie-t-elle le fichier de CE systeme ? Le zip Windows arrive
// une dizaine de minutes apres celui de Linux, et la release est recreee a
// chaque synchro : tant qu'il manque, il n'y a rien a proposer.
bool has_platform_asset(const Result& release);

    // La derniere version publiee du lanceur lui-meme. Le flatpak est
    // distribue en bundle et non par un depot, l'AppImage et l'archive n'ont
    // aucun mecanisme de mise a jour : sans cette verification, un utilisateur
    // reste sur sa version pour toujours sans jamais l'apprendre.
    Result fetch_launcher_latest();

// Parses a GitHub-style UTC timestamp ("2026-08-18T02:11:31Z"). Returns -1 on
// a malformed string, which callers should treat as "can't tell, don't guess".
std::time_t parse_iso8601(const std::string& s);

}
