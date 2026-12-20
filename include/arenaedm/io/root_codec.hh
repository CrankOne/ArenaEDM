#pragma once

/// Optional ROOT backend for the collection-plus-ID visitor model.
///
/// Both ROOT layouts store one collection per compound type. Each TTree row
/// or RNTuple entry is one event: `arenaedm_ids` holds the object IDs of that
/// type, and every field is a column with one value per object. Those IDs are
/// assigned from 1 for each type in one event. References are object IDs, not
/// nested ROOT objects, so shared hits and self-references keep identity.
/// Collections store keys and either values or IDs. Unions store the active
/// alternative index and the payload of that alternative.
///
/// The visitor walk and column buffers are shared. `set_format()` chooses
/// TTree or RNTuple for writing. Readers pick the layout from the file
/// version.
///
/// Per-event identity tables are selected by PoolTraits<T>::id and indexed by
/// the dense object ID. They allocate from a MemoryBlock owned by the codec.
/// ROOT column buffers stay on the heap because TTree and RNTuple keep those
/// vector addresses across events.
///
/// This header is compiled only when ARENAEDM_WITH_ROOT is on. The codec
/// target uses C++20 because the local ROOT distribution requires it. The
/// core ArenaEDM library stays C++17 and does not include this header.

#include "arenaedm/config.hh"

#if !_M_arenaedm_with_root
#   error "arenaedm/io/root_codec.hh requires ARENAEDM_WITH_ROOT=ON"
#endif

#include "arenaedm/edm/detect.hh"
#include "arenaedm/edm/identity.hh"
#include "arenaedm/edm/traits.hh"
#include "arenaedm/error.hh"
#include "arenaedm/io/root_io.hh"
#include "arenaedm/mem/pools.hh"

#include <ROOT/RNTupleModel.hxx>
#include <ROOT/RNTupleReader.hxx>
#include <ROOT/RNTupleView.hxx>
#include <ROOT/RNTupleWriter.hxx>
#include <ROOT/RError.hxx>
#include <TFile.h>
#include <TTree.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace arenaedm {
namespace edm {

class RootCodec;

/// Selects the ROOT collection layout used by RootCodec.
enum class RootFormat {
    TTree,
    RNTuple
};

namespace root_detail {

/// Type-erased column buffer for one field or union alternative.
///
/// capture() appends one object's value. restore_at() writes column `index`
/// back into one object. append_default() keeps union payload columns aligned
/// when that alternative is inactive. RNTuple models are frozen at writer
/// creation, so fields are attached only after the first event of a type has
/// discovered its columns.
struct FieldIO {
    virtual ~FieldIO() = default;
    virtual void bind_write_tree(TTree & tree) = 0;
    virtual void bind_read_tree(TTree & tree) = 0;
    virtual void attach_write(ROOT::RNTupleModel & model) = 0;
    virtual void publish_write() = 0;
    virtual void bind_read(ROOT::RNTupleReader & reader) = 0;
    virtual void load_read(std::uint64_t entry) = 0;
    virtual void clear_write() = 0;
    virtual void capture(const void * attr, RootCodec & codec) = 0;
    virtual void append_default() = 0;
    virtual void restore_at(std::size_t index, void * attr, RootCodec & codec) = 0;
};

/// Turns a ROOT RNTuple exception into the codec's snprintf error type.
inline void raise_root(const ROOT::RException & ex) {
    raise("ROOT codec: %s", ex.what());
}

/// True for collections that can size their storage before restore inserts.
template<typename C, typename = void>
struct has_reserve : std::false_type {};

template<typename C>
struct has_reserve<C, std::void_t<decltype(std::declval<C &>().reserve(std::size_t{}))>>
    : std::true_type {};

}  // namespace root_detail

class RootCodec {
public:
    /// Registers type-erased collect/create/fill operations for compound T.
    template<typename T>
    void bind() {
        TypeOps ops;
        ops.name = Traits<T>::typeName;
        ops.collect = [](RootCodec & self, const void * ptr) {
            self.collect_one(*static_cast<const T *>(ptr));
        };
        ops.create = [](RootCodec & self, LocalMemory & lmem, ObjectID id) -> void * {
            auto obj = lmem.create<T>(lmem);
            self.typed_read_refs<T>()[id] = obj;
            // The restore loop keeps this pointer. Identity lookups still use
            // the typed Ref table when a later field resolves an ID.
            return obj.get();
        };
        ops.reserve_read = [](RootCodec & self, std::size_t n) {
            // Size the dense ID table before the first insert. MemoryBlock
            // does not reclaim abandoned vector storage until scratch reset.
            self.typed_read_refs<T>().reserve(n);
        };
        ops.write_row = [](RootCodec & self, const void * ptr, TypeState & state) {
            self.write_row(*static_cast<const T *>(ptr), state);
        };
        ops.bind_read = [](RootCodec & self, TypeState & state, void * ptr) {
            self.bind_read_row(*static_cast<T *>(ptr), state);
        };
        ops.read_row = [](RootCodec & self, void * ptr, std::size_t index,
                          TypeState & state, LocalMemory & lmem) {
            self.read_row(*static_cast<T *>(ptr), index, state, lmem);
        };
        _ops[ops.name] = ops;
        _states[ops.name] = TypeState{};
        _states[ops.name].name = ops.name;
    }

    /// Writes one reachable graph to a new ROOT file. Equivalent to
    /// open_output(), write_event(), close_output().
    template<typename Root>
    void write(const std::string & path, Root & root) {
        open_output(path);
        try {
            write_event(root);
            close_output();
        } catch(...) {
            close_output();
            throw;
        }
    }

    /// Reads the first event of a ROOT file produced by write() or the
    /// streaming writer. Equivalent to open_input(), read_event(), close_input().
    template<typename Root>
    mem::Ref<Root> read(const std::string & path, LocalMemory & lmem) {
        open_input(path);
        try {
            auto result = read_event<Root>(lmem);
            close_input();
            if(!result) {
                raise("ROOT codec: file %s contains no events", path.c_str());
            }
            return result;
        } catch(...) {
            close_input();
            throw;
        }
    }

    /// Chooses TTree or RNTuple for later writes. Readers ignore this and use
    /// the format stored in the file.
    void set_format(RootFormat format) {
        if(_writing || _reading) {
            raise("ROOT codec: cannot change format while a file is open");
        }
        _format = format;
    }

    RootFormat format() const { return _format; }

    /// Opens `path` for a sequence of events. Trees or RNTuple writers stay
    /// alive until close_output() so later events can append rows or entries.
    void open_output(const std::string & path) {
        close_output();
        close_input();
        _path = path;
        _file = root_io::open_create(path.c_str());
        _file->cd();
        if(_format == RootFormat::TTree) {
            _eventIndex = new TTree("arenaedm_events", "arenaedm_events");
            _eventIndex->Branch("root_id", &_rootIDBuf);
        } else {
            try {
                // The event index is a small RNTuple of root object IDs, one
                // entry per event. Type ntuples are created later, once their
                // columns are known.
                auto model = ROOT::RNTupleModel::Create();
                _rootIDField = model->MakeField<std::uint32_t>("root_id");
                _eventWriter = ROOT::RNTupleWriter::Append(
                        std::move(model), "arenaedm_events", *_file);
            } catch(const ROOT::RException & ex) {
                root_io::close_file(_file);
                _file = nullptr;
                root_detail::raise_root(ex);
            }
        }
        _nEvents = 0;
        _writing = true;
        _rootType.clear();
        _fileTypes.clear();
        _writeOrder.clear();
        for(auto & entry : _states) entry.second.reset_write();
    }

