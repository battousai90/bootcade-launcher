// src/RomResolve.h
//
// The one place that decides whether a set is available, incorrect or missing.
//
// Three code paths used to carry their own copy of that rule : the live scan
// (one zip at a time, in parallel), the cache re-match after a DAT update, and
// the library audit. They agreed only as long as the rule stayed "every ROM the
// DAT lists must be in the set's own zip", which is the *non-merged* layout and
// nothing else. FBNeo DATs mark 85 % of Neo Geo ROMs and 56 % of arcade ROMs
// with merge= : in a *split* collection those live in the parent's zip (or the
// BIOS's), and a set that lacks them is complete, not broken.
//
// So the rule now takes the collection's style and, for inherited ROMs, a way
// to look at other archives. Callers plug in where those archives come from
// (a freshly read zip, the zip_contents cache, the audit's index); the rule
// itself never touches the disk or the database.
#pragma once

#include "DatabaseManager.h"
#include "DatLayout.h"
#include "Game.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace RomResolve {

// The folder a set's archive is expected in : its raw DAT header ("MAME ROMs
// (split)"), else the same header rebuilt from the emulator and the system.
// One DAT, one folder, as for FinalBurn Neo.
std::string expected_folder(const Game& g);

// Two verdicts on parts of one set (its zip and its CHDs) as one, by the rule
// a single archive follows : anything absent → "missing", else anything wrong
// → "incorrect", else "available". An empty status (no part to judge) yields
// the other one.
std::string combine_status(const std::string& a, const std::string& b);

// What one archive holds, keyed the way the scanner keys it: every entry name
// under its raw spelling *and* under RomScanner::normalize_name(), so ':' vs
// '-' never makes a set look wrong to one consumer and fine to another.
struct Archive {
    std::string path;                                            // empty for an archive not on disk
    std::unordered_map<std::string, unsigned long> crc_by_name;
    std::unordered_map<unsigned long, std::string> name_by_crc;  // first entry wins
    std::vector<std::string> entries;                            // raw names, one per real entry
    void add(const std::string& entry_name, unsigned long crc);
};

// Where inherited ROMs are looked for. Returns null when that set has no
// archive in the collection. The chain is followed through Game::romof, so the
// second callback has to resolve a set name within a system.
using ArchiveLookup = std::function<const Archive*(const Game& game)>;
using GameLookup    = std::function<Game(const std::string& name, const std::string& system)>;

enum class RomState {
    Present,    // right data, under the right name
    WrongName,  // right data, stored under another name
    Corrupt,    // the expected name is there, but the data is wrong
    Absent,     // nowhere it is allowed to be
};

struct RomVerdict {
    std::string   name;
    unsigned long crc  = 0;
    uint64_t      size = 0;
    RomState      state = RomState::Absent;
    std::string   found_as;        // entry name, when it differs from `name`
    unsigned long found_crc = 0;   // CRC of the entry that answered (differs from `crc` when Corrupt)
    std::string   found_in;        // archive path, when another set's archive provided it
    // Set only when an inherited ROM was satisfied by an ancestor's archive
    // rather than the set's own : which set (parent or BIOS short name)
    // provided it. This is what keeps a split audit explainable: "present,
    // from mslug2" rather than a bare "present" that the set's own zip cannot
    // account for.
    std::string   inherited_from;
    bool          inherited = false;  // the DAT marks this ROM merge=
};

struct Verdict {
    // "available" | "incorrect" | "missing" | "" (no ROMs) | "incomplete" :
    // l'archive du jeu est la et complete, mais des ROMs qu'il herite de son
    // BIOS ou de son parent manquent, parce que CEUX-LA manquent. Le jeu ne
    // peut pas tourner, et le joueur doit savoir que c'est pour ca.
    std::string status;
    std::vector<RomVerdict> roms;     // every non-nodump ROM, in DAT order
    std::vector<std::string> missing_sets;   // les ancetres absents (BIOS, parent)
};

// Whether the emulator can load `game` : `own` is the set's own archive
// (null when none was found : every ROM then counts as absent, save
// inherited ones an ancestor can still provide). With the lookups, a merge=
// ROM its own archive lacks is looked for up the romof chain, as the
// emulator does ; without them, only its own archive counts. This is the
// playable status, never the ROM Manager's verdict (DatLayout, RomAudit).
Verdict evaluate(const Game& game, const Archive* own,
                 const ArchiveLookup& archive_for, const GameLookup& game_for);

