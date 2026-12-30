// tools/test_samples.cpp
//
// Controle de la regle des samples de FinalBurn Neo (SampleFiles) : lecture du
// DAT (<sample>, sampleof), recherche d'un sample comme FinalBurn Neo la fait
// (x.wav, x.flac, x.mp3, a la racine, casse ignoree), rangement de ce que le
// Download tab recoit dans samples/<set>.zip (fusion, zip ou 7z), choix du
// dossier des samples.
//
// Lance par scripts/test-samples.sh : compile hors de build/, dans un dossier
// jetable ; n'ecrit que dans ce dossier.
#include "../src/SampleFiles.h"
#include "../src/RomArchive.h"
#include "../src/RomScanner.h"

#include <archive.h>
#include <archive_entry.h>
#include <zip.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>

namespace fs = std::filesystem;

// RomArchive.cpp en emprunte une au scanner ; les tests ne la sollicitent pas.
bool RomScanner::read_zip_entries(const std::string&, std::vector<ZipEntry>&) { return false; }

static int failures = 0, checks = 0;
static void expect(bool ok, const std::string& what) {
    ++checks;
    if (!ok) { ++failures; std::cout << "ECHEC : " << what << "\n"; }
    else std::cout << "ok     " << what << "\n";
}
static std::string join(const std::vector<std::string>& v) {
    std::string s;
    for (const auto& x : v) s += (s.empty() ? "" : ",") + x;
    return s;
}

static void make_zip(const fs::path& p, const std::map<std::string, std::string>& files) {
    int err = 0;
    zip_t* z = zip_open(p.string().c_str(), ZIP_CREATE | ZIP_TRUNCATE, &err);
    for (const auto& [n, data] : files) {
        void* buf = std::malloc(data.size() ? data.size() : 1);
        std::memcpy(buf, data.data(), data.size());
        zip_file_add(z, n.c_str(), zip_source_buffer(z, buf, data.size(), 1), ZIP_FL_OVERWRITE);
    }
    zip_close(z);
}
static void make_7z(const fs::path& p, const std::map<std::string, std::string>& files) {
    archive* a = archive_write_new();
    archive_write_set_format_7zip(a);
    archive_write_open_filename(a, p.string().c_str());
    for (const auto& [n, data] : files) {
        archive_entry* e = archive_entry_new();
        archive_entry_set_pathname(e, n.c_str());
        archive_entry_set_size(e, (la_int64_t)data.size());
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_write_header(a, e);
        archive_write_data(a, data.data(), data.size());
        archive_entry_free(e);
    }
    archive_write_close(a);
    archive_write_free(a);
}
static std::map<std::string, std::string> zip_content(const fs::path& p) {
    std::map<std::string, std::string> out;
    int err = 0;
    zip_t* z = zip_open(p.string().c_str(), ZIP_RDONLY, &err);
    if (!z) return out;
    for (zip_int64_t i = 0; i < zip_get_num_entries(z, 0); ++i) {
        zip_stat_t st;
        zip_stat_index(z, (zip_uint64_t)i, 0, &st);
        std::string data(st.size, '\0');
        zip_file_t* f = zip_fopen_index(z, (zip_uint64_t)i, 0);
        if (st.size) zip_fread(f, data.data(), st.size);
        zip_fclose(f);
        out[st.name] = data;
    }
    zip_close(z);
    return out;
}

static Game parse(const char* xml) {
    pugi::xml_document doc;
    doc.load_string(xml);
    Game g;
    g.name = doc.child("game").attribute("name").value();
    SampleFiles::read_dat(doc.child("game"), g);
    return g;
}

