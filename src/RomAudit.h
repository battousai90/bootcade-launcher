// src/RomAudit.h
//
// Library-wide audit: answers "what exactly is wrong with my collection?".
//
// The scan already tells you *how many* sets are available / incorrect / missing.
// This tells you *which*, and down to the individual ROM: which file is absent,
// which one carries the right data under the wrong name, and whether a correct
// copy of a missing piece happens to exist somewhere else in the library (in which
// case the set is repairable without downloading anything).
//
// It reads the content-addressed cache (zip_contents) filled by the scan, so it
// costs no disk I/O and never writes anything.
#pragma once

#include "DatabaseManager.h"
#include "RomInbox.h"   // for RomInbox::Callbacks
#include "RomResolve.h"
#include "RomScanner.h"
#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace RomAudit {

// The verdict on one ROM is RomResolve's : Present / WrongName / Corrupt /
// Absent, decided by the same rule the scanner applies.
using RomState = RomResolve::RomState;

struct RomEntry {
    std::string   name;
    unsigned long crc  = 0;
    uint64_t      size = 0;
    RomState      state = RomState::Absent;
    std::string   found_as;   // entry name, when it differs from `name`
    unsigned long found_crc = 0;  // CRC of the entry that answered; the wrong one when Corrupt
    // Where the data actually is, when not in the set's own archive: the
    // ancestor's archive that provides an inherited ROM (Present/WrongName in
    // a split collection), or another archive holding a good copy of an
    // Absent/Corrupt one, in this library first, else in another emulator's
    // or a source folder : in which case the set is repairable locally.
    std::string   found_in;
    // The DAT marks this ROM merge= : it belongs to the parent or the BIOS.
    bool          inherited = false;
    // Listed as it is in the DAT but marked merge= there : a ROM of the parent, whatever the
    // collection's style. What tells a set's own ROMs from the ones it only carries along.
    bool          merge_attr = false;
    // Set when an ancestor's archive satisfied it: that set's short name. An
    // audit that says "present" about a ROM the set's own zip does not hold
    // must be able to say who does.
    std::string   inherited_from;
    // A CHD rather than a ROM (GameEntry::is_chd) : `name` is the disk file
    // ("gds-0029a.chd"), identified by SHA1 instead of CRC, and `found_in` is
    // the file that answered.
    bool          is_disk = false;
    std::string   sha1, found_sha1;
};

struct GameEntry {
    std::string name, system, description, dat_header;
    // The sub-folder of its DAT's folder the DAT files the set's archive in
    // (DatLayout::Archive::dir) : "" at the root, "A/B" for <folder>/A/B.
    std::string dat_dir;
    std::string archive;              // archive that should hold the set
    bool        archive_found = false;
    std::string cloneof;              // parent's short name, empty if this is an original
    std::string status;               // "available" | "incorrect" | "missing"
    std::vector<RomEntry> roms;
    // Entries physically present in the archive but not required by any rom
    // above : a set can have these and still be "available" (they never stop
    // FBNeo from loading it), so they are tracked separately from the roms list.
    std::vector<std::string> extra_entries;
    int  absent = 0, wrong = 0, corrupt = 0;
    // Every absent ROM exists elsewhere in the library, so the set can be
    // reassembled locally rather than re-downloaded.
    bool repairable = false;
    // The user asked not to be told about this set any more. Its real status
    // is still computed and kept above, so the reason it was ignored can be
    // seen; but it counts in Report::ignored only, and is never offered for
    // repair.
    bool ignored = false;
    // A BIOS or device set (isbios in the DAT): not a game, but what other
    // sets of its system depend on through romof.
    bool is_bios = false;
    // A set of disk images (MAME's "CHDs (merged)" DAT) : `archive` is the
    // set's folder, every entry of `roms` a CHD. Never repairable, never
    // quarantined : Fix does not touch CHDs.
    bool is_chd = false;
    // A set with a zip AND CHDs (MAME's single-folder DAT : kinst) : `roms`
    // lists the zip's ROMs, then the disks (RomEntry::is_disk), and `status`
    // judges the two together. `zip_status` is the zip's own verdict : what
    // Fix, which never touches CHDs, acts on. Empty for every other set.
    bool        has_disks = false;
    std::string zip_status;
    // The archive is the set's own. False for a clone of a merged DAT, whose
    // content lives in its parent's archive : its row speaks for its part
    // only, and whole-archive actions (quarantine, extra files) belong to
    // the parent's row.
    bool archive_is_own = true;
    // `archive` is not named after the set but holds exactly its content :
    // the set left under a former file name (FinalBurn Neo renamed
    // spec_robo2048 to spec_robo2084). Reported as Misnamed rather than as a
    // missing set plus an orphan, and Fix MOVES the archive to Import, which
    // files it under the right name : a copy left the old one behind.
    bool misnamed_archive = false;
    // `archive` is named after the set and holds exactly its content, but
    // in another folder of its DAT's than the one the DAT files it in (at
    // the root instead of A/B, or the reverse). Fixed like a misnamed one :
    // MOVED to Import, which files it where the DAT says.
    bool misplaced_archive = false;
    // Le BIOS ou le parent absent sans lequel ce set ne peut pas tourner
    // (« BIOS msx.zip »), vide s'il ne lui manque rien. Ne change pas le
    // verdict du set (conforme ou non au DAT) : il dit seulement pourquoi un
    // set correct ne demarre pas.
    std::string missing_dependency;
    // Its samples (the DAT's <sample name=.../>), in samples/<sample_set>.zip :
    // part of the set. One absent makes `status` "incomplete" ; `zip_status`
    // keeps the zip's own verdict, what Fix acts on. Empty set : no sample.
    std::string sample_set;
    std::vector<std::string> samples, samples_missing;
    std::string samples_archive;      // the samples zip that answered, if any
};