// One ROM against one archive : the rule every judgement uses. Present (the
// name holds the CRC), WrongName (the CRC is there under another name),
// Corrupt (the name is there with another CRC), Absent. `found_entry` and
// `found_crc` say which entry answered.
RomState probe_rom(const Archive* archive, const std::string& name, unsigned long crc,
                   std::string* found_entry = nullptr, unsigned long* found_crc = nullptr);

// Convenience: status only, same rule.
std::string status_of(const Game& game, const Archive* own,
                      const ArchiveLookup& archive_for, const GameLookup& game_for);

// ── CHDs ────────────────────────────────────────────────────────────────────
//
// A MAME disk image is a CHD file next to the zips, in a folder named after its
// set : <root>/<set>/<disk>.chd (or <root>/<DAT header>/<set>/<disk>.chd when
// the root holds one folder per DAT, as RomVault lays them out). CHDs weigh
// hundreds of megabytes : they are never read, never cached in zip_contents,
// never moved. Their header declares the SHA1 of their content, which is what
// the DAT lists : comparing the two is the whole verdict.

// The content SHA1 a CHD's header declares, lower-case hex ; empty when the
// file is not a CHD (v3, v4 or v5) or cannot be read. Reads the header only.
std::string chd_header_sha1(const std::string& path);

struct DiskVerdict {
    std::string name;          // disk name as the DAT gives it, without ".chd"
    std::string sha1;          // expected
    RomState    state = RomState::Absent;   // Present, Corrupt or Absent
    std::string path;          // the file that answered, when one did
    std::string found_sha1;    // what its header declares (differs when Corrupt)
};

struct DiskResult {
    std::string status;               // "available" | "incorrect" | "missing" | "" (no disk)
    std::string folder;               // the set folder the first found disk sits in
    std::vector<DiskVerdict> disks;
};

// Every disk of `game`, looked for under each of `roots`. A good copy anywhere
// wins over a wrong one ; status : all present → available, any absent →
// missing, else incorrect.
//
// `beside` : folders that may hold <set>/<disk>.chd themselves, looked at after
// the roots for a FinalBurn Neo set only. See disk_folders.
DiskResult evaluate_disks(const Game& game, const std::vector<std::string>& roots,
                          const std::vector<std::string>& beside = {});

// Where else the CHDs of FinalBurn Neo sets may be : every folder that holds an
// archive (`archive_folders`), at any depth, then the emulator's own HDD folder.
std::vector<std::string> disk_folders(const std::vector<std::string>& archive_folders);

// The folder FinalBurn Neo must be given as its HDD path (szAppHDDPath) to open
// the disks found : it reads <HDD path>/<set or parent>/<disk>.chd, so the one
// that holds the set folders. It takes a single one : the folder with the most
// good disks, then with the most disks at all : the emulator opens a CHD whose
// SHA1 is not the DAT's, and only it can say whether the game runs with it.
// The first on a tie. Empty when no disk was found.
std::string hdd_path(const DiskResult& disks);

// ── The zip_contents cache as a source of archives ──────────────────────────
//
// Built once from DatabaseManager::getAllZipContents(); indexes every cached
// archive by the lower-cased stem of its filename. Several archives can share
// a stem (the same short name under two systems, or an outbox someone added to
// roms_paths next to the library) : `for_game` scores each candidate by how
// many of the set's own ROMs it satisfies and takes the best, breaking a tie
// by the folder whose name matches the set's DAT header. Same tie-break as the
// audit, so the two never claim different archives for the same set.
class CacheIndex {
public:
    // Whether each archive is checked on disk before being indexed. Scans
    // forget the archives that disappeared (RomScanner::prune_zip_cache), so
    // the cache can be trusted as it stands ; the ROM manager still checks,
    // because its own moves (Fix, Quarantine) land before the scan that
    // follows them.
    enum class OnDisk { Verify, Trust };

    // `roots` restricts the index to archives under the configured ROM
    // directories; empty accepts everything the cache knows. With Verify,
    // archives that no longer exist on disk are skipped too.
    CacheIndex(std::shared_ptr<DatabaseManager> db, const std::vector<std::string>& roots,
               OnDisk on_disk = OnDisk::Verify);