    /// Appends one event. Object IDs restart at 1 for every event.
    ///
    /// Each type that has objects in this event contributes one TTree row or
    /// RNTuple entry. Field values are appended into per-event columns, then
    /// the row or entry is filled once. A type with no objects in this event
    /// writes nothing.
    template<typename Root>
    void write_event(Root & root) {
        if(!_writing || !_file) {
            raise("ROOT codec: output file is not open");
        }
        reset_scratch();
        collect_one(root);

        if(_rootType.empty()) {
            _rootType = Traits<Root>::typeName;
        } else if(_rootType != Traits<Root>::typeName) {
            raise("ROOT codec: root type %s does not match %s",
                  Traits<Root>::typeName, _rootType.c_str());
        }

        _file->cd();
        try {
            for(const auto & typeName : _writeOrder) {
                auto objects = _writeObjects.find(typeName);
                if(objects == _writeObjects.end() || objects->second.empty()) continue;
                TypeState & state = _states[typeName];
                state.name = typeName;
                if(_format == RootFormat::TTree) ensure_write_tree(state);
                state.clear_columns();
                const auto & ops = require_ops(typeName);
                for(const void * ptr : objects->second) {
                    state.writeIDs.push_back(write_ids(typeName.c_str())[ptr]);
                    ops.write_row(*this, ptr, state);
                }
                state.eventNo = static_cast<std::uint32_t>(_nEvents);
                if(_format == RootFormat::TTree) {
                    state.tree->Fill();
                } else {
                    // The first filled event of a type freezes the RNTuple
                    // schema from the columns just captured.
                    if(!state.writer) ensure_writer(state);
                    *state.writeIDsField = state.writeIDs;
                    *state.writeEventField = state.eventNo;
                    for(auto & field : state.fields) {
                        if(field) field->publish_write();
                    }
                    state.writer->Fill();
                }
            }
            _rootIDBuf = id_of(root);
            if(_format == RootFormat::TTree) {
                _eventIndex->Fill();
            } else {
                *_rootIDField = _rootIDBuf;
                _eventWriter->Fill();
            }
        } catch(const ROOT::RException & ex) {
            root_detail::raise_root(ex);
        }
        ++_nEvents;
        if(std::find(_fileTypes.begin(), _fileTypes.end(), _rootType) == _fileTypes.end()) {
            _fileTypes.push_back(_rootType);
        }
        for(const auto & typeName : _writeOrder) {
            if(std::find(_fileTypes.begin(), _fileTypes.end(), typeName) == _fileTypes.end()) {
                _fileTypes.push_back(typeName);
            }
        }
    }

    /// Commits trees or RNTuples, writes metadata, then closes the output file.
    void close_output() {
        if(!_writing) return;
        try {
            if(_file) {
                _file->cd();
                if(_format == RootFormat::TTree) {
                    if(_eventIndex) _eventIndex->Write();
                    for(const auto & typeName : _fileTypes) {
                        auto it = _states.find(typeName);
                        if(it != _states.end() && it->second.tree) {
                            it->second.tree->Write();
                        }
                    }
                } else {
                    // Writers must be destroyed before metadata keys are
                    // written so the RNTuple pages are committed into the
                    // same TFile. Field pointers borrow the writer model.
                    release_writers();
                }
                root_io::Meta meta;
                meta.rootType = _rootType;
                meta.rootID = _rootIDBuf;
                meta.types = _fileTypes;
                meta.nEvents = _nEvents;
                meta.version = _format == RootFormat::TTree
                        ? root_io::kTTreeFormatVersion
                        : root_io::kRNTupleFormatVersion;
                root_io::write_meta(*_file, meta);
            }
        } catch(...) {
            release_writers();
            root_io::close_file(_file);
            _file = nullptr;
            _eventIndex = nullptr;
            _writing = false;
            throw;
        }
        release_writers();
        root_io::close_file(_file);
        _file = nullptr;
        _eventIndex = nullptr;
        _writing = false;
    }

    /// Opens `path` and binds the per-type trees or RNTuples for sequential
    /// event reads. The file version selects the layout.
    void open_input(const std::string & path) {
        close_output();
        close_input();
        _path = path;
        _file = root_io::open_read(path.c_str());
        try {
            const auto meta = root_io::read_meta(*_file);
            _rootType = meta.rootType;
            _fileTypes = meta.types;
            _nEvents = meta.nEvents;
            _nextEvent = 0;
            _format = meta.version == root_io::kTTreeFormatVersion
                    ? RootFormat::TTree
                    : RootFormat::RNTuple;
            if(_format == RootFormat::TTree) {
                _eventIndex = root_io::require_tree(*_file, "arenaedm_events");
                _eventIndex->SetBranchAddress("root_id", &_rootIDBuf);
                for(const auto & typeName : _fileTypes) {
                    require_ops(typeName);
                    TypeState & state = _states[typeName];
                    state.reset_read();
                    state.name = typeName;
                    state.tree = root_io::require_tree(*_file, typeName.c_str());
                    // ID and event branches are enough to create objects.
                    // Field columns are bound later from the first live
                    // object of a type that has no default constructor.
                    state.readIDsPtr = &state.readIDsOwned;
                    state.tree->SetBranchAddress("arenaedm_ids", &state.readIDsPtr);
                    state.tree->SetBranchAddress("arenaedm_event", &state.eventNo);
                    state.nextEntry = 0;
                }
            } else {
                _eventReader = ROOT::RNTupleReader::Open("arenaedm_events", _path);
                _rootIDView = _eventReader->GetView<std::uint32_t>("root_id", &_rootIDBuf);
                for(const auto & typeName : _fileTypes) {
                    require_ops(typeName);
                    TypeState & state = _states[typeName];
                    state.reset_read();
                    state.name = typeName;
                    state.reader = ROOT::RNTupleReader::Open(typeName, _path);
                    state.readIDsView = state.reader->GetView<std::vector<std::uint32_t>>(
                            "arenaedm_ids", &state.readIDsOwned);
                    state.readEventView = state.reader->GetView<std::uint32_t>(
                            "arenaedm_event", &state.eventNo);
                    state.nextEntry = 0;
                }
            }
            _reading = true;
        } catch(const ROOT::RException & ex) {
            close_readers();
            root_io::close_file(_file);
            _file = nullptr;
            _eventIndex = nullptr;
            root_detail::raise_root(ex);
        } catch(...) {
            close_readers();
            root_io::close_file(_file);
            _file = nullptr;
            _eventIndex = nullptr;
            throw;
        }
    }

    int n_events() const { return _nEvents; }

