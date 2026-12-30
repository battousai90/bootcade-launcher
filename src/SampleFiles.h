// src/SampleFiles.h
//
// Les samples d'un set de FinalBurn Neo, ranges comme il les lit :
// <dossier des samples>/<set>.zip, un fichier par sample a la racine
// (RomResolve::evaluate_samples dit la regle). Ce que le Download tab recoit
// (un .zip ou un .7z du site) y est fusionne avec ce que la bibliotheque avait
// deja : rien de ce qu'elle avait ne se perd.
#pragma once

#include "Game.h"

#include <pugixml.hpp>

#include <string>
#include <vector>

namespace SampleFiles {

inline constexpr const char* kFolder = "samples";

// Les samples d'un set (<sample name="..."/>) et l'archive qui les porte :
// sampleof, sinon le set lui-meme (dat.cpp de FinalBurn Neo n'ecrit sampleof
// que quand il differe du nom du jeu).
void read_dat(const pugi::xml_node& game_node, Game& game);

// Ceux de `wanted` qu'une archive aux entrees `entries` n'a pas, par la regle de
// FinalBurn Neo : x.wav, sinon x.flac, sinon x.mp3, a la racine, casse ignoree.
std::vector<std::string> missing(const std::vector<std::string>& entries, const std::vector<std::string>& wanted);

// Le dossier ou FinalBurn Neo lit les samples (szAppSamplesPath) et ou le
// Download tab les range : le premier dossier de ROMs qui a un sous-dossier
// "samples", sinon "samples" dans le premier. "" sans dossier de ROMs.
std::string folder(const std::vector<std::string>& roots);

struct Stored {
    bool ok = false;
    std::string path;                  // <folder>/<set>.zip
    std::vector<std::string> missing;  // ce qui manque encore, ordre du DAT
    std::string error;
};

// Range `downloaded` (archive des samples de `set`) dans `folder`. L'archive
// telechargee est supprimee une fois rangee.
Stored store(const std::string& downloaded, const std::string& folder, const std::string& set,
             const std::vector<std::string>& wanted);

}  // namespace SampleFiles
