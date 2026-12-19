#pragma once

#include "arenaedm/edm/identity.hh"

#include <string>
#include <vector>

class TFile;
class TTree;

namespace arenaedm {
namespace edm {
namespace root_io {

/// Columnar TTree files use version 3. RNTuple files use version 4.
constexpr int kTTreeFormatVersion = 3;
constexpr int kRNTupleFormatVersion = 4;

/// File-level metadata stored beside the per-type collections.
struct Meta {
    std::string rootType;
    ObjectID rootID = kNullID;
    std::vector<std::string> types;
    /// Number of events stored in the file. One-shot write() stores 1.
    int nEvents = 1;
    /// On-disk format version. Readers accept both supported ROOT layouts.
    int version = kRNTupleFormatVersion;
};

/// Opens `path` for writing and replaces any existing file.
TFile * open_create(const char * path);

/// Opens `path` for reading. Raises if the file is missing or unreadable.
TFile * open_read(const char * path);

/// Writes magic, version, root identity, and the list of stored types.
void write_meta(TFile & file, const Meta & meta);

/// Reads and checks the metadata written by write_meta().
Meta read_meta(TFile & file);

/// Returns the named TTree or raises if it is absent.
TTree * require_tree(TFile & file, const char * name);

/// Closes and deletes a file opened by open_create() or open_read().
void close_file(TFile * file);

}  // namespace root_io
}  // namespace edm
}  // namespace arenaedm