    /// Reads the next event into `lmem`. Returns a null Ref after the last event.
    ///
    /// The caller must reset the memory block between events if the previous
    /// graph should be discarded. Object IDs are local to the event being read.
    template<typename Root>
    mem::Ref<Root> read_event(LocalMemory & lmem) {
        if(!_reading || !_file) {
            raise("ROOT codec: input file is not open");
        }
        if(_rootType != Traits<Root>::typeName) {
            raise("ROOT codec: root type %s does not match %s",
                  _rootType.c_str(), Traits<Root>::typeName);
        }
        if(_nextEvent >= _nEvents) return {};

        reset_scratch();

        try {
            if(_format == RootFormat::TTree) {
                if(_eventIndex->GetEntry(_nextEvent) <= 0) {
                    raise("ROOT codec: cannot read event index %d", _nextEvent);
                }
            } else {
                (*_rootIDView)(static_cast<ROOT::NTupleSize_t>(_nextEvent));
            }
        } catch(const ROOT::RException & ex) {
            root_detail::raise_root(ex);
        }

        // Reuse the previous event's capacity. Each record keeps the created
        // pointer and the type tables, so restore does not copy a type name
        // or hash the identity map again.
        _pending.clear();

        // One TTree row or RNTuple entry per type loads every object of that
        // type for this event. Objects are created first so later field
        // restore can resolve refs.
        for(const auto & typeName : _fileTypes) {
            const TypeOps & ops = require_ops(typeName);
            TypeState & state = _states[typeName];
            try {
                if(_format == RootFormat::TTree) {
                    if(!state.tree) continue;
                    if(state.nextEntry >= state.tree->GetEntries()) continue;
                    if(state.tree->GetEntry(state.nextEntry) <= 0) {
                        raise("ROOT codec: cannot read %s entry %lld",
                              typeName.c_str(),
                              static_cast<long long>(state.nextEntry));
                    }
                } else {
                    if(!state.reader) continue;
                    if(state.nextEntry >= static_cast<Long64_t>(state.reader->GetNEntries())) continue;
                    (*state.readEventView)(static_cast<ROOT::NTupleSize_t>(state.nextEntry));
                    (*state.readIDsView)(static_cast<ROOT::NTupleSize_t>(state.nextEntry));
                }
            } catch(const ROOT::RException & ex) {
                root_detail::raise_root(ex);
            }
            if(static_cast<int>(state.eventNo) != _nextEvent) continue;
            if(_format == RootFormat::TTree && !state.readIDsPtr) {
                raise("ROOT codec: missing id column for %s", typeName.c_str());
            }
            const auto & ids = _format == RootFormat::TTree
                    ? *state.readIDsPtr
                    : state.readIDsOwned;
            ops.reserve_read(*this, ids.size());
            _pending.reserve(_pending.size() + ids.size());
            for(std::size_t i = 0; i < ids.size(); ++i) {
                const ObjectID id = ids[i];
                void * ptr = ops.create(*this, lmem, id);
                _pending.push_back(Pending{&ops, &state, ptr, i});
            }
            ++state.nextEntry;
        }

        for(const auto & item : _pending) {
            TypeState & state = *item.state;
            const TypeOps & ops = *item.ops;
            if(state.fields.empty()) {
                // Bind field columns from the first restored object, then
                // load those columns for the entry already selected above.
                ops.bind_read(*this, state, item.ptr);
                if(_format == RootFormat::TTree) {
                    if(state.tree->GetEntry(state.nextEntry - 1) <= 0) {
                        raise("ROOT codec: cannot reload %s entry %lld",
                              state.name.c_str(),
                              static_cast<long long>(state.nextEntry - 1));
                    }
                }
            }
            if(_format == RootFormat::RNTuple && !state.fieldsLoaded) {
                try {
                    for(auto & field : state.fields) {
                        if(field) {
                            field->load_read(
                                    static_cast<std::uint64_t>(state.nextEntry - 1));
                        }
                    }
                } catch(const ROOT::RException & ex) {
                    root_detail::raise_root(ex);
                }
                state.fieldsLoaded = true;
            }
            ops.read_row(*this, item.ptr, item.index, state, lmem);
        }
        for(auto & entry : _states) entry.second.fieldsLoaded = false;

        auto result = find_root<Root>(_rootIDBuf);
        ++_nextEvent;
        // Pools keep the objects alive. Drop the codec's extra Refs so a later
        // LocalMemory reset cannot leave dangling identities in this codec.
        clear_root_maps();
        return result;
    }

    void close_input() {
        if(!_reading && !_file) return;
        if(_reading) {
            close_readers();
            root_io::close_file(_file);
            _file = nullptr;
            _eventIndex = nullptr;
            _reading = false;
        }
    }

    /// Owns a scratch MemoryBlock for per-event identity tables.
    ///
    /// `scratchBytes` must cover one event's identity maps and restore list.
    /// The default is 1 MiB. ROOT column buffers do not use this block.
    explicit RootCodec(std::size_t scratchBytes = 1 << 20);
    RootCodec(const RootCodec &) = delete;
    RootCodec & operator=(const RootCodec &) = delete;
    ~RootCodec() {
        try {
            close_output();
        } catch(...) {
        }
        close_input();
        clear_root_maps();
    }

    std::size_t scratch_capacity() const { return _scratch.capacity(); }

private:
    /// Per-type TTree or RNTuple, ID column, and field columns.
    struct TypeState {
        std::string name;
        TTree * tree = nullptr;
        std::unique_ptr<ROOT::RNTupleWriter> writer;
        std::unique_ptr<ROOT::RNTupleReader> reader;
        std::vector<std::uint32_t> writeIDs;
        std::shared_ptr<std::vector<std::uint32_t>> writeIDsField;
        std::shared_ptr<std::uint32_t> writeEventField;
        std::vector<std::uint32_t> readIDsOwned;
        std::vector<std::uint32_t> * readIDsPtr = nullptr;
        std::optional<ROOT::RNTupleView<std::vector<std::uint32_t>>> readIDsView;
        std::optional<ROOT::RNTupleView<std::uint32_t>> readEventView;
        std::uint32_t eventNo = 0;
        Long64_t nextEntry = 0;
        bool fieldsLoaded = false;
        // Slot `i` is the X-macro field index. TFile still stores the readable
        // field name on the branch or RNTuple column.
        std::vector<std::unique_ptr<root_detail::FieldIO>> fields;

        void reset_write() {
            // Views and field buffers borrow the reader or writer, so they
            // must be destroyed first.
            fields.clear();
            readIDsView.reset();
            readEventView.reset();
            writeIDsField.reset();
            writeEventField.reset();
            writer.reset();
            reader.reset();
            tree = nullptr;
            writeIDs.clear();
            readIDsOwned.clear();
            readIDsPtr = nullptr;
            eventNo = 0;
            nextEntry = 0;
            fieldsLoaded = false;
        }

        void reset_read() {
            reset_write();
        }

        void clear_columns() {
            writeIDs.clear();
            for(auto & field : fields) {
                if(field) field->clear_write();
            }
        }

        root_detail::FieldIO & field(int index) {
            if(index < 0 || static_cast<std::size_t>(index) >= fields.size()
                    || !fields[static_cast<std::size_t>(index)]) {
                raise("ROOT codec: missing field buffer %d", index);
            }
            return *fields[static_cast<std::size_t>(index)];
        }
    };

    struct TypeOps {
        std::string name;
        void (*collect)(RootCodec &, const void *);
        void * (*create)(RootCodec &, LocalMemory &, ObjectID);
        void (*reserve_read)(RootCodec &, std::size_t);
        void (*write_row)(RootCodec &, const void *, TypeState &);
        void (*bind_read)(RootCodec &, TypeState &, void *);
        void (*read_row)(RootCodec &, void *, std::size_t, TypeState &, LocalMemory &);
    };

    /// One created object waiting for field restore. Type tables stay valid
    /// for the rest of read_event() because bind() is not called there.
    struct Pending {
        const TypeOps * ops;
        TypeState * state;
        void * ptr;
        std::size_t index;
    };

    template<typename T>
    using ScratchAlloc = mem::Allocator<T, mem::MemoryBlock>;

    /// Per-event identity table indexed by object ID.
    ///
    /// The writer assigns IDs from 1 for each type in one event, so slot `id`
    /// holds that object's Ref. Slot 0 stays empty for a null ID.
    template<typename T>
    class ReadRefTable {
    public:
        using Ref = mem::Ref<T>;

        struct iterator {
            Ref * value = nullptr;
            Ref & operator*() const { return *value; }
            Ref * operator->() const { return value; }
            bool operator==(const iterator & other) const { return value == other.value; }
            bool operator!=(const iterator & other) const { return value != other.value; }
        };

        explicit ReadRefTable(ScratchAlloc<Ref> alloc)
            : _refs(alloc)
            {}

        void reserve(std::size_t n) {
            // IDs run from 1 to n. Resize once so later inserts do not grow
            // the scratch-backed vector and abandon the old buffer.
            _refs.resize(n + 1);
        }

        Ref & operator[](ObjectID id) {
            if(id == kNullID) {
                raise("ROOT codec: cannot store a null object identity");
            }
            if(id >= _refs.size()) {
                raise("ROOT codec: identity %u is outside the dense range 1..%zu",
                      id, _refs.empty() ? 0 : _refs.size() - 1);
            }
            return _refs[id];
        }

        iterator find(ObjectID id) {
            if(id == kNullID || id >= _refs.size() || !_refs[id]) return {};
            return iterator{&_refs[id]};
        }

        iterator end() const { return {}; }

    private:
        std::vector<Ref, ScratchAlloc<Ref>> _refs;
    };

    template<typename T>
    using ReadRefMap = ReadRefTable<T>;

    using WriteIDMap = std::unordered_map<
            const void *, ObjectID, std::hash<const void *>, std::equal_to<const void *>,
            ScratchAlloc<std::pair<const void * const, ObjectID>>>;
    using WritePtrVec = std::vector<const void *, ScratchAlloc<const void *>>;
    using PendingVec = std::vector<Pending, ScratchAlloc<Pending>>;

