// src/SampleFiles.cpp
#include "SampleFiles.h"

#include "RomArchive.h"

#include <zip.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <unordered_map>
#include <unordered_set>

#ifdef _WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace SampleFiles {
namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

bool at_root(const std::string& name) {
    return !name.empty() && name.find('/') == std::string::npos && name.find('\\') == std::string::npos;
}

// Les entrees de la racine de `archive`, extraites dans `dir` : nom -> fichier.
bool take(const std::string& archive, const std::string& dir,
          std::map<std::string, std::pair<std::string, std::string>>& by_lower, std::string& error) {
    std::vector<std::string> names;
    if (!RomArchive::list_names(archive, names)) { error = "cannot open " + archive; return false; }
    std::vector<std::string> wanted;
    for (const auto& n : names) if (at_root(n)) wanted.push_back(n);
    if (wanted.empty()) return true;
    std::unordered_map<std::string, std::string> files;
    if (!RomArchive::extract(archive, wanted, dir, files, error)) return false;
    for (const auto& [name, file] : files) by_lower[lower(name)] = {name, file};
    return true;
}

}  // namespace

void read_dat(const pugi::xml_node& game_node, Game& game) {
    for (auto s : game_node.children("sample")) {
        const std::string name = s.attribute("name").value();
        if (!name.empty() && std::find(game.samples.begin(), game.samples.end(), name) == game.samples.end())
            game.samples.push_back(name);
    }
    if (game.samples.empty()) return;
    game.sample_set = game_node.attribute("sampleof").value();
    if (game.sample_set.empty()) game.sample_set = game.name;
}

std::vector<std::string> missing(const std::vector<std::string>& entries, const std::vector<std::string>& wanted) {
    std::unordered_set<std::string> have;
    for (const auto& e : entries)
        if (at_root(e)) have.insert(lower(e));
    std::vector<std::string> out;
    for (const auto& n : wanted) {
        const std::string l = lower(n);
        if (!have.count(l + ".wav") && !have.count(l + ".flac") && !have.count(l + ".mp3")) out.push_back(n);
    }
    return out;
}

std::string folder(const std::vector<std::string>& roots) {
    for (const auto& root : roots) {
        std::error_code ec;
        if (!root.empty() && fs::is_directory(fs::path(root) / kFolder, ec)) return (fs::path(root) / kFolder).string();
    }
    for (const auto& root : roots)
        if (!root.empty()) return (fs::path(root) / kFolder).string();
    return {};
}

Stored store(const std::string& downloaded, const std::string& folder, const std::string& set,
             const std::vector<std::string>& wanted) {
    Stored out;
    std::error_code ec;
    if (folder.empty() || set.empty()) { out.error = "no samples folder"; return out; }
    fs::create_directories(folder, ec);
    const fs::path final_path = fs::path(folder) / (set + ".zip");
    const fs::path part_path  = fs::path(folder) / (set + ".zip.part");
    const fs::path work = fs::temp_directory_path(ec) / ("bootcade-samples-" + std::to_string(getpid()) + "-" + set);
    fs::remove_all(work, ec);
    fs::create_directories(work / "old", ec);
    fs::create_directories(work / "new", ec);

    // Ce que la bibliotheque avait, puis ce qui arrive (qui l'emporte).
    std::map<std::string, std::pair<std::string, std::string>> by_lower;
    bool ok = true;
    if (fs::is_regular_file(final_path, ec) && fs::path(downloaded) != final_path)
        ok = take(final_path.string(), (work / "old").string(), by_lower, out.error);
    if (ok) ok = take(downloaded, (work / "new").string(), by_lower, out.error);

    if (ok) {
        int zerr = 0;
        zip_t* z = zip_open(part_path.string().c_str(), ZIP_CREATE | ZIP_TRUNCATE, &zerr);
        if (!z) { ok = false; out.error = "cannot create " + part_path.string(); }
        for (auto it = by_lower.begin(); ok && it != by_lower.end(); ++it) {
            zip_source_t* zs = zip_source_file(z, it->second.second.c_str(), 0, -1);
            zip_int64_t at = zs ? zip_file_add(z, it->second.first.c_str(), zs, ZIP_FL_ENC_UTF_8 | ZIP_FL_OVERWRITE) : -1;
            if (at < 0) {
                if (zs) zip_source_free(zs);
                out.error = "cannot add " + it->second.first;
                ok = false;
            } else {
                zip_set_file_compression(z, (zip_uint64_t)at, ZIP_CM_DEFLATE, 0);
            }
        }
        if (z) {
            if (ok && zip_close(z) != 0) { out.error = std::string("cannot write ") + part_path.string(); ok = false; }
            if (!ok) zip_discard(z);
        }
    }
    if (ok) {
        fs::rename(part_path, final_path, ec);
        if (ec) { out.error = "cannot write " + final_path.string() + " : " + ec.message(); ok = false; }
    }
    if (!ok) fs::remove(part_path, ec);
    fs::remove_all(work, ec);
    if (!ok) return out;

    if (fs::path(downloaded) != final_path) fs::remove(downloaded, ec);
    std::vector<std::string> names;
    for (const auto& [l, e] : by_lower) names.push_back(e.first);
    out.ok = true;
    out.path = final_path.string();
    out.missing = missing(names, wanted);
    return out;
}

}  // namespace SampleFiles