int main() {
    const fs::path work = fs::path(std::getenv("WORK"));

    // ── Le DAT ──────────────────────────────────────────────────────────────
    Game armora = parse(R"(<game name="armora"><rom name="a.bin"/><sample name="loexp"/><sample name="jeepfire"/></game>)");
    expect(armora.sample_set == "armora" && join(armora.samples) == "loexp,jeepfire", "DAT : sans sampleof, l'archive est celle du jeu");
    Game clone = parse(R"(<game name="armorap" cloneof="armora" sampleof="armora"><sample name="loexp"/></game>)");
    expect(clone.sample_set == "armora", "DAT : un clone lit l'archive de sampleof");
    Game dup = parse(R"(<game name="dkong"><sample name="walk"/><sample name="walk"/><sample name="jump"/></game>)");
    expect(join(dup.samples) == "walk,jump", "DAT : un sample cite deux fois compte une fois");
    Game none = parse(R"(<game name="pacman" sampleof="pacman"><rom name="a"/></game>)");
    expect(none.samples.empty() && none.sample_set.empty(), "DAT : sans <sample>, rien a chercher (meme avec sampleof)");

    // ── La regle de FinalBurn Neo ───────────────────────────────────────────
    const std::vector<std::string> want{"shot", "boom", "music"};
    expect(SampleFiles::missing({"shot.wav", "boom.wav", "music.wav"}, want).empty(), "regle : tout en .wav");
    expect(SampleFiles::missing({"shot.flac", "boom.mp3", "music.wav"}, want).empty(), "regle : .flac et .mp3 acceptes");
    expect(SampleFiles::missing({"SHOT.WAV", "Boom.Wav", "MUSIC.mp3"}, want).empty(), "regle : casse ignoree");
    expect(join(SampleFiles::missing({"sub/shot.wav", "boom.wav", "music.wav"}, want)) == "shot", "regle : un sous-dossier ne compte pas");
    expect(join(SampleFiles::missing({"shot.ogg", "boom.wav", "music.wav"}, want)) == "shot", "regle : .ogg n'est pas lu par FinalBurn Neo");
    expect(join(SampleFiles::missing({}, want)) == "shot,boom,music", "regle : archive vide, tout manque (ordre du DAT)");
    expect(join(SampleFiles::missing({"shot"}, want)) == "shot,boom,music", "regle : un nom sans extension ne compte pas");

    // ── Le rangement ────────────────────────────────────────────────────────
    const fs::path lib = work / "lib" / "samples";
    const fs::path dl = work / "dl";
    fs::create_directories(dl);
    make_zip(dl / "armora.zip", {{"loexp.wav", "L1"}, {"jeepfire.wav", "J1"}});
    auto st = SampleFiles::store((dl / "armora.zip").string(), lib.string(), "armora", armora.samples);
    expect(st.ok && st.missing.empty() && fs::exists(lib / "armora.zip"), "rangement : zip recu -> samples/armora.zip complet");
    expect(!fs::exists(dl / "armora.zip") && !fs::exists(lib / "armora.zip.part"), "rangement : rien ne traine (.part, telechargement)");

    make_zip(lib / "sot4w.zip", {{"a.wav", "OLD-A"}, {"b.wav", "OLD-B"}});
    make_zip(dl / "sot4w.zip", {{"b.wav", "NEW-B"}, {"c.wav", "NEW-C"}});
    st = SampleFiles::store((dl / "sot4w.zip").string(), lib.string(), "sot4w", {"a", "b", "c", "d"});
    auto c = zip_content(lib / "sot4w.zip");
    expect(c["a.wav"] == "OLD-A" && c["c.wav"] == "NEW-C", "rangement : fusion, rien de la bibliotheque ne se perd");
    expect(c["b.wav"] == "NEW-B", "rangement : ce qui arrive remplace le meme nom");
    expect(st.ok && join(st.missing) == "d", "rangement : ce qui manque encore est dit");

    make_7z(dl / "donpachi.7z", {{"voice1.wav", "V1"}, {"voice2.flac", "V2"}, {"readme/info.txt", "x"}});
    st = SampleFiles::store((dl / "donpachi.7z").string(), lib.string(), "donpachi", {"voice1", "voice2"});
    c = zip_content(lib / "donpachi.zip");
    expect(st.ok && st.missing.empty() && c.size() == 2 && c["voice2.flac"] == "V2", "rangement : un .7z devient un .zip, racine seulement");

    st = SampleFiles::store((dl / "absent.zip").string(), lib.string(), "absent", {"x"});
    expect(!st.ok && !fs::exists(lib / "absent.zip"), "rangement : un telechargement illisible n'ecrit rien");

    // ── Le dossier ──────────────────────────────────────────────────────────
    fs::create_directories(work / "r1");
    fs::create_directories(work / "r2" / "samples");
    expect(SampleFiles::folder({(work / "r1").string(), (work / "r2").string()}) == (work / "r2" / "samples").string(),
           "dossier : le premier dossier de ROMs qui en a un");
    expect(SampleFiles::folder({(work / "r1").string()}) == (work / "r1" / "samples").string(), "dossier : sinon dans le premier");
    expect(SampleFiles::folder({}).empty(), "dossier : aucun dossier de ROMs, rien");

    std::cout << "\n" << (checks - failures) << " / " << checks << " controles reussis\n";
    return failures ? 1 : 0;
}