    std::unordered_map<std::string, TypeOps> _ops;
    std::unordered_map<std::string, TypeState> _states;
    mem::MemoryBlock _scratch;
    std::unordered_map<std::string, WriteIDMap> _writeIDs;
    std::unordered_map<std::string, WritePtrVec> _writeObjects;
    std::vector<std::string> _writeOrder;
    PendingVec _pending;
    // Identity-map slots indexed by PoolTraits<T>::id. Those IDs are stable
    // for a merged schema and dense in [0, _M_arenaedm_max_pools).
    std::vector<void *> _roots;
    std::vector<void (*)(void *)> _rootDeleters;
    std::vector<void *> _rootMaps;
    TFile * _file = nullptr;
    TTree * _eventIndex = nullptr;
    std::unique_ptr<ROOT::RNTupleWriter> _eventWriter;
    std::unique_ptr<ROOT::RNTupleReader> _eventReader;
    std::shared_ptr<std::uint32_t> _rootIDField;
    std::optional<ROOT::RNTupleView<std::uint32_t>> _rootIDView;
    std::uint32_t _rootIDBuf = 0;
    int _nEvents = 0;
    int _nextEvent = 0;
    bool _writing = false;
    bool _reading = false;
    RootFormat _format = RootFormat::RNTuple;
    std::string _path;
    std::string _rootType;
    std::vector<std::string> _fileTypes;

    const TypeOps & require_ops(const std::string & name) const {
        auto it = _ops.find(name);
        if(it == _ops.end()) {
            raise("ROOT codec: type %s is not bound", name.c_str());
        }
        return it->second;
    }

    void release_writers() {
        for(auto & entry : _states) {
            entry.second.fields.clear();
            entry.second.writeIDsField.reset();
            entry.second.writeEventField.reset();
            entry.second.writer.reset();
            entry.second.tree = nullptr;
        }
        _rootIDField.reset();
        _eventWriter.reset();
        _eventIndex = nullptr;
    }

    void close_readers() {
        for(auto & entry : _states) {
            entry.second.fields.clear();
            entry.second.readIDsView.reset();
            entry.second.readEventView.reset();
            entry.second.reader.reset();
            entry.second.tree = nullptr;
            entry.second.readIDsPtr = nullptr;
        }
        _rootIDView.reset();
        _eventReader.reset();
        _eventIndex = nullptr;
    }

    WriteIDMap & write_ids(const char * typeName) {
        auto it = _writeIDs.find(typeName);
        if(it == _writeIDs.end()) {
            it = _writeIDs.emplace(
                    typeName, WriteIDMap(_scratch.of<std::pair<const void * const, ObjectID>>())
                    ).first;
            // A first reserve avoids most rehashes while the graph is walked.
            it->second.reserve(256);
        }
        return it->second;
    }

    WritePtrVec & write_objects(const char * typeName) {
        auto it = _writeObjects.find(typeName);
        if(it == _writeObjects.end()) {
            it = _writeObjects.emplace(
                    typeName, WritePtrVec(_scratch.of<const void *>())
                    ).first;
            it->second.reserve(256);
        }
        return it->second;
    }

    template<typename T>
    ObjectID id_of(const T & obj) const {
        auto ids = _writeIDs.find(Traits<T>::typeName);
        if(ids == _writeIDs.end()) {
            raise("ROOT codec: object has no identity");
        }
        auto it = ids->second.find(&obj);
        if(it == ids->second.end()) {
            raise("ROOT codec: object has no identity");
        }
        return it->second;
    }

    template<typename T>
    ObjectID assign_id(const T & obj) {
        const char * typeName = Traits<T>::typeName;
        auto & ids = write_ids(typeName);
        auto it = ids.find(&obj);
        if(it != ids.end()) return it->second;
        auto & objects = write_objects(typeName);
        const ObjectID id = static_cast<ObjectID>(objects.size() + 1);
        ids.emplace(&obj, id);
        objects.push_back(&obj);
        if(std::find(_writeOrder.begin(), _writeOrder.end(), typeName) == _writeOrder.end()) {
            _writeOrder.push_back(typeName);
        }
        return id;
    }

    /// Creates the per-type TTree on first use and keeps it for later events.
    void ensure_write_tree(TypeState & state) {
        if(state.tree) return;
        // One row per event. arenaedm_ids restores identity; field branches
        // are columns with one value per object of this type.
        state.tree = new TTree(state.name.c_str(), state.name.c_str());
        state.tree->Branch("arenaedm_ids", &state.writeIDs);
        state.tree->Branch("arenaedm_event", &state.eventNo);
    }

    /// Creates the per-type RNTuple on first use and keeps it for later events.
    void ensure_writer(TypeState & state) {
        auto model = ROOT::RNTupleModel::Create();
        // One entry per event. arenaedm_ids restores identity; field columns
        // hold one value per object of this type.
        state.writeIDsField = model->MakeField<std::vector<std::uint32_t>>("arenaedm_ids");
        state.writeEventField = model->MakeField<std::uint32_t>("arenaedm_event");
        for(auto & field : state.fields) {
            if(field) field->attach_write(*model);
        }
        state.writer = ROOT::RNTupleWriter::Append(
                std::move(model), state.name, *_file);
    }

    /// Walks refs and collections so every reachable compound gets an ID.
    template<typename T>
    void collect_one(const T & obj) {
        if(_ops.find(Traits<T>::typeName) == _ops.end()) {
            bind<T>();
        }
        const char * typeName = Traits<T>::typeName;
        if(write_ids(typeName).count(&obj)) return;
        assign_id(obj);
        CollectVisitor visitor{*this};
        Traits<T>::for_each_attr(visitor, const_cast<T &>(obj));
    }

    template<typename T>
    void collect_attr(T & attr) {
        using U = detail::bare<T>;
        if constexpr(detail::has_traits<U>::value) {
            collect_one(attr);
        } else if constexpr(detail::is_ref<U>::value) {
            if(attr) collect_one(*attr);
        } else if constexpr(detail::is_map_like<U>::value) {
            for(auto & entry : attr) collect_attr(entry.second);
        } else if constexpr(detail::is_vector_like<U>::value) {
            for(auto & item : attr) collect_attr(item);
        } else if constexpr(std::is_array<U>::value) {
            for(std::size_t i = 0; i < std::extent<U>::value; ++i) collect_attr(attr[i]);
        } else if constexpr(detail::is_variant<U>::value) {
            std::visit([this](auto & alt) {
                using A = detail::bare<decltype(alt)>;
                if constexpr(!std::is_same<A, std::monostate>::value) {
                    this->collect_attr(alt);
                }
            }, attr);
        }
    }

    template<typename T>
    void write_row(const T & obj, TypeState & state) {
        WriteVisitor visitor{*this, state};
        Traits<T>::for_each_attr(visitor, const_cast<T &>(obj));
    }

    template<typename T>
    void bind_read_row(T & obj, TypeState & state) {
        BindVisitor visitor{*this, state};
        Traits<T>::for_each_attr(visitor, obj);
    }

    template<typename T>
    void read_row(T & obj, std::size_t index, TypeState & state, LocalMemory & lmem) {
        ReadVisitor visitor{*this, state, index};
        Traits<T>::for_each_attr(visitor, obj);
        (void) lmem;
    }

    template<typename T>
    static std::size_t root_slot() {
        const int id = mem::PoolTraits<T>::id;
        if(id < 0 || id >= _M_arenaedm_max_pools) {
            raise("ROOT codec: pool id %d of type %s is outside [0, %d)",
                  id, Traits<T>::typeName, _M_arenaedm_max_pools);
        }
        return static_cast<std::size_t>(id);
    }

    template<typename Root>
    mem::Ref<Root> find_root(ObjectID id) {
        const std::size_t slot = root_slot<Root>();
        auto * typed = slot < _roots.size()
                ? static_cast<ReadRefMap<Root> *>(_roots[slot])
                : nullptr;
        if(!typed) {
            raise("ROOT codec: root holder missing");
        }
        auto it = typed->find(id);
        if(it == typed->end()) {
            raise("ROOT codec: missing root identity %u", id);
        }
        return *it;
    }

    void clear_root_maps() {
        for(std::size_t i = 0; i < _rootMaps.size(); ++i) {
            _rootDeleters[i](_rootMaps[i]);
        }
        _rootMaps.clear();
        _rootDeleters.clear();
        std::fill(_roots.begin(), _roots.end(), nullptr);
    }