    const Archive* for_game(const Game& game) const;
    // The archives named `set` in a folder named `folder` (a directory of
    // that name under a root, or a root of that name), compared without
    // case. Where a DAT's archives must be, and nowhere else. `dir` : the
    // sub-folder the DAT files the set in (Game::dat_dir, "A/B"), the
    // archive then being <folder>/A/B/<set>.zip.
    std::vector<const Archive*> in_folder(const std::string& folder, const std::string& set,
                                          const std::string& dir = "") const;
    // The archives named `set` anywhere inside a folder named `folder`, at
    // any depth : where a set the DAT files elsewhere in its folder may have
    // been left (at its root instead of its sub-folder, or the reverse).
    std::vector<const Archive*> in_tree(const std::string& folder, const std::string& set) const;
    const Archive* by_path(const std::string& path) const;
    const std::unordered_map<std::string, Archive>& all() const { return m_archives; }
    // Every folder that holds an archive, once.
    std::vector<std::string> folders() const;
    size_t         size() const { return m_archives.size(); }
    bool           empty() const { return m_archives.empty(); }
    // Ce que le cache du scan contenait, et pourquoi ce n'est pas tout dans l'index :
    // archives hors des dossiers de ROMs, ou qui n'existent plus sur le disque.
    size_t cache_files() const { return m_cache_files; }
    size_t outside_roots() const { return m_outside; }
    size_t gone_from_disk() const { return m_gone; }
    const std::string& outside_sample() const { return m_outside_sample; }
    const std::string& gone_sample() const { return m_gone_sample; }

private:
    std::unordered_map<std::string, Archive>                  m_archives;   // path → contents
    std::unordered_map<std::string, std::vector<std::string>> m_by_stem;    // lower stem → paths
    std::unordered_set<std::string>                           m_headers;    // every DAT header the database knows
    std::unordered_map<std::string, std::vector<std::string>> m_by_folder;  // lower "folder\x1fstem" → paths
    size_t m_cache_files = 0, m_outside = 0, m_gone = 0;
    std::string m_outside_sample, m_gone_sample;
};

// ── Reading a DAT : its merge mode and its folder ───────────────────────────

// How each loaded DAT file is read : the merge mode its traits and its rule
// give (DatSource::effective_merge, "" for a DAT without links) and the
// folder its sets belong in (its rule's, else its header).
struct DatReading {
    std::string mode;
    std::string folder;
    std::string emulator;   // its group's
};
std::unordered_map<std::string, DatReading> dat_readings(std::shared_ptr<DatabaseManager> db);

// One emulator's DATs, as a ROM manager reads them : its sets loaded once,
// each DAT's reading, and each DAT's layout built when first asked for.
// What Import, Outbox and the audit share to say what an archive must hold.
class LayoutBook {
public:
    LayoutBook(std::shared_ptr<DatabaseManager> db, const std::string& emulator);
    const std::vector<Game>& games() const { return m_games; }
    const Game* game(const std::string& name, const std::string& system) const;
    // The layout of the DAT `dat` (a DAT file name, Game::dat_source).
    const DatLayout::Layout& layout_of(const std::string& dat);
    // How `dat` is read ; an empty reading when the DAT is not known.
    const DatReading& reading_of(const std::string& dat) const;
    // The archive `game` belongs in, and the folder of its DAT. Null when
    // its DAT expects nothing for it.
    const DatLayout::Archive* archive_for(const Game& game, std::string* folder = nullptr);

private:
    std::vector<Game> m_games;
    std::unordered_map<std::string, size_t> m_by_key;     // "name\x1fsystem"
    std::unordered_map<std::string, DatReading> m_readings;
    std::unordered_map<std::string, std::unique_ptr<DatLayout::Layout>> m_layouts;
};

// The CHDs `disks` of the archive `set` (DatLayout), looked for in its folder
// of `folder` under each root : <root>/<folder>/<dir>/<set>/<disk>.chd, or
// <root>/<dir>/<set>/<disk>.chd when the root is that folder (`dir` : the
// DAT's sub-folder for the set, empty at its root). Judged by the SHA1
// their header declares.
DiskResult evaluate_layout_disks(const std::string& set, const std::vector<DatLayout::DiskEntry>& disks,
                                 const std::vector<std::string>& roots, const std::string& folder,
                                 const std::string& dir = "");

// Whether the file `path` sits in <folder>/<dir> : its parent directories,
// read upwards, are dir's components then `folder` (compared without case).
// `dir` empty : its parent is named `folder`.
bool sits_in(const std::string& path, const std::string& folder, const std::string& dir);

