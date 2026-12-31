// src/DatParser.cpp
#include "Game.h"
#include "DatParser.h"
#include "DatabaseManager.h"
#include "DatSource.h"
#include "MameCatalog.h"
#include "DatCmpText.h"
#include "DatLayout.h"
#include "SampleFiles.h"
#include <pugixml.hpp>
#include <fstream>
#include <stdlib.h>
#include <iostream>
#include <filesystem>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <chrono>

namespace {

// Un set s'appelle <game> dans les DAT Logiqx de FinalBurn Neo, <machine>
// dans ceux de MAME (les notres comme ceux de Pleasuredome). Meme contenu.
bool is_set_node(const pugi::xml_node& n) {
    const char* tag = n.name();
    return std::strcmp(tag, "game") == 0 || std::strcmp(tag, "machine") == 0;
}

// The ROM lines of a set, every one in the DAT's order. A ROM never dumped
// (status="nodump") keeps its line, without a CRC even if the DAT writes
// one : there is nothing to verify it against, and every reader skips a
// line without CRC. Read the same way for the database and in memory
// (Rebuild from DAT files), so both see the same sets.
void read_roms(const pugi::xml_node& game_node, Game& game) {
    for (auto rom_node : game_node.children("rom")) {
        Rom rom;
        rom.name  = rom_node.attribute("name").value();
        rom.size  = rom_node.attribute("size").as_ullong();
        rom.merge = rom_node.attribute("merge").value();
        if (std::strcmp(rom_node.attribute("status").value(), "nodump") != 0)
            rom.crc = rom_node.attribute("crc").value();
        game.roms.push_back(std::move(rom));
    }
}

// Les CHD d'un set : le DAT « CHDs (merged) » de MAME n'a que cela. Un disque
// jamais dumpe, ou sans SHA1, n'a rien a verifier.
void read_disks(const pugi::xml_node& game_node, Game& game) {
    for (auto disk_node : game_node.children("disk")) {
        if (std::strcmp(disk_node.attribute("status").value(), "nodump") == 0) continue;
        Disk d;
        d.name = disk_node.attribute("name").value();
        d.sha1 = disk_node.attribute("sha1").value();
        d.merge = disk_node.attribute("merge").value();
        d.optional = std::strcmp(disk_node.attribute("optional").value(), "yes") == 0;
        if (d.name.empty() || d.sha1.empty()) continue;
        std::transform(d.sha1.begin(), d.sha1.end(), d.sha1.begin(),
                       [](unsigned char c) { return (char)std::tolower(c); });
        game.disks.push_back(std::move(d));
    }
}

// Les devices dont une machine MAME a besoin : un zip chacun, a cote du sien.
void read_devices(const pugi::xml_node& game_node, Game& game) {
    for (auto dev : game_node.children("device_ref")) {
        std::string name = dev.attribute("name").value();
        if (name.empty() || name == game.name) continue;
        if (std::find(game.devices.begin(), game.devices.end(), name) == game.devices.end())
            game.devices.push_back(std::move(name));
    }
}

// The sets of a datafile, in file order. They sit under the root or inside
// <dir name="..."> elements, which may nest : every depth is read, and the
// names of the <dir> a set sits in are its dir path ("A/B"), the sub-folder
// of the DAT's folder ClrMamePro and RomVault file it in. Made safe by
// DatLayout::safe_dir : it never leaves the DAT's folder.
struct SetNode {
    pugi::xml_node node;
    std::string    dir;
};
void collect_sets(const pugi::xml_node& parent, std::vector<SetNode>& out, const std::string& dir = "") {
    for (auto n : parent.children()) {
        if (n.type() != pugi::node_element) continue;
        if (is_set_node(n)) out.push_back({n, DatLayout::safe_dir(dir)});
        else if (std::strcmp(n.name(), "dir") == 0)
            collect_sets(n, out, dir + "/" + n.attribute("name").value());
        else if (std::strcmp(n.name(), "header") != 0) collect_sets(n, out, dir);
    }
}

// A datafile's root, from a Logiqx XML file or a ClrMamePro text one (told
// apart by their content), or a null node with `error` set.
pugi::xml_node load_datafile(const std::string& filepath, pugi::xml_document& doc, std::string& error) {
    if (DatCmpText::is_file(filepath)) {
        if (!DatCmpText::load_file(filepath, doc, &error)) return {};
    } else {
        pugi::xml_parse_result result = doc.load_file(filepath.c_str());
        if (!result) { error = result.description(); return {}; }
    }
    pugi::xml_node root = doc.child("datafile");
    if (!root) error = "pas de <datafile>";
    return root;
}

} // namespace