    /// Drops per-event scratch containers, then rewinds the codec block.
    ///
    /// ROOT column buffers are left alone. They keep heap storage and stay
    /// bound to the open trees or RNTuples.
    void reset_scratch() {
        clear_root_maps();
        _writeIDs.clear();
        _writeObjects.clear();
        // The pending vector still owns storage in the scratch block, so it
        // must be replaced before the block cursor is rewound.
        _pending = PendingVec(_scratch.of<Pending>());
        _scratch.reset();
    }

    template<typename T>
    ReadRefMap<T> & typed_read_refs() {
        const std::size_t slot = root_slot<T>();
        if(void * existing = _roots[slot]) {
            return *static_cast<ReadRefMap<T> *>(existing);
        }
        // The map object itself lives in the codec scratch. Nodes already
        // allocate from the same block. The object is reconstructed after
        // each scratch rewind.
        void * storage = _scratch.template acquire<ReadRefMap<T>>(1);
        auto * map = new (storage) ReadRefMap<T>(_scratch.of<mem::Ref<T>>());
        _roots[slot] = map;
        _rootMaps.push_back(map);
        _rootDeleters.push_back([](void * ptr) {
            static_cast<ReadRefMap<T> *>(ptr)->~ReadRefMap<T>();
        });
        return *map;
    }

    struct CollectVisitor {
        RootCodec & codec;
        template<typename T>
        void operator()(int, const char *, T & attr) { codec.collect_attr(attr); }
    };

    struct WriteVisitor {
        RootCodec & codec;
        TypeState & state;
        template<typename T>
        void operator()(int index, const char * name, T & attr) {
            codec.capture_attr(index, name, attr, state);
        }
    };

    struct BindVisitor {
        RootCodec & codec;
        TypeState & state;
        template<typename T>
        void operator()(int index, const char * name, T & attr) {
            codec.ensure_field(index, name, attr, state, true);
        }
    };

    struct ReadVisitor {
        RootCodec & codec;
        TypeState & state;
        std::size_t index;
        template<typename T>
        void operator()(int fieldIndex, const char *, T & attr) {
            // Restore by X-macro index. The readable name is used only when
            // the field columns are first bound.
            state.field(fieldIndex).restore_at(index, &attr, codec);
        }
    };

    template<typename T>
    void capture_attr(int index, const char * name, T & attr, TypeState & state) {
        root_detail::FieldIO & field = ensure_field(index, name, attr, state, false);
        field.capture(&attr, *this);
    }

    template<typename T>
    root_detail::FieldIO & ensure_field(int index, const char * name, T &,
                                       TypeState & state, bool reading) {
        if(index < 0) {
            raise("ROOT codec: field index %d is negative", index);
        }
        const auto slot = static_cast<std::size_t>(index);
        if(slot >= state.fields.size()) state.fields.resize(slot + 1);
        if(!state.fields[slot]) {
            if(!reading && _format == RootFormat::RNTuple && state.writer) {
                raise("ROOT codec: field %s appeared after the RNTuple schema was frozen",
                      name);
            }
            auto field = make_field<detail::bare<T>>(name);
            root_detail::FieldIO & ref = *field;
            state.fields[slot] = std::move(field);
            if(reading) {
                if(_format == RootFormat::TTree) ref.bind_read_tree(*state.tree);
                else ref.bind_read(*state.reader);
            } else if(_format == RootFormat::TTree) {
                ref.bind_write_tree(*state.tree);
            }
            return ref;
        }
        return *state.fields[slot];
    }

public:
    template<typename T>
    static std::unique_ptr<root_detail::FieldIO> make_field(const char * name);

    template<typename T>
    ObjectID ref_id(const mem::Ref<T> & ref) const {
        return ref ? id_of(*ref) : kNullID;
    }