// ── Samples ─────────────────────────────────────────────────────────────────
//
// The recorded sounds a set lists (<sample name="x"/>), in the archive its DAT
// names (Game::sample_set) inside a folder named "samples" : FinalBurn Neo
// reads <samples>/<set>.zip and looks for x.wav, then x.flac, then x.mp3, at
// the archive's root, case ignored (samples.cpp, zipfn.cpp). The DAT gives no
// CRC : a name that is there is the sample. They are part of the set : one
// absent makes it "incomplete".

// The rule itself, and where they go : SampleFiles.
inline constexpr const char* kSamplesFolder = "samples";

struct SampleResult {
    std::string set;                    // the archive's name, without ".zip"
    std::string path;                   // the archive that answered, when one did
    std::vector<std::string> missing;   // in DAT order
    // "" (no sample), "available", "incomplete".
    std::string status;
};

// Every sample of `game`, in the archive FinalBurn Neo opens : <set>.zip in a
// "samples" folder the cache knows, else <set>.7z (ZipOpen's order).
SampleResult evaluate_samples(const Game& game, const CacheIndex& index);

// ── The playable status (games.status, what the game list shows) ───────────
//
// Can the emulator load this set? It reads the set's own archive, then its
// parent's and its BIOS's for the ROMs the DAT marks merge= : whatever the
// merge mode its DAT is read with. This is not the ROM Manager's verdict
// (RomAudit, DatLayout), and never feeds it.

// Re-derive the playable status of every set that inherits at least one ROM,
// from the cache alone : no disk I/O. Sets whose own archive is not
// in the cache are left untouched: the cache cannot say anything about them,
// and a stale cache must not turn a real set into a missing one.
//
// `touched` narrows the pass after an incremental scan: the lower-cased short
// names of the sets whose archives were just (re)read. A set is re-derived
// when its own name is in there, or any ancestor's is : a rescanned parent
// changes what its clones can inherit. Empty means every set.
//
// Returns the number of statuses that actually changed.
int resolve_inherited_from_cache(std::shared_ptr<DatabaseManager> db,
                                 const std::vector<std::string>& roots,
                                 const std::unordered_set<std::string>& touched = {},
                                 const std::string& emulator = "fbneo");

// Re-derive the playable status of EVERY set of one emulator from the cache
// alone : the set's own archive (CacheIndex), then its romof chain for
// inherited ROMs. Unlike the pass above, a set the cache has
// no archive for becomes "missing" : this is the whole verdict for that
// emulator, not a correction on top of a per-file scan. Only rows whose
// status changes are written. Used by the MAME scan (ROMScanDialog), whose
// files are read into zip_contents first, and after a DAT update.
//
// `progress(done, total)` returning false stops the pass; what was decided
// so far is kept.
struct CacheResolveResult {
    // CHDs are evaluated too, by their headers (evaluate_disks) : no cache
    // holds them. A set with both a zip and CHDs (single-folder MAME DAT) gets
    // one verdict for the two (combine_status). They count in the totals.
    int evaluated = 0, available = 0, incorrect = 0, missing = 0, incomplete = 0;
    int changed = 0;
    bool cancelled = false;
};
CacheResolveResult resolve_all_from_cache(std::shared_ptr<DatabaseManager> db,
                                          const std::vector<std::string>& roots,
                                          const std::string& emulator,
                                          const std::function<bool(size_t, size_t)>& progress = {});

// After a DAT update : judge only the sets that are new or whose ROM
// definition changed (`changed`, keys "name\x1fsystem"), from the cache as it
// stands, without touching the disk (CacheIndex::OnDisk::Trust). A set whose
// parent or BIOS changed is judged again too, since what it inherits may
// have, but only when the cache holds its own archive : otherwise its status
// from the last scan stands. Same counters and progress as above.
CacheResolveResult resolve_changed_from_cache(std::shared_ptr<DatabaseManager> db,
                                              const std::vector<std::string>& roots,
                                              const std::string& emulator,
                                              const std::unordered_set<std::string>& changed,
                                              const std::function<bool(size_t, size_t)>& progress = {});

// Whether `path` lies under one of `roots`, compared as written (no disk
// access) : both sides are expected canonical, as zip_contents stores them.
bool under_any_root(const std::string& path, const std::vector<std::string>& roots);

} // namespace RomResolve