std::vector<Game> DatParser::parse(const std::string& filepath) {
    // The emulator a DAT describes is its group's.
    std::string emulator = DatSource::emulator_of_path(filepath);
    if (emulator.empty()) emulator = "fbneo";
    pugi::xml_document doc;
    std::string error;
    auto games_node = load_datafile(filepath, doc, error);
    if (!games_node) {
        std::cerr << "Erreur : impossible de charger " << filepath << " (" << error << ")" << std::endl;
        return {};
    }

    std::vector<Game> games;
    std::vector<SetNode> set_nodes;
    collect_sets(games_node, set_nodes);
    for (const auto& set : set_nodes) {
        const pugi::xml_node game_node = set.node;
        Game game;
        game.name = game_node.attribute("name").value();
        game.dat_dir = set.dir;
        game.description = game_node.child("description").text().get();
        game.year = game_node.child("year").text().get();
        game.manufacturer = game_node.child("manufacturer").text().get();
        
        // Additional game attributes
        game.cloneof = game_node.attribute("cloneof").value();
        game.romof = game_node.attribute("romof").value();
        game.sourcefile = game_node.attribute("sourcefile").value();
        game.is_bios = std::string(game_node.attribute("isbios").value()) == "yes";
        game.comment = game_node.child("comment").text().get();

        // Video information
        auto video_node = game_node.child("video");
        if (video_node) {
            game.video_type = video_node.attribute("type").value();
            game.orientation = video_node.attribute("orientation").value();
            game.width = video_node.attribute("width").value();
            game.height = video_node.attribute("height").value();
            game.aspect_x = video_node.attribute("aspectx").value();
            game.aspect_y = video_node.attribute("aspecty").value();
        }
        
        // Driver information
        auto driver_node = game_node.child("driver");
        if (driver_node) {
            game.driver_status = driver_node.attribute("status").value();
        }

        // Champs ecrits par notre fork depuis la structure du pilote. Un DAT
        // d'amont ne les porte pas : les champs restent alors vides, ce qui
        // est exactement ce qu'on veut, plutot qu'une valeur inventee.
        game.genre = game_node.child("genre").text().get();
        game.family = game_node.child("family").text().get();
        game.players = game_node.child("players").text().as_int(0);
        game.fb_hiscore = game_node.child("hiscore").text().as_int(0) != 0;

        read_roms(game_node, game);
        read_disks(game_node, game);
        read_devices(game_node, game);
        SampleFiles::read_dat(game_node, game);

        // Extract system name from header
        auto header = games_node.child("header");
        if (header) {
            std::string headerName = header.child("name").text().get();
            game.system = extractSystemFromHeader(headerName);
            game.dat_header = headerName;
        } else {
            game.system = "Unknown";
        }

        game.emulator = emulator;
        game.status = "missing";  // tous les jeux commencent comme missing
        games.push_back(game);
    }

    return games;
}

std::vector<Game> DatParser::parseAllDats(const std::string& directory) {
    std::vector<Game> allGames;
    
    if (!std::filesystem::exists(directory) || !std::filesystem::is_directory(directory)) {
        std::cerr << "Erreur : répertoire DAT non trouvé : " << directory << std::endl;
        return allGames;
    }
    
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.is_regular_file() && datKind(entry.path().string()) != DatKind::None) {
            std::cout << "Chargement du fichier DAT : " << entry.path().filename() << std::endl;
            auto games = parse(entry.path().string());
            allGames.insert(allGames.end(), games.begin(), games.end());
        }
    }
    
    std::cout << "Total de jeux chargés : " << allGames.size() << std::endl;
    return allGames;
}