    template<typename T>
    mem::Ref<T> lookup_ref(ObjectID id) {
        if(id == kNullID) return {};
        auto & refs = typed_read_refs<T>();
        auto it = refs.find(id);
        if(it == refs.end()) {
            raise("ROOT codec: unknown %s identity %u", Traits<T>::typeName, id);
        }
        return *it;
    }
};

// --- field columns -------------------------------------------------------

namespace root_detail {

/// Arithmetic scalar stored as one value per object.
template<typename T>
struct ArithField : FieldIO {
    std::string name;
    std::vector<T> writeValues;
    std::shared_ptr<std::vector<T>> writeField;
    std::vector<T> readValues;
    std::vector<T> * readPtr = nullptr;
    std::optional<ROOT::RNTupleView<std::vector<T>>> readView;
    explicit ArithField(const char * name_) : name(name_) {}
    void bind_write_tree(TTree & tree) override { tree.Branch(name.c_str(), &writeValues); }
    void bind_read_tree(TTree & tree) override {
        readPtr = &readValues;
        tree.SetBranchAddress(name.c_str(), &readPtr);
    }
    void attach_write(ROOT::RNTupleModel & model) override {
        writeField = model.MakeField<std::vector<T>>(name);
    }
    void publish_write() override { *writeField = writeValues; }
    void bind_read(ROOT::RNTupleReader & reader) override {
        readView = reader.GetView<std::vector<T>>(name, &readValues);
    }
    void load_read(std::uint64_t entry) override {
        (*readView)(static_cast<ROOT::NTupleSize_t>(entry));
    }
    void clear_write() override { writeValues.clear(); }
    void capture(const void * attr, RootCodec &) override {
        writeValues.push_back(*static_cast<const T *>(attr));
    }
    void append_default() override { writeValues.push_back(T{}); }
    void restore_at(std::size_t index, void * attr, RootCodec &) override {
        const auto & values = readPtr ? *readPtr : readValues;
        if(index >= values.size()) {
            raise("ROOT codec: missing arithmetic column value %s", name.c_str());
        }
        *static_cast<T *>(attr) = values[index];
    }
};

/// Trivially copyable non-arithmetic value packed as bytes, one record per object.
///
/// Extern types such as DetKey have no ROOT dictionary, so the codec writes
/// their object representation instead of asking ROOT to split the struct.
template<typename T>
struct BytesField : FieldIO {
    std::string name;
    std::vector<unsigned char> writeBytes;
    std::shared_ptr<std::vector<unsigned char>> writeField;
    std::vector<unsigned char> readBytes;
    std::vector<unsigned char> * readPtr = nullptr;
    std::optional<ROOT::RNTupleView<std::vector<unsigned char>>> readView;
    explicit BytesField(const char * name_) : name(name_) {}
    void bind_write_tree(TTree & tree) override { tree.Branch(name.c_str(), &writeBytes); }
    void bind_read_tree(TTree & tree) override {
        readPtr = &readBytes;
        tree.SetBranchAddress(name.c_str(), &readPtr);
    }
    void attach_write(ROOT::RNTupleModel & model) override {
        writeField = model.MakeField<std::vector<unsigned char>>(name);
    }
    void publish_write() override { *writeField = writeBytes; }
    void bind_read(ROOT::RNTupleReader & reader) override {
        readView = reader.GetView<std::vector<unsigned char>>(name, &readBytes);
    }
    void load_read(std::uint64_t entry) override {
        (*readView)(static_cast<ROOT::NTupleSize_t>(entry));
    }
    void clear_write() override { writeBytes.clear(); }
    void capture(const void * attr, RootCodec &) override {
        const auto * bytes = static_cast<const unsigned char *>(attr);
        writeBytes.insert(writeBytes.end(), bytes, bytes + sizeof(T));
    }
    void append_default() override {
        writeBytes.insert(writeBytes.end(), sizeof(T), 0);
    }
    void restore_at(std::size_t index, void * attr, RootCodec &) override {
        const auto & bytes = readPtr ? *readPtr : readBytes;
        if((index + 1) * sizeof(T) > bytes.size()) {
            raise("ROOT codec: missing byte column value %s", name.c_str());
        }
        std::memcpy(attr, bytes.data() + index * sizeof(T), sizeof(T));
    }
};

/// Fixed C array packed as N values per object.
template<typename T, std::size_t N>
struct ArrayField : FieldIO {
    std::string name;
    std::vector<T> writeValues;
    std::shared_ptr<std::vector<T>> writeField;
    std::vector<T> readValues;
    std::vector<T> * readPtr = nullptr;
    std::optional<ROOT::RNTupleView<std::vector<T>>> readView;
    explicit ArrayField(const char * name_) : name(name_) {}
    void bind_write_tree(TTree & tree) override { tree.Branch(name.c_str(), &writeValues); }
    void bind_read_tree(TTree & tree) override {
        readPtr = &readValues;
        tree.SetBranchAddress(name.c_str(), &readPtr);
    }
    void attach_write(ROOT::RNTupleModel & model) override {
        writeField = model.MakeField<std::vector<T>>(name);
    }
    void publish_write() override { *writeField = writeValues; }
    void bind_read(ROOT::RNTupleReader & reader) override {
        readView = reader.GetView<std::vector<T>>(name, &readValues);
    }
    void load_read(std::uint64_t entry) override {
        (*readView)(static_cast<ROOT::NTupleSize_t>(entry));
    }
    void clear_write() override { writeValues.clear(); }
    void capture(const void * attr, RootCodec &) override {
        const auto * values = static_cast<const T *>(attr);
        writeValues.insert(writeValues.end(), values, values + N);
    }
    void append_default() override {
        writeValues.insert(writeValues.end(), N, T{});
    }
    void restore_at(std::size_t index, void * attr, RootCodec &) override {
        const auto & values = readPtr ? *readPtr : readValues;
        if((index + 1) * N > values.size()) {
            raise("ROOT codec: missing array column value %s", name.c_str());
        }
        std::memcpy(attr, values.data() + index * N, N * sizeof(T));
    }
};

/// Nullable or shared reference stored as the target object ID.
template<typename T>
struct RefField : FieldIO {
    std::string name;
    std::vector<std::uint32_t> writeIDs;
    std::shared_ptr<std::vector<std::uint32_t>> writeField;
    std::vector<std::uint32_t> readIDs;
    std::vector<std::uint32_t> * readPtr = nullptr;
    std::optional<ROOT::RNTupleView<std::vector<std::uint32_t>>> readView;
    explicit RefField(const char * name_) : name(name_) {}
    void bind_write_tree(TTree & tree) override { tree.Branch(name.c_str(), &writeIDs); }
    void bind_read_tree(TTree & tree) override {
        readPtr = &readIDs;
        tree.SetBranchAddress(name.c_str(), &readPtr);
    }
    void attach_write(ROOT::RNTupleModel & model) override {
        writeField = model.MakeField<std::vector<std::uint32_t>>(name);
    }
    void publish_write() override { *writeField = writeIDs; }
    void bind_read(ROOT::RNTupleReader & reader) override {
        readView = reader.GetView<std::vector<std::uint32_t>>(name, &readIDs);
    }
    void load_read(std::uint64_t entry) override {
        (*readView)(static_cast<ROOT::NTupleSize_t>(entry));
    }
    void clear_write() override { writeIDs.clear(); }
    void capture(const void * attr, RootCodec & codec) override {
        writeIDs.push_back(codec.ref_id(*static_cast<const mem::Ref<T> *>(attr)));
    }
    void append_default() override { writeIDs.push_back(0); }
    void restore_at(std::size_t index, void * attr, RootCodec & codec) override {
        const auto & ids = readPtr ? *readPtr : readIDs;
        if(index >= ids.size()) {
            raise("ROOT codec: missing ref column value %s", name.c_str());
        }
        *static_cast<mem::Ref<T> *>(attr) = codec.lookup_ref<T>(ids[index]);
    }
};

/// Linear collection of trivial values. Each object contributes a size and a
/// flat run of values, so the event entry stays columnar.
template<typename Vec>
struct VectorField : FieldIO {
    using Value = typename Vec::value_type;
    std::string sizesName;
    std::string valuesName;
    std::vector<std::uint32_t> writeSizes;
    std::vector<Value> writeValues;
    std::shared_ptr<std::vector<std::uint32_t>> writeSizesField;
    std::shared_ptr<std::vector<Value>> writeValuesField;
    std::vector<std::uint32_t> readSizes;
    std::vector<Value> readValues;
    std::vector<std::uint32_t> * readSizesPtr = nullptr;
    std::vector<Value> * readValuesPtr = nullptr;
    std::optional<ROOT::RNTupleView<std::vector<std::uint32_t>>> readSizesView;
    std::optional<ROOT::RNTupleView<std::vector<Value>>> readValuesView;
    explicit VectorField(const char * name)
        : sizesName(std::string(name) + "__n")
        , valuesName(name)
        {}
    void bind_write_tree(TTree & tree) override {
        tree.Branch(sizesName.c_str(), &writeSizes);
        tree.Branch(valuesName.c_str(), &writeValues);
    }
    void bind_read_tree(TTree & tree) override {
        readSizesPtr = &readSizes;
        readValuesPtr = &readValues;
        tree.SetBranchAddress(sizesName.c_str(), &readSizesPtr);
        tree.SetBranchAddress(valuesName.c_str(), &readValuesPtr);
    }
    void attach_write(ROOT::RNTupleModel & model) override {
        writeSizesField = model.MakeField<std::vector<std::uint32_t>>(sizesName);
        writeValuesField = model.MakeField<std::vector<Value>>(valuesName);
    }
    void publish_write() override {
        *writeSizesField = writeSizes;
        *writeValuesField = writeValues;
    }
    void bind_read(ROOT::RNTupleReader & reader) override {
        readSizesView = reader.GetView<std::vector<std::uint32_t>>(sizesName, &readSizes);
        readValuesView = reader.GetView<std::vector<Value>>(valuesName, &readValues);
    }
    void load_read(std::uint64_t entry) override {
        (*readSizesView)(static_cast<ROOT::NTupleSize_t>(entry));
        (*readValuesView)(static_cast<ROOT::NTupleSize_t>(entry));
    }
    void clear_write() override {
        writeSizes.clear();
        writeValues.clear();
    }
    void capture(const void * attr, RootCodec &) override {
        const auto & src = *static_cast<const Vec *>(attr);
        writeSizes.push_back(static_cast<std::uint32_t>(src.size()));
        writeValues.insert(writeValues.end(), src.begin(), src.end());
    }
    void append_default() override { writeSizes.push_back(0); }
    void restore_at(std::size_t index, void * attr, RootCodec &) override {
        auto & dest = *static_cast<Vec *>(attr);
        dest.clear();
        const auto & sizes = readSizesPtr ? *readSizesPtr : readSizes;
        const auto & values = readValuesPtr ? *readValuesPtr : readValues;
        if(index >= sizes.size()) {
            raise("ROOT codec: missing vector column size %s", valuesName.c_str());
        }
        const std::size_t begin = offset(index);
        const std::size_t n = sizes[index];
        if(begin + n > values.size()) {
            raise("ROOT codec: missing vector column values %s", valuesName.c_str());
        }
        dest.reserve(n);
        for(std::size_t i = 0; i < n; ++i) dest.push_back(values[begin + i]);
    }
    std::size_t offset(std::size_t index) const {
        const auto & sizes = readSizesPtr ? *readSizesPtr : readSizes;
        std::size_t begin = 0;
        for(std::size_t i = 0; i < index; ++i) begin += sizes[i];
        return begin;
    }
};

/// Map or multimap stored as per-object sizes plus flat key and value columns.
///
/// A mapped Ref becomes an ID. A trivial mapped value is stored directly.
/// Non-arithmetic keys are packed into a byte column.
template<typename Map>
struct MapField : FieldIO {
    using Key = typename Map::key_type;
    using Mapped = typename Map::mapped_type;
    static constexpr bool keyArith = std::is_arithmetic<Key>::value;
    static constexpr bool mappedRef = detail::is_ref<Mapped>::value;
    static constexpr bool mappedArith = std::is_arithmetic<Mapped>::value;

    std::string sizesName;
    std::string keysName;
    std::string valuesName;
    std::vector<std::uint32_t> writeSizes;
    std::vector<Key> writeKeys;
    std::vector<unsigned char> writePackedKeys;
    std::vector<std::uint32_t> writeIDs;
    std::vector<Mapped> writeMapped;
    std::vector<unsigned char> writePackedMapped;