// A BIOS set that is not available, and how many sets depend on it: in a
// split collection every one of those fails to load, however complete their
// own archives are. Worth one line of its own in the report.
struct BiosGap {
    std::string name, system, status;
    int dependents = 0;
};

// One entry inside an archive that no current DAT game claims at all : as
// opposed to GameEntry::extra_entries, which lives inside an archive a real
// game DOES own. Matches RomVault's own two colours for this exact case:
// Brown ("not needed here, but a copy is located elsewhere") when some other
// archive holds the same data, Purple ("not needed here, and a copy isn't
// located elsewhere") when nothing else in the library has it either.
struct OrphanEntry {
    std::string   name;
    unsigned long crc = 0;
    bool          copy_elsewhere = false;
};

// A whole archive that matches no game in the current DAT by name or by
// content : typically a leftover from a driver FBNeo has since renamed or
// dropped. The whole file is what gets quarantined; the per-entry breakdown
// is purely informational (same reasoning as RomVault's Brown/Purple split).
struct OrphanArchive {
    std::string path;
    std::vector<OrphanEntry> entries;
};

struct Report {
    std::string emulator = "fbneo";  // whose sets were audited
    std::vector<GameEntry> games;   // problem sets (or all, per `problems_only`)
    std::vector<OrphanArchive> orphans; // archives no game in the DAT claims at all
    int  total = 0, available = 0, incorrect = 0, missing = 0;
    int  repairable = 0;
    int  ignored = 0;               // sets the user chose not to hear about (not in the three above)
    std::vector<BiosGap> missing_bios;
    bool cancelled = false;
    bool pool_empty = false;        // no scan cache: results would be meaningless
    // What the scan cache held and why part of it was not used : archives
    // outside the audited ROM folders, or gone from the disk. For the one who
    // asks why a library the scan found shows up as missing.
    size_t cache_files = 0, outside_roots = 0, gone_from_disk = 0;
    std::string outside_sample, gone_sample;
    std::vector<std::string> roots;
};

// `dat_sources` narrows the audit to the games of those DAT files (the DAT
// group's selection); empty means every game of `emulator` the database
// holds. `emulator` is the group's : its sets, its ignored list, its style.
// `roms_paths` are that emulator's ROM directories.
Report audit(std::shared_ptr<DatabaseManager> db,
             const std::vector<std::string>& roms_paths,
             bool problems_only,
             const RomInbox::Callbacks& cb,
             const std::set<std::string>& dat_sources = {},
             const std::string& emulator = "fbneo");

} // namespace RomAudit