int DatParser::parseToDatabase(const std::string& filepath, std::shared_ptr<DatabaseManager> db,
                               std::string* note) {
    const std::string filename = std::filesystem::path(filepath).filename().string();
    int games_count = -1;
    std::string declared_merge;   // -listxml declares none
    // Which emulator the DAT describes : its group's. A file no group holds
    // falls back on the format : a -listxml is MAME's own, anything else
    // FinalBurn Neo, the one catalogue there was before groups had one.
    std::string emulator = DatSource::emulator_of_path(filepath);
    if (emulator.empty()) emulator = datKind(filepath) == DatKind::MameListxml ? "mame" : "fbneo";

    if (datKind(filepath) == DatKind::MameListxml) {
        // Un fichier -listxml brut (celui de progettosnaps, ou la sortie de
        // l'executable enregistree) : pas un DAT Logiqx, mais il decrit les
        // memes sets, liens compris (cloneof, romof, merge=, device_ref). Il
        // est lu tel quel, sans DAT intermediaire, sous le nom de CE fichier.
        std::vector<Game> sets;
        std::string version;
        if (MameCatalog::read_listxml_file(filepath, sets, &version) < 0) return -1;
        for (auto& g : sets) {
            g.system     = extractSystemFromHeader(MameCatalog::kHeader);
            g.dat_header = MameCatalog::kHeader;
            g.dat_source = filename;
            g.status     = "missing";
            g.emulator   = emulator;
        }
        games_count = insertGames(sets, db);
        if (games_count < 0) return -1;
        if (note) *note = "MAME -listxml " + version + ": " + std::to_string(games_count) + " sets";
    } else {
        games_count = importDatafile(filepath, db, filename, note, &declared_merge, emulator);
        if (games_count < 0) return -1;
    }

    // Register the DAT file in the database
    auto ftime = std::filesystem::last_write_time(std::filesystem::path(filepath));
    time_t last_modified = std::chrono::duration_cast<std::chrono::seconds>(ftime.time_since_epoch()).count();
    size_t file_size = std::filesystem::file_size(filepath);
    db->registerDatFile(filename, filepath, last_modified, file_size, games_count, declared_merge);

    std::cout << "Imported " << games_count << " games from " << filepath << std::endl;
    return games_count;
}

int DatParser::insertGames(const std::vector<Game>& games, std::shared_ptr<DatabaseManager> db) {
    if (!db->beginTransaction()) {
        std::cerr << "Erreur : impossible de démarrer la transaction" << std::endl;
        return -1;
    }
    for (const auto& g : games) {
        if (!db->insertGame(g)) {
            std::cerr << "Erreur insertion jeu: " << g.name << std::endl;
            db->rollbackTransaction();
            return -1;
        }
    }
    if (!db->commitTransaction()) {
        std::cerr << "Erreur : impossible de valider la transaction" << std::endl;
        return -1;
    }
    return (int)games.size();
}

std::string DatParser::declaredMerge(const pugi::xml_node& header) {
    // clrmamepro : <clrmamepro forcemerging="none|split|full"/>.
    const std::string force = header.child("clrmamepro").attribute("forcemerging").value();
    if (force == "none")  return "non-merged";
    if (force == "split") return "split";
    if (force == "full")  return "merged";
    // RomCenter : <romcenter rommode="merged|split|unmerged"/>.
    const std::string mode = header.child("romcenter").attribute("rommode").value();
    if (mode == "unmerged") return "non-merged";
    if (mode == "split")    return "split";
    if (mode == "merged")   return "merged";
    return "";
}