    std::shared_ptr<std::vector<std::uint32_t>> writeSizesField;
    std::shared_ptr<std::vector<Key>> writeKeysField;
    std::shared_ptr<std::vector<unsigned char>> writePackedKeysField;
    std::shared_ptr<std::vector<std::uint32_t>> writeIDsField;
    std::shared_ptr<std::vector<Mapped>> writeMappedField;
    std::shared_ptr<std::vector<unsigned char>> writePackedMappedField;

    std::vector<std::uint32_t> readSizes;
    std::vector<Key> readKeys;
    std::vector<unsigned char> readPackedKeys;
    std::vector<std::uint32_t> readIDs;
    std::vector<Mapped> readMapped;
    std::vector<unsigned char> readPackedMapped;

    std::vector<std::uint32_t> * readSizesPtr = nullptr;
    std::vector<Key> * readKeysPtr = nullptr;
    std::vector<unsigned char> * readPackedKeysPtr = nullptr;
    std::vector<std::uint32_t> * readIDsPtr = nullptr;
    std::vector<Mapped> * readMappedPtr = nullptr;
    std::vector<unsigned char> * readPackedMappedPtr = nullptr;

    std::optional<ROOT::RNTupleView<std::vector<std::uint32_t>>> readSizesView;
    std::optional<ROOT::RNTupleView<std::vector<Key>>> readKeysView;
    std::optional<ROOT::RNTupleView<std::vector<unsigned char>>> readPackedKeysView;
    std::optional<ROOT::RNTupleView<std::vector<std::uint32_t>>> readIDsView;
    std::optional<ROOT::RNTupleView<std::vector<Mapped>>> readMappedView;
    std::optional<ROOT::RNTupleView<std::vector<unsigned char>>> readPackedMappedView;

    explicit MapField(const char * name)
        : sizesName(std::string(name) + "__n")
        , keysName(std::string(name) + "__keys")
        , valuesName(std::string(name) + (mappedRef ? "__ids" : "__values"))
        {}

    void bind_write_tree(TTree & tree) override {
        tree.Branch(sizesName.c_str(), &writeSizes);
        if constexpr(keyArith) tree.Branch(keysName.c_str(), &writeKeys);
        else tree.Branch(keysName.c_str(), &writePackedKeys);
        if constexpr(mappedRef) tree.Branch(valuesName.c_str(), &writeIDs);
        else if constexpr(mappedArith) tree.Branch(valuesName.c_str(), &writeMapped);
        else tree.Branch(valuesName.c_str(), &writePackedMapped);
    }

    void bind_read_tree(TTree & tree) override {
        readSizesPtr = &readSizes;
        tree.SetBranchAddress(sizesName.c_str(), &readSizesPtr);
        if constexpr(keyArith) {
            readKeysPtr = &readKeys;
            tree.SetBranchAddress(keysName.c_str(), &readKeysPtr);
        } else {
            readPackedKeysPtr = &readPackedKeys;
            tree.SetBranchAddress(keysName.c_str(), &readPackedKeysPtr);
        }
        if constexpr(mappedRef) {
            readIDsPtr = &readIDs;
            tree.SetBranchAddress(valuesName.c_str(), &readIDsPtr);
        } else if constexpr(mappedArith) {
            readMappedPtr = &readMapped;
            tree.SetBranchAddress(valuesName.c_str(), &readMappedPtr);
        } else {
            readPackedMappedPtr = &readPackedMapped;
            tree.SetBranchAddress(valuesName.c_str(), &readPackedMappedPtr);
        }
    }

    void attach_write(ROOT::RNTupleModel & model) override {
        writeSizesField = model.MakeField<std::vector<std::uint32_t>>(sizesName);
        if constexpr(keyArith) writeKeysField = model.MakeField<std::vector<Key>>(keysName);
        else writePackedKeysField = model.MakeField<std::vector<unsigned char>>(keysName);
        if constexpr(mappedRef) writeIDsField = model.MakeField<std::vector<std::uint32_t>>(valuesName);
        else if constexpr(mappedArith) writeMappedField = model.MakeField<std::vector<Mapped>>(valuesName);
        else writePackedMappedField = model.MakeField<std::vector<unsigned char>>(valuesName);
    }

    void publish_write() override {
        *writeSizesField = writeSizes;
        if constexpr(keyArith) *writeKeysField = writeKeys;
        else *writePackedKeysField = writePackedKeys;
        if constexpr(mappedRef) *writeIDsField = writeIDs;
        else if constexpr(mappedArith) *writeMappedField = writeMapped;
        else *writePackedMappedField = writePackedMapped;
    }

    void bind_read(ROOT::RNTupleReader & reader) override {
        readSizesView = reader.GetView<std::vector<std::uint32_t>>(sizesName, &readSizes);
        if constexpr(keyArith) readKeysView = reader.GetView<std::vector<Key>>(keysName, &readKeys);
        else readPackedKeysView = reader.GetView<std::vector<unsigned char>>(keysName, &readPackedKeys);
        if constexpr(mappedRef) readIDsView = reader.GetView<std::vector<std::uint32_t>>(valuesName, &readIDs);
        else if constexpr(mappedArith) readMappedView = reader.GetView<std::vector<Mapped>>(valuesName, &readMapped);
        else readPackedMappedView = reader.GetView<std::vector<unsigned char>>(valuesName, &readPackedMapped);
    }

    void load_read(std::uint64_t entry) override {
        const auto index = static_cast<ROOT::NTupleSize_t>(entry);
        (*readSizesView)(index);
        if constexpr(keyArith) (*readKeysView)(index);
        else (*readPackedKeysView)(index);
        if constexpr(mappedRef) (*readIDsView)(index);
        else if constexpr(mappedArith) (*readMappedView)(index);
        else (*readPackedMappedView)(index);
    }

    void clear_write() override {
        writeSizes.clear();
        writeKeys.clear();
        writePackedKeys.clear();
        writeIDs.clear();
        writeMapped.clear();
        writePackedMapped.clear();
    }

    void capture(const void * attr, RootCodec & codec) override {
        const auto & src = *static_cast<const Map *>(attr);
        writeSizes.push_back(static_cast<std::uint32_t>(src.size()));
        for(const auto & entry : src) {
            if constexpr(keyArith) {
                writeKeys.push_back(entry.first);
            } else {
                const auto * bytes = reinterpret_cast<const unsigned char *>(&entry.first);
                writePackedKeys.insert(writePackedKeys.end(), bytes, bytes + sizeof(Key));
            }
            if constexpr(mappedRef) {
                writeIDs.push_back(codec.ref_id(entry.second));
            } else if constexpr(mappedArith) {
                writeMapped.push_back(entry.second);
            } else {
                const auto * bytes = reinterpret_cast<const unsigned char *>(&entry.second);
                writePackedMapped.insert(writePackedMapped.end(), bytes, bytes + sizeof(Mapped));
            }
        }
    }

    void append_default() override { writeSizes.push_back(0); }

