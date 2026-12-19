#include "arenaedm/io/root_io.hh"

#include "arenaedm/error.hh"

#include <TFile.h>
#include <TObjString.h>
#include <TParameter.h>
#include <TTree.h>

namespace arenaedm {
namespace edm {
namespace root_io {

namespace {

constexpr const char * kMagicName = "arenaedm_magic";
constexpr const char * kVersionName = "arenaedm_version";
constexpr const char * kRootTypeName = "arenaedm_root_type";
constexpr const char * kRootIDName = "arenaedm_root_id";
constexpr const char * kTypesName = "arenaedm_types";
constexpr const char * kNEventsName = "arenaedm_nevents";
// Version 3 is the columnar TTree layout. Version 4 is the same columns in
// RNTuple. Readers accept both so later tests can compare the two backends.

TObjString * require_string(TFile & file, const char * name) {
    auto * obj = dynamic_cast<TObjString *>(file.Get(name));
    if(!obj) {
        raise("ROOT codec: missing metadata %s", name);
    }
    return obj;
}

}  // namespace

TFile * open_create(const char * path) {
    if(!path || !path[0]) {
        raise("ROOT codec: empty output path");
    }
    auto * file = TFile::Open(path, "RECREATE");
    if(!file || file->IsZombie()) {
        raise("ROOT codec: cannot create %s", path);
    }
    return file;
}

TFile * open_read(const char * path) {
    if(!path || !path[0]) {
        raise("ROOT codec: empty input path");
    }
    auto * file = TFile::Open(path, "READ");
    if(!file || file->IsZombie()) {
        raise("ROOT codec: cannot open %s", path);
    }
    return file;
}

void write_meta(TFile & file, const Meta & meta) {
    file.cd();
    TObjString magic("AEDM");
    magic.Write(kMagicName);
    TParameter<int> version(kVersionName, meta.version);
    version.Write();
    TObjString rootType(meta.rootType.c_str());
    rootType.Write(kRootTypeName);
    TParameter<int> rootID(kRootIDName, static_cast<int>(meta.rootID));
    rootID.Write();

    // Type names are stored as one newline-separated string so the reader
    // can bind the same collection trees or ntuples that the writer produced.
    std::string joined;
    for(std::size_t i = 0; i < meta.types.size(); ++i) {
        if(i) joined.push_back('\n');
        joined += meta.types[i];
    }
    TObjString types(joined.c_str());
    types.Write(kTypesName);
    TParameter<int> nEvents(kNEventsName, meta.nEvents);
    nEvents.Write();
}

Meta read_meta(TFile & file) {
    const auto * magic = require_string(file, kMagicName);
    if(std::string(magic->GetString().Data()) != "AEDM") {
        raise("ROOT codec: bad magic");
    }
    auto * version = dynamic_cast<TParameter<int> *>(file.Get(kVersionName));
    if(!version) {
        raise("ROOT codec: missing metadata %s", kVersionName);
    }
    if(version->GetVal() != kTTreeFormatVersion
            && version->GetVal() != kRNTupleFormatVersion) {
        raise("ROOT codec: unsupported version %d", version->GetVal());
    }

    Meta meta;
    meta.version = version->GetVal();
    meta.rootType = require_string(file, kRootTypeName)->GetString().Data();
    auto * rootID = dynamic_cast<TParameter<int> *>(file.Get(kRootIDName));
    if(!rootID) {
        raise("ROOT codec: missing metadata %s", kRootIDName);
    }
    meta.rootID = static_cast<ObjectID>(rootID->GetVal());

    const std::string joined = require_string(file, kTypesName)->GetString().Data();
    std::string current;
    for(char ch : joined) {
        if(ch == '\n') {
            if(!current.empty()) meta.types.push_back(current);
            current.clear();
        } else {
            current.push_back(ch);
        }
    }
    if(!current.empty()) meta.types.push_back(current);

    auto * nEvents = dynamic_cast<TParameter<int> *>(file.Get(kNEventsName));
    if(!nEvents) {
        raise("ROOT codec: missing metadata %s", kNEventsName);
    }
    meta.nEvents = nEvents->GetVal();
    if(meta.nEvents < 0) {
        raise("ROOT codec: negative event count");
    }
    return meta;
}

TTree * require_tree(TFile & file, const char * name) {
    auto * tree = dynamic_cast<TTree *>(file.Get(name));
    if(!tree) {
        raise("ROOT codec: missing tree %s", name);
    }
    return tree;
}

void close_file(TFile * file) {
    if(!file) return;
    file->Close();
    delete file;
}

}  // namespace root_io
}  // namespace edm
}  // namespace arenaedm