int DatParser::importDatafile(const std::string& filepath, std::shared_ptr<DatabaseManager> db,
                              const std::string& dat_source, std::string* note, std::string* declared_merge,
                              const std::string& emulator) {
    pugi::xml_document doc;
    std::string error;
    auto games_node = load_datafile(filepath, doc, error);
    if (!games_node) {
        std::cerr << "Erreur : impossible de charger " << filepath << " (" << error << ")" << std::endl;
        return -1;
    }

    // Extract system name from header once. The raw header is kept alongside the
    // trimmed system name: it is what the ROM manager names its output folders
    // after, so a rebuilt tree matches a library laid out from the same DATs.
    std::string system = "Unknown";
    std::string dat_header;
    auto header = games_node.child("header");
    if (header) {
        dat_header = header.child("name").text().get();
        system = extractSystemFromHeader(dat_header);
        if (declared_merge) *declared_merge = declaredMerge(header);
    }
    // L'emulateur fait partie de l'identite d'un set : sans lui, les 28 203
    // machines de MAME ecraseraient leurs homonymes FinalBurn Neo, qui vivent
    // dans le meme system 'Arcade' (mslug existe des deux cotes). C'est celui
    // du groupe du DAT, donne par l'appelant.
    const std::string& filename = dat_source;

    // Les listes de logiciels de MAME (cartouches, disquettes : « MAME
    // Software List … ») decrivent des medias, pas des machines : le
    // gestionnaire de ROMs ne sait pas encore ou les ranger ni comment les
    // auditer. Rien n'en est importe, et on le dit.
    if (isSoftwareListHeader(dat_header) || games_node.child("software")) {
        if (note) *note = "software list DAT: not handled by the ROM Manager yet, nothing imported";
        return 0;
    }

    // Begin transaction for batch insert - MASSIVE performance boost
    if (!db->beginTransaction()) {
        std::cerr << "Erreur : impossible de démarrer la transaction" << std::endl;
        return -1;
    }

    int games_count = 0;
    bool error_occurred = false;

    std::vector<SetNode> set_nodes;
    collect_sets(games_node, set_nodes);
    for (const auto& set : set_nodes) {
        const pugi::xml_node game_node = set.node;
        Game game;
        game.name = game_node.attribute("name").value();
        game.dat_dir = set.dir;
        game.description = game_node.child("description").text().get();
        game.year = game_node.child("year").text().get();
        game.manufacturer = game_node.child("manufacturer").text().get();
        game.system = system;

        // Additional game attributes
        game.cloneof = game_node.attribute("cloneof").value();
        game.romof = game_node.attribute("romof").value();
        game.sourcefile = game_node.attribute("sourcefile").value();
        game.is_bios = std::string(game_node.attribute("isbios").value()) == "yes";
        game.comment = game_node.child("comment").text().get();

        // Video information
        auto video_node = game_node.child("video");
        if (video_node) {
            game.video_type = video_node.attribute("type").value();
            game.orientation = video_node.attribute("orientation").value();
            game.width = video_node.attribute("width").value();
            game.height = video_node.attribute("height").value();
            game.aspect_x = video_node.attribute("aspectx").value();
            game.aspect_y = video_node.attribute("aspecty").value();
        }

        // Driver information
        auto driver_node = game_node.child("driver");
        if (driver_node) {
            game.driver_status = driver_node.attribute("status").value();
        }

        // Champs ecrits par notre fork depuis la structure du pilote. Un DAT
        // d'amont ne les porte pas : les champs restent alors vides, ce qui
        // est exactement ce qu'on veut, plutot qu'une valeur inventee.
        game.genre = game_node.child("genre").text().get();
        game.family = game_node.child("family").text().get();
        game.players = game_node.child("players").text().as_int(0);
        game.fb_hiscore = game_node.child("hiscore").text().as_int(0) != 0;

        read_roms(game_node, game);
        read_disks(game_node, game);
        read_devices(game_node, game);
        SampleFiles::read_dat(game_node, game);

        game.status = "missing";  // Default status
        game.dat_source = filename;  // Set the source DAT file
        game.dat_header = dat_header;
        game.emulator = emulator;

        if (!db->insertGame(game)) {
            std::cerr << "Erreur insertion jeu: " << game.name << std::endl;
            error_occurred = true;
            break;
        }

        games_count++;
    }

    // Commit or rollback transaction
    if (error_occurred) {
        db->rollbackTransaction();
        return -1;
    }

    if (!db->commitTransaction()) {
        std::cerr << "Erreur : impossible de valider la transaction" << std::endl;
        return -1;
    }
    return games_count;
}