    void restore_at(std::size_t index, void * attr, RootCodec & codec) override {
        auto & dest = *static_cast<Map *>(attr);
        dest.clear();
        const auto & sizes = readSizesPtr ? *readSizesPtr : readSizes;
        if(index >= sizes.size()) {
            raise("ROOT codec: missing map column size %s", sizesName.c_str());
        }
        const std::size_t begin = offset(index);
        const std::size_t n = sizes[index];
        // Hash maps grow by rehash. Ordered maps have no reserve().
        // MemoryBlock does not reclaim abandoned buckets, so sizing once
        // before insert avoids leftover storage in the event block.
        if constexpr(has_reserve<Map>::value) {
            dest.reserve(n);
        }
        for(std::size_t i = 0; i < n; ++i) {
            Key key{};
            if constexpr(keyArith) {
                const auto & keys = readKeysPtr ? *readKeysPtr : readKeys;
                if(begin + i >= keys.size()) {
                    raise("ROOT codec: missing map key column %s", keysName.c_str());
                }
                key = keys[begin + i];
            } else {
                const auto & packed = readPackedKeysPtr ? *readPackedKeysPtr : readPackedKeys;
                if((begin + i + 1) * sizeof(Key) > packed.size()) {
                    raise("ROOT codec: missing packed map key column %s", keysName.c_str());
                }
                std::memcpy(&key, packed.data() + (begin + i) * sizeof(Key), sizeof(Key));
            }
            Mapped mapped{};
            if constexpr(mappedRef) {
                using Target = typename Mapped::element_type;
                const auto & ids = readIDsPtr ? *readIDsPtr : readIDs;
                if(begin + i >= ids.size()) {
                    raise("ROOT codec: missing map id column %s", valuesName.c_str());
                }
                mapped = codec.lookup_ref<Target>(ids[begin + i]);
            } else if constexpr(mappedArith) {
                const auto & mappedValues = readMappedPtr ? *readMappedPtr : readMapped;
                if(begin + i >= mappedValues.size()) {
                    raise("ROOT codec: missing map value column %s", valuesName.c_str());
                }
                mapped = mappedValues[begin + i];
            } else {
                const auto & packed = readPackedMappedPtr ? *readPackedMappedPtr : readPackedMapped;
                if((begin + i + 1) * sizeof(Mapped) > packed.size()) {
                    raise("ROOT codec: missing packed map value column %s", valuesName.c_str());
                }
                std::memcpy(&mapped, packed.data() + (begin + i) * sizeof(Mapped), sizeof(Mapped));
            }
            dest.emplace(std::move(key), std::move(mapped));
        }
    }

    std::size_t offset(std::size_t index) const {
        const auto & sizes = readSizesPtr ? *readSizesPtr : readSizes;
        std::size_t begin = 0;
        for(std::size_t i = 0; i < index; ++i) begin += sizes[i];
        return begin;
    }
};

/// Union stored as an alternative index column plus payload columns.
/// Index 0 is reserved for std::monostate. Inactive payloads append a default
/// so every column stays aligned with the object index.
template<typename Variant>
struct UnionField : FieldIO {
    std::string name;
    std::string indexName;
    std::vector<std::uint32_t> writeIndex;
    std::shared_ptr<std::vector<std::uint32_t>> writeIndexField;
    std::vector<std::uint32_t> readIndex;
    std::vector<std::uint32_t> * readIndexPtr = nullptr;
    std::optional<ROOT::RNTupleView<std::vector<std::uint32_t>>> readIndexView;
    std::vector<std::unique_ptr<FieldIO>> payloads;

    explicit UnionField(const char * name_)
        : name(name_)
        , indexName(std::string(name_) + "__index")
        {
        make_payloads(std::make_index_sequence<std::variant_size<Variant>::value>{});
    }

    void bind_write_tree(TTree & tree) override {
        tree.Branch(indexName.c_str(), &writeIndex);
        for(auto & payload : payloads) payload->bind_write_tree(tree);
    }
    void bind_read_tree(TTree & tree) override {
        readIndexPtr = &readIndex;
        tree.SetBranchAddress(indexName.c_str(), &readIndexPtr);
        for(auto & payload : payloads) payload->bind_read_tree(tree);
    }
    void attach_write(ROOT::RNTupleModel & model) override {
        writeIndexField = model.MakeField<std::vector<std::uint32_t>>(indexName);
        for(auto & payload : payloads) payload->attach_write(model);
    }
    void publish_write() override {
        *writeIndexField = writeIndex;
        for(auto & payload : payloads) payload->publish_write();
    }
    void bind_read(ROOT::RNTupleReader & reader) override {
        readIndexView = reader.GetView<std::vector<std::uint32_t>>(indexName, &readIndex);
        for(auto & payload : payloads) payload->bind_read(reader);
    }
    void load_read(std::uint64_t entry) override {
        (*readIndexView)(static_cast<ROOT::NTupleSize_t>(entry));
        for(auto & payload : payloads) payload->load_read(entry);
    }
    void clear_write() override {
        writeIndex.clear();
        for(auto & payload : payloads) payload->clear_write();
    }
    void capture(const void * attr, RootCodec & codec) override {
        const auto & src = *static_cast<const Variant *>(attr);
        writeIndex.push_back(static_cast<std::uint32_t>(src.index()));
        capture_alt(src, codec, std::make_index_sequence<std::variant_size<Variant>::value>{});
    }
    void append_default() override {
        writeIndex.push_back(0);
        for(auto & payload : payloads) payload->append_default();
    }
    void restore_at(std::size_t index, void * attr, RootCodec & codec) override {
        auto & dest = *static_cast<Variant *>(attr);
        const auto & indexes = readIndexPtr ? *readIndexPtr : readIndex;
        if(index >= indexes.size()) {
            raise("ROOT codec: missing union index column %s", indexName.c_str());
        }
        const auto alt = indexes[index];
        if(alt == 0) {
            dest = std::monostate{};
            return;
        }
        restore_alt(dest, index, alt, codec, std::make_index_sequence<std::variant_size<Variant>::value>{});
    }

private:
    template<std::size_t... I>
    void make_payloads(std::index_sequence<I...>) {
        (make_payload<I>(), ...);
    }

    template<std::size_t I>
    void make_payload() {
        if constexpr(I == 0) {
            return;
        } else {
            using Alt = std::variant_alternative_t<I, Variant>;
            const std::string altName = name + "__" + std::to_string(I);
            payloads.push_back(RootCodec::make_field<Alt>(altName.c_str()));
        }
    }

    template<std::size_t... I>
    void capture_alt(const Variant & src, RootCodec & codec, std::index_sequence<I...>) {
        ((I == 0
            ? false
            : (I == src.index()
                ? (payloads[I - 1]->capture(&std::get<I>(src), codec), true)
                : (payloads[I - 1]->append_default(), false))), ...);
    }

    template<std::size_t... I>
    void restore_alt(Variant & dest, std::size_t index, std::uint32_t alt,
                     RootCodec & codec, std::index_sequence<I...>) {
        bool matched = false;
        ((I == alt && I != 0
            ? (dest.template emplace<I>(),
               payloads[I - 1]->restore_at(index, &std::get<I>(dest), codec),
               matched = true)
            : false), ...);
        if(!matched) {
            raise("ROOT codec: union index %u is out of range", alt);
        }
    }
};

}  // namespace root_detail

template<typename T>
std::unique_ptr<root_detail::FieldIO> RootCodec::make_field(const char * name) {
    using U = detail::bare<T>;
    if constexpr(detail::is_ref<U>::value) {
        return std::make_unique<root_detail::RefField<typename U::element_type>>(name);
    } else if constexpr(detail::is_map_like<U>::value) {
        return std::make_unique<root_detail::MapField<U>>(name);
    } else if constexpr(detail::is_vector_like<U>::value) {
        if constexpr(!std::is_arithmetic<typename U::value_type>::value) {
            raise("ROOT codec: vector field %s needs arithmetic values", name);
        }
        return std::make_unique<root_detail::VectorField<U>>(name);
    } else if constexpr(std::is_array<U>::value) {
        using Elem = typename std::remove_extent<U>::type;
        if constexpr(!std::is_arithmetic<Elem>::value) {
            raise("ROOT codec: array field %s needs arithmetic elements", name);
        }
        return std::make_unique<root_detail::ArrayField<Elem, std::extent<U>::value>>(name);
    } else if constexpr(detail::is_variant<U>::value) {
        return std::make_unique<root_detail::UnionField<U>>(name);
    } else if constexpr(std::is_arithmetic<U>::value) {
        return std::make_unique<root_detail::ArithField<U>>(name);
    } else if constexpr(std::is_trivially_copyable<U>::value) {
        return std::make_unique<root_detail::BytesField<U>>(name);
    } else if constexpr(detail::has_traits<U>::value) {
        raise("ROOT codec: nested compound field %s must be stored as a ref", name);
    } else {
        raise("ROOT codec: unsupported field %s", name);
    }
}

inline RootCodec::RootCodec(std::size_t scratchBytes)
    : _scratch(scratchBytes)
    , _pending(_scratch.of<Pending>())
    , _roots(static_cast<std::size_t>(_M_arenaedm_max_pools), nullptr)
    {}

}  // namespace edm
}  // namespace arenaedm