std::vector<std::pair<std::string, std::string>> DatParser::dirPaths(const std::string& filepath, bool* readable) {
    std::vector<std::pair<std::string, std::string>> out;
    if (readable) *readable = false;
    if (datKind(filepath) != DatKind::Datafile) {
        // A -listxml has no <dir> ; a file that is no DAT has nothing.
        if (readable) *readable = std::filesystem::is_regular_file(std::filesystem::path(filepath));
        return out;
    }
    // Most DATs (every FinalBurn Neo one) have no <dir> at all : told by a
    // plain text search, without building the tree.
    if (!DatCmpText::is_file(filepath)) {
        std::ifstream in(std::filesystem::path(filepath), std::ios::binary);
        if (!in) return out;
        static const std::string kDir = "<dir";
        std::vector<char> chunk(1 << 20);
        std::string buf, carry;
        bool any = false;
        while (in && !any) {
            in.read(chunk.data(), (std::streamsize)chunk.size());
            const size_t got = (size_t)in.gcount();
            if (!got) break;
            buf.assign(carry);
            buf.append(chunk.data(), got);
            any = buf.find(kDir) != std::string::npos;
            carry = buf.size() >= kDir.size() ? buf.substr(buf.size() - (kDir.size() - 1)) : buf;
        }
        if (in.bad()) return out;
        if (!any) { if (readable) *readable = true; return out; }
    }
    pugi::xml_document doc;
    std::string error;
    auto root = load_datafile(filepath, doc, error);
    if (!root) return out;
    if (readable) *readable = true;
    std::vector<SetNode> sets;
    collect_sets(root, sets);
    for (const auto& s : sets)
        if (!s.dir.empty()) out.emplace_back(s.node.attribute("name").value(), s.dir);
    return out;
}

bool DatParser::isSoftwareListHeader(const std::string& headerName) {
    std::string h = headerName;
    std::transform(h.begin(), h.end(), h.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return h.find("software list") != std::string::npos;
}

DatParser::DatInfo DatParser::inspect(const std::string& filepath) {
    DatInfo info;
    info.kind = datKind(filepath);
    if (info.kind == DatKind::None) return info;

    // A ClrMamePro text DAT : read whole into its datafile tree, then the
    // same fields and counts as from the XML.
    if (info.kind == DatKind::Datafile && DatCmpText::is_file(filepath)) {
        pugi::xml_document doc;
        if (!DatCmpText::load_file(filepath, doc)) return info;
        const pugi::xml_node header = doc.child("datafile").child("header");
        info.name     = header.child("name").text().get();
        info.version  = header.child("version").text().get();
        info.declared = declaredMerge(header);
        std::vector<SetNode> sets;
        collect_sets(doc.child("datafile"), sets);
        for (const auto& set : sets) {
            if (std::strcmp(set.node.attribute("isdevice").value(), "yes") == 0) ++info.isdevice;
            for (auto ref : set.node.children("device_ref")) { (void)ref; ++info.device_refs; }
        }
        return info;
    }

    std::ifstream in(std::filesystem::path(filepath), std::ios::binary);
    if (!in) return info;

    // The header sits in the first kilobytes : read as text, never parsed.
    std::string head(1 << 16, '\0');
    in.read(&head[0], (std::streamsize)head.size());
    head.resize((size_t)in.gcount());
    auto between = [&](const std::string& from, const std::string& open, const std::string& close, size_t limit) {
        const size_t at = head.find(from);
        if (at == std::string::npos || at > limit) return std::string();
        const size_t b = head.find(open, at);
        if (b == std::string::npos || b > limit) return std::string();
        const size_t e = head.find(close, b + open.size());
        return e == std::string::npos ? std::string() : head.substr(b + open.size(), e - b - open.size());
    };
    const size_t header_end = std::min(head.find("</header>"), head.size());
    const size_t first_set = std::min({head.find("<machine"), head.find("<game"), head.size()});
    if (info.kind == DatKind::MameListxml) {
        info.name  = "MAME";
        info.build = between("<mame", "build=\"", "\"", first_set);
        info.version = info.build.substr(0, info.build.find(' '));
    } else {
        info.name    = between("<header", "<name>", "</name>", header_end);
        info.version = between("<header", "<version>", "</version>", header_end);
        info.build   = between("<datafile", "build=\"", "\"", first_set);
        const std::string force = between("<clrmamepro", "forcemerging=\"", "\"", header_end);
        const std::string rom   = between("<romcenter", "rommode=\"", "\"", header_end);
        if (force == "none" || rom == "unmerged") info.declared = "non-merged";
        else if (force == "split" || rom == "split") info.declared = "split";
        else if (force == "full" || rom == "merged") info.declared = "merged";
    }

    // The two counts, over the whole file, in chunks that overlap by the
    // length of the longest pattern.
    static const std::string kDevice = "isdevice=\"yes\"", kRef = "<device_ref ";
    in.clear();
    in.seekg(0);
    std::string buf, carry;
    std::vector<char> chunk(1 << 20);
    while (in) {
        in.read(chunk.data(), (std::streamsize)chunk.size());
        const size_t got = (size_t)in.gcount();
        if (!got) break;
        buf.assign(carry);
        buf.append(chunk.data(), got);
        for (const auto* pat : {&kDevice, &kRef}) {
            size_t n = 0;
            for (size_t at = buf.find(*pat); at != std::string::npos; at = buf.find(*pat, at + 1))
                if (at + pat->size() > carry.size()) ++n;   // not already counted in the previous chunk
            (pat == &kDevice ? info.isdevice : info.device_refs) += n;
        }
        const size_t keep = std::max(kDevice.size(), kRef.size()) - 1;
        carry = buf.size() > keep ? buf.substr(buf.size() - keep) : buf;
    }
    return info;
}

DatParser::DatKind DatParser::datKind(const std::string& filepath) {
    std::string ext = std::filesystem::path(filepath).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    if (ext != ".dat" && ext != ".xml") return DatKind::None;

    // La racine suffit, et elle est au debut : apres le prologue et la DTD
    // (160 lignes pour -listxml). « <!DOCTYPE mame » ou « <!ELEMENT mame »
    // ne contiennent pas « <mame », on peut donc chercher la balise telle
    // quelle.
    std::ifstream in(filepath, std::ios::binary);
    std::string head(64 * 1024, '\0');
    if (in) {
        in.read(&head[0], (std::streamsize)head.size());
        head.resize((size_t)in.gcount());
    } else {
        head.clear();
    }
    // A ClrMamePro text DAT, told by its first block.
    if (DatCmpText::looks_like(head)) return DatKind::Datafile;
    auto tag_at = [&](const char* tag) {
        const size_t len = std::strlen(tag);
        for (size_t p = head.find(tag); p != std::string::npos; p = head.find(tag, p + 1)) {
            const size_t q = p + len;
            if (q < head.size() && (head[q] == ' ' || head[q] == '>' || head[q] == '\t' ||
                                    head[q] == '\r' || head[q] == '\n'))
                return p;
        }
        return std::string::npos;
    };
    const size_t mame = tag_at("<mame"), datafile = tag_at("<datafile");
    if (mame != std::string::npos && (datafile == std::string::npos || mame < datafile))
        return DatKind::MameListxml;
    if (datafile != std::string::npos) return DatKind::Datafile;
    // Un .dat a toujours ete charge sans examen : il le reste, et c'est le
    // parseur qui dira s'il ne contient pas de <datafile>. Un .xml, lui,
    // n'est un DAT que si sa racine le dit : un dossier peut en contenir
    // d'autres.
    return ext == ".dat" ? DatKind::Datafile : DatKind::None;
}

bool DatParser::parseAllDatsToDatabase(const std::string& directory, std::shared_ptr<DatabaseManager> db) {
    if (!std::filesystem::exists(directory) || !std::filesystem::is_directory(directory)) {
        std::cerr << "Erreur : répertoire DAT non trouvé : " << directory << std::endl;
        return false;
    }

    // Clear existing data
    if (!db->clearAllData()) {
        std::cerr << "Erreur vidage base de données" << std::endl;
        return false;
    }

    int total_games = 0;
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.is_regular_file() && datKind(entry.path().string()) != DatKind::None) {
            std::cout << "Chargement du fichier DAT : " << entry.path().filename() << std::endl;
            int games_loaded = parseToDatabase(entry.path().string(), db);
            if (games_loaded >= 0) {
                total_games += games_loaded;
            } else {
                std::cerr << "Erreur chargement " << entry.path().filename() << std::endl;
                return false;
            }
        }
    }

    std::cout << "Tous les DAT ont été chargés dans la base de données (" << total_games << " jeux)" << std::endl;
    return true;
}

bool DatParser::synchronizeDatsToDatabase(const std::string& directory, std::shared_ptr<DatabaseManager> db) {
    if (!std::filesystem::exists(directory) || !std::filesystem::is_directory(directory)) {
        std::cerr << "Erreur : répertoire DAT non trouvé : " << directory << std::endl;
        return false;
    }
    
    std::cout << "[SYNC] Starting DAT ↔ DB synchronization..." << std::endl;
    
    // 1. Collecter tous les fichiers DAT existants
    std::vector<std::string> existing_dat_files;
    std::vector<std::string> outdated_files;
    
    for (const auto& entry : std::filesystem::directory_iterator(directory)) {
        if (entry.is_regular_file() && datKind(entry.path().string()) != DatKind::None) {
            std::string filename = entry.path().filename().string();
            existing_dat_files.push_back(filename);
            
            auto ftime = std::filesystem::last_write_time(entry);
            time_t last_modified = std::chrono::duration_cast<std::chrono::seconds>(ftime.time_since_epoch()).count();
            size_t file_size = std::filesystem::file_size(entry);
            
            if (!db->isDatFileUpToDate(filename, last_modified, file_size)) {
                outdated_files.push_back(entry.path().string());
                std::cout << "[SYNC] DAT modifié détecté: " << filename << std::endl;
            }
        }
    }
    
    // 2. Supprimer les DAT qui n'existent plus sur le disque
    if (!db->removeUnreferencedDatFiles(existing_dat_files)) {
        std::cerr << "[SYNC] Erreur nettoyage DAT obsolètes" << std::endl;
    }
    
    // 3. Supprimer les jeux des DAT modifiés/supprimés
    for (const auto& filepath : outdated_files) {
        std::string filename = std::filesystem::path(filepath).filename().string();
        std::cout << "[SYNC] Suppression des jeux du DAT: " << filename << std::endl;
        db->removeGamesFromDat(filename);
    }
    
    // 4. Recharger les DAT modifiés
    int updated_count = 0;
    for (const auto& filepath : outdated_files) {
        std::cout << "[SYNC] Rechargement: " << std::filesystem::path(filepath).filename() << std::endl;
        int games_loaded = parseToDatabase(filepath, db);
        if (games_loaded >= 0) {
            updated_count++;
        } else {
            std::cerr << "[SYNC] Erreur rechargement: " << filepath << std::endl;
        }
    }
    
    if (outdated_files.empty()) {
        std::cout << "[SYNC] ✅ No synchronization needed - DB up to date" << std::endl;
    } else {
        std::cout << "[SYNC] ✅ Synchronization completed: " << updated_count << "/" << outdated_files.size() << " DAT files reloaded" << std::endl;
    }
    
    return true;
}

std::string DatParser::extractSystemFromHeader(const std::string& headerName) {
    // Extract system name from header format: "FinalBurn Neo - System Games"
    size_t dashPos = headerName.find(" - ");
    if (dashPos != std::string::npos) {
        std::string systemPart = headerName.substr(dashPos + 3);
        // Remove " Games" suffix if present
        size_t gamesPos = systemPart.find(" Games");
        if (gamesPos != std::string::npos) {
            systemPart = systemPart.substr(0, gamesPos);
        }
        return systemPart;
    }
    // « MAME ROMs (split) » → « ROMs (split) » : ce qui suit la marque decrit
    // la collection, et c'est ce qui distingue le neogeo du DAT split (ses
    // seules ROMs) de celui du DAT bios-devices (tout ce qu'il lui faut). Un
    // numero de version eventuel (« MAME 0.289 ROMs (split) ») n'en fait pas
    // partie : il changerait l'identite de chaque set a chaque version.
    // « MAME » seul : le DAT ecrit depuis -listxml (MameCatalog::kHeader).
    if (headerName == "MAME") return "MAME";
    if (headerName.rfind("MAME ", 0) == 0) {
        std::string rest = headerName.substr(5);
        if (!rest.empty() && std::isdigit((unsigned char)rest[0])) {
            const size_t sp = rest.find(' ');
            rest = sp == std::string::npos ? std::string() : rest.substr(sp + 1);
        }
        if (!rest.empty()) return rest;
    }
    return "Unknown";
}
