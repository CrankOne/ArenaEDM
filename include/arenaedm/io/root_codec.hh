#pragma once

/// Optional ROOT backend for the collection-plus-ID visitor model.
///
/// The file stores one TTree per compound type. Each row is one event:
/// `arenaedm_ids` holds the object IDs of that type, and every field is a
/// column with one value per object. References are object IDs, not nested
/// ROOT objects, so shared hits and self-references keep identity.
/// Collections store keys and either values or IDs. Unions store the active
/// alternative index and the payload of that alternative.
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

#include <TFile.h>
#include <TTree.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace arenaedm {
namespace edm {

class RootCodec;

namespace root_detail {

/// Type-erased column buffer for one field or union alternative.
///
/// capture() appends one object's value. restore_at() writes column `index`
/// back into one object. append_default() keeps union payload columns aligned
/// when that alternative is inactive.
struct FieldIO {
    virtual ~FieldIO() = default;
    virtual void bind_write(TTree & tree) = 0;
    virtual void bind_read(TTree & tree) = 0;
    virtual void clear_write() = 0;
    virtual void capture(const void * attr, RootCodec & codec) = 0;
    virtual void append_default() = 0;
    virtual void restore_at(std::size_t index, void * attr, RootCodec & codec) = 0;
};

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
        ops.create = [](RootCodec & self, LocalMemory & lmem, ObjectID id) {
            auto obj = lmem.create<T>(lmem);
            self.typed_read_refs<T>()[id] = obj;
            self._readObjects[Traits<T>::typeName][id] = obj.get();
        };
        ops.write_row = [](RootCodec & self, const void * ptr, TTree & tree,
                           TypeState & state) {
            self.write_row(*static_cast<const T *>(ptr), tree, state);
        };
        ops.bind_read = [](RootCodec & self, TTree & tree, TypeState & state,
                           void * ptr) {
            self.bind_read_row(*static_cast<T *>(ptr), tree, state);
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

    /// Opens `path` for a sequence of events. Trees stay in the file until
    /// close_output() so later events can append rows.
    void open_output(const std::string & path) {
        close_output();
        close_input();
        _file = root_io::open_create(path.c_str());
        _file->cd();
        _eventIndex = new TTree("arenaedm_events", "arenaedm_events");
        _eventIndex->Branch("root_id", &_rootIDBuf);
        _nEvents = 0;
        _writing = true;
        _rootType.clear();
        _fileTypes.clear();
        _writeOrder.clear();
        for(auto & entry : _states) entry.second.reset_write();
    }

    /// Appends one event. Object IDs restart at 1 for every event.
    ///
    /// Each type that has objects in this event contributes one tree row.
    /// Field values are appended into per-event columns, then the row is filled
    /// once. A type with no objects in this event writes no row.
    template<typename Root>
    void write_event(Root & root) {
        if(!_writing || !_file) {
            raise("ROOT codec: output file is not open");
        }
        _writeIDs.clear();
        _writeObjects.clear();
        collect_one(root);

        if(_rootType.empty()) {
            _rootType = Traits<Root>::typeName;
        } else if(_rootType != Traits<Root>::typeName) {
            raise("ROOT codec: root type %s does not match %s",
                  Traits<Root>::typeName, _rootType.c_str());
        }

        _file->cd();
        for(const auto & typeName : _writeOrder) {
            auto objects = _writeObjects.find(typeName);
            if(objects == _writeObjects.end() || objects->second.empty()) continue;
            TypeState & state = ensure_write_tree(typeName);
            state.clear_columns();
            const auto & ops = require_ops(typeName);
            for(const void * ptr : objects->second) {
                state.writeIDs.push_back(_writeIDs[typeName][ptr]);
                ops.write_row(*this, ptr, *state.tree, state);
            }
            state.eventNo = static_cast<std::uint32_t>(_nEvents);
            state.tree->Fill();
        }
        _rootIDBuf = id_of(root);
        _eventIndex->Fill();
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

    /// Writes metadata and trees, then closes the output file.
    void close_output() {
        if(!_writing) return;
        try {
            if(_file) {
                _file->cd();
                if(_eventIndex) _eventIndex->Write();
                for(const auto & typeName : _fileTypes) {
                    auto it = _states.find(typeName);
                    if(it != _states.end() && it->second.tree) {
                        it->second.tree->Write();
                    }
                }
                root_io::Meta meta;
                meta.rootType = _rootType;
                meta.rootID = _rootIDBuf;
                meta.types = _fileTypes;
                meta.nEvents = _nEvents;
                root_io::write_meta(*_file, meta);
            }
        } catch(...) {
            root_io::close_file(_file);
            _file = nullptr;
            _eventIndex = nullptr;
            _writing = false;
            throw;
        }
        root_io::close_file(_file);
        _file = nullptr;
        _eventIndex = nullptr;
        _writing = false;
    }

    /// Opens `path` and binds the per-type trees for sequential event reads.
    void open_input(const std::string & path) {
        close_output();
        close_input();
        _file = root_io::open_read(path.c_str());
        try {
            const auto meta = root_io::read_meta(*_file);
            _rootType = meta.rootType;
            _fileTypes = meta.types;
            _nEvents = meta.nEvents;
            _nextEvent = 0;
            _eventIndex = root_io::require_tree(*_file, "arenaedm_events");
            _eventIndex->SetBranchAddress("root_id", &_rootIDBuf);
            for(const auto & typeName : _fileTypes) {
                require_ops(typeName);
                TypeState & state = _states[typeName];
                state.reset_read();
                state.tree = root_io::require_tree(*_file, typeName.c_str());
                // ID and event branches are enough to create objects. Field
                // columns are bound later from the first live object of a
                // type that has no default constructor.
                state.tree->SetBranchAddress("arenaedm_ids", &state.readIDs);
                state.tree->SetBranchAddress("arenaedm_event", &state.eventNo);
                state.nextEntry = 0;
            }
            _reading = true;
        } catch(...) {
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

        _readObjects.clear();
        clear_root_maps();

        if(_eventIndex->GetEntry(_nextEvent) <= 0) {
            raise("ROOT codec: cannot read event index %d", _nextEvent);
        }

        struct Pending {
            std::string type;
            ObjectID id;
            void * ptr;
            std::size_t index;
        };
        std::vector<Pending> pending;

        // One GetEntry per type loads every object of that type for this event.
        // Objects are created first so later field restore can resolve refs.
        for(const auto & typeName : _fileTypes) {
            const auto & ops = require_ops(typeName);
            TypeState & state = _states[typeName];
            if(state.nextEntry >= state.tree->GetEntries()) continue;
            if(state.tree->GetEntry(state.nextEntry) <= 0) {
                raise("ROOT codec: cannot read %s entry %lld",
                      typeName.c_str(),
                      static_cast<long long>(state.nextEntry));
            }
            if(static_cast<int>(state.eventNo) != _nextEvent) continue;
            if(!state.readIDs) {
                raise("ROOT codec: missing id column for %s", typeName.c_str());
            }
            for(std::size_t i = 0; i < state.readIDs->size(); ++i) {
                const ObjectID id = (*state.readIDs)[i];
                ops.create(*this, lmem, id);
                pending.push_back(Pending{
                        typeName, id, _readObjects[typeName][id], i});
            }
            ++state.nextEntry;
        }

        for(const auto & item : pending) {
            TypeState & state = _states[item.type];
            const auto & ops = require_ops(item.type);
            if(state.fields.empty()) {
                // Bind field columns from the first restored object, then
                // reload the same event row so those branch addresses fill.
                ops.bind_read(*this, *state.tree, state, item.ptr);
                if(state.tree->GetEntry(state.nextEntry - 1) <= 0) {
                    raise("ROOT codec: cannot reload %s entry %lld",
                          item.type.c_str(),
                          static_cast<long long>(state.nextEntry - 1));
                }
            }
            ops.read_row(*this, item.ptr, item.index, state, lmem);
        }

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
            root_io::close_file(_file);
            _file = nullptr;
            _eventIndex = nullptr;
            _reading = false;
        }
    }

    RootCodec() = default;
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

private:
    /// Per-type TTree, ID column, and field columns.
    struct TypeState {
        std::string name;
        TTree * tree = nullptr;
        std::vector<std::uint32_t> writeIDs;
        std::vector<std::uint32_t> * readIDs = nullptr;
        std::uint32_t eventNo = 0;
        Long64_t nextEntry = 0;
        std::unordered_map<std::string, std::unique_ptr<root_detail::FieldIO>> fields;

        void reset_write() {
            tree = nullptr;
            writeIDs.clear();
            readIDs = nullptr;
            eventNo = 0;
            nextEntry = 0;
            fields.clear();
        }

        void reset_read() {
            tree = nullptr;
            writeIDs.clear();
            readIDs = nullptr;
            eventNo = 0;
            nextEntry = 0;
            fields.clear();
        }

        void clear_columns() {
            writeIDs.clear();
            for(auto & field : fields) field.second->clear_write();
        }

        root_detail::FieldIO & field(const std::string & name) {
            auto it = fields.find(name);
            if(it == fields.end()) {
                raise("ROOT codec: missing field buffer %s", name.c_str());
            }
            return *it->second;
        }
    };

    struct TypeOps {
        std::string name;
        void (*collect)(RootCodec &, const void *);
        void (*create)(RootCodec &, LocalMemory &, ObjectID);
        void (*write_row)(RootCodec &, const void *, TTree &, TypeState &);
        void (*bind_read)(RootCodec &, TTree &, TypeState &, void *);
        void (*read_row)(RootCodec &, void *, std::size_t, TypeState &, LocalMemory &);
    };

    std::unordered_map<std::string, TypeOps> _ops;
    std::unordered_map<std::string, TypeState> _states;
    std::unordered_map<std::string, std::unordered_map<const void *, ObjectID>> _writeIDs;
    std::unordered_map<std::string, std::vector<const void *>> _writeObjects;
    std::vector<std::string> _writeOrder;
    std::unordered_map<std::string, std::unordered_map<ObjectID, void *>> _readObjects;
    std::unordered_map<std::type_index, void *> _roots;
    std::vector<void (*)(void *)> _rootDeleters;
    std::vector<void *> _rootMaps;
    TFile * _file = nullptr;
    TTree * _eventIndex = nullptr;
    std::uint32_t _rootIDBuf = 0;
    int _nEvents = 0;
    int _nextEvent = 0;
    bool _writing = false;
    bool _reading = false;
    std::string _rootType;
    std::vector<std::string> _fileTypes;

    const TypeOps & require_ops(const std::string & name) const {
        auto it = _ops.find(name);
        if(it == _ops.end()) {
            raise("ROOT codec: type %s is not bound", name.c_str());
        }
        return it->second;
    }

    template<typename T>
    ObjectID id_of(const T & obj) const {
        const auto & ids = _writeIDs.at(Traits<T>::typeName);
        auto it = ids.find(&obj);
        if(it == ids.end()) {
            raise("ROOT codec: object has no identity");
        }
        return it->second;
    }

    template<typename T>
    ObjectID assign_id(const T & obj) {
        const char * typeName = Traits<T>::typeName;
        auto & ids = _writeIDs[typeName];
        auto it = ids.find(&obj);
        if(it != ids.end()) return it->second;
        const ObjectID id = static_cast<ObjectID>(_writeObjects[typeName].size() + 1);
        ids.emplace(&obj, id);
        _writeObjects[typeName].push_back(&obj);
        if(std::find(_writeOrder.begin(), _writeOrder.end(), typeName) == _writeOrder.end()) {
            _writeOrder.push_back(typeName);
        }
        return id;
    }

    /// Creates the per-type tree on first use and keeps it for later events.
    TypeState & ensure_write_tree(const std::string & typeName) {
        TypeState & state = _states[typeName];
        if(!state.tree) {
            state.name = typeName;
            // One row per event. arenaedm_ids restores identity; field branches
            // are columns with one value per object of this type.
            state.tree = new TTree(typeName.c_str(), typeName.c_str());
            state.tree->Branch("arenaedm_ids", &state.writeIDs);
            state.tree->Branch("arenaedm_event", &state.eventNo);
        }
        return state;
    }

    /// Walks refs and collections so every reachable compound gets an ID.
    template<typename T>
    void collect_one(const T & obj) {
        if(_ops.find(Traits<T>::typeName) == _ops.end()) {
            bind<T>();
        }
        const char * typeName = Traits<T>::typeName;
        if(_writeIDs[typeName].count(&obj)) return;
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
    void write_row(const T & obj, TTree & tree, TypeState & state) {
        WriteVisitor visitor{*this, tree, state};
        Traits<T>::for_each_attr(visitor, const_cast<T &>(obj));
    }

    template<typename T>
    void bind_read_row(T & obj, TTree & tree, TypeState & state) {
        BindVisitor visitor{*this, tree, state};
        Traits<T>::for_each_attr(visitor, obj);
    }

    template<typename T>
    void read_row(T & obj, std::size_t index, TypeState & state, LocalMemory & lmem) {
        ReadVisitor visitor{*this, state, index};
        Traits<T>::for_each_attr(visitor, obj);
        (void) lmem;
    }

    template<typename Root>
    mem::Ref<Root> find_root(ObjectID id) {
        auto holder = _roots.find(std::type_index(typeid(Root)));
        if(holder == _roots.end()) {
            raise("ROOT codec: root holder missing");
        }
        auto * typed = static_cast<std::unordered_map<ObjectID, mem::Ref<Root>> *>(holder->second);
        auto it = typed->find(id);
        if(it == typed->end()) {
            raise("ROOT codec: missing root identity %u", id);
        }
        return it->second;
    }

    void clear_root_maps() {
        for(std::size_t i = 0; i < _rootMaps.size(); ++i) {
            _rootDeleters[i](_rootMaps[i]);
        }
        _rootMaps.clear();
        _rootDeleters.clear();
        _roots.clear();
    }

    template<typename T>
    std::unordered_map<ObjectID, mem::Ref<T>> & typed_read_refs() {
        const auto key = std::type_index(typeid(T));
        auto it = _roots.find(key);
        if(it == _roots.end()) {
            auto * map = new std::unordered_map<ObjectID, mem::Ref<T>>();
            _roots[key] = map;
            _rootMaps.push_back(map);
            _rootDeleters.push_back([](void * ptr) {
                delete static_cast<std::unordered_map<ObjectID, mem::Ref<T>> *>(ptr);
            });
            return *map;
        }
        return *static_cast<std::unordered_map<ObjectID, mem::Ref<T>> *>(it->second);
    }

    struct CollectVisitor {
        RootCodec & codec;
        template<typename T>
        void operator()(const char *, T & attr) { codec.collect_attr(attr); }
    };

    struct WriteVisitor {
        RootCodec & codec;
        TTree & tree;
        TypeState & state;
        template<typename T>
        void operator()(const char * name, T & attr) {
            codec.capture_attr(name, attr, tree, state);
        }
    };

    struct BindVisitor {
        RootCodec & codec;
        TTree & tree;
        TypeState & state;
        template<typename T>
        void operator()(const char * name, T & attr) {
            codec.ensure_field(name, attr, tree, state, true);
        }
    };

    struct ReadVisitor {
        RootCodec & codec;
        TypeState & state;
        std::size_t index;
        template<typename T>
        void operator()(const char * name, T & attr) {
            state.field(name).restore_at(index, &attr, codec);
        }
    };

    template<typename T>
    void capture_attr(const char * name, T & attr, TTree & tree, TypeState & state) {
        root_detail::FieldIO & field = ensure_field(name, attr, tree, state, false);
        field.capture(&attr, *this);
    }

    template<typename T>
    root_detail::FieldIO & ensure_field(const char * name, T &, TTree & tree,
                                       TypeState & state, bool reading) {
        auto it = state.fields.find(name);
        if(it == state.fields.end()) {
            auto field = make_field<detail::bare<T>>(name);
            root_detail::FieldIO & ref = *field;
            state.fields.emplace(name, std::move(field));
            if(reading) ref.bind_read(tree);
            else ref.bind_write(tree);
            return ref;
        }
        return *it->second;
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
        return it->second;
    }
};

// --- field columns -------------------------------------------------------

namespace root_detail {

/// Arithmetic scalar stored as one value per object.
template<typename T>
struct ArithField : FieldIO {
    std::string name;
    std::vector<T> writeValues;
    std::vector<T> * readValues = nullptr;
    explicit ArithField(const char * name_) : name(name_) {}
    void bind_write(TTree & tree) override { tree.Branch(name.c_str(), &writeValues); }
    void bind_read(TTree & tree) override { tree.SetBranchAddress(name.c_str(), &readValues); }
    void clear_write() override { writeValues.clear(); }
    void capture(const void * attr, RootCodec &) override {
        writeValues.push_back(*static_cast<const T *>(attr));
    }
    void append_default() override { writeValues.push_back(T{}); }
    void restore_at(std::size_t index, void * attr, RootCodec &) override {
        if(!readValues || index >= readValues->size()) {
            raise("ROOT codec: missing arithmetic column value %s", name.c_str());
        }
        *static_cast<T *>(attr) = (*readValues)[index];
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
    std::vector<unsigned char> * readBytes = nullptr;
    explicit BytesField(const char * name_) : name(name_) {}
    void bind_write(TTree & tree) override { tree.Branch(name.c_str(), &writeBytes); }
    void bind_read(TTree & tree) override { tree.SetBranchAddress(name.c_str(), &readBytes); }
    void clear_write() override { writeBytes.clear(); }
    void capture(const void * attr, RootCodec &) override {
        const auto * bytes = static_cast<const unsigned char *>(attr);
        writeBytes.insert(writeBytes.end(), bytes, bytes + sizeof(T));
    }
    void append_default() override {
        writeBytes.insert(writeBytes.end(), sizeof(T), 0);
    }
    void restore_at(std::size_t index, void * attr, RootCodec &) override {
        if(!readBytes || (index + 1) * sizeof(T) > readBytes->size()) {
            raise("ROOT codec: missing byte column value %s", name.c_str());
        }
        std::memcpy(attr, readBytes->data() + index * sizeof(T), sizeof(T));
    }
};

/// Fixed C array packed as N values per object.
template<typename T, std::size_t N>
struct ArrayField : FieldIO {
    std::string name;
    std::vector<T> writeValues;
    std::vector<T> * readValues = nullptr;
    explicit ArrayField(const char * name_) : name(name_) {}
    void bind_write(TTree & tree) override { tree.Branch(name.c_str(), &writeValues); }
    void bind_read(TTree & tree) override { tree.SetBranchAddress(name.c_str(), &readValues); }
    void clear_write() override { writeValues.clear(); }
    void capture(const void * attr, RootCodec &) override {
        const auto * values = static_cast<const T *>(attr);
        writeValues.insert(writeValues.end(), values, values + N);
    }
    void append_default() override {
        writeValues.insert(writeValues.end(), N, T{});
    }
    void restore_at(std::size_t index, void * attr, RootCodec &) override {
        if(!readValues || (index + 1) * N > readValues->size()) {
            raise("ROOT codec: missing array column value %s", name.c_str());
        }
        std::memcpy(attr, readValues->data() + index * N, N * sizeof(T));
    }
};

/// Nullable or shared reference stored as the target object ID.
template<typename T>
struct RefField : FieldIO {
    std::string name;
    std::vector<std::uint32_t> writeIDs;
    std::vector<std::uint32_t> * readIDs = nullptr;
    explicit RefField(const char * name_) : name(name_) {}
    void bind_write(TTree & tree) override { tree.Branch(name.c_str(), &writeIDs); }
    void bind_read(TTree & tree) override { tree.SetBranchAddress(name.c_str(), &readIDs); }
    void clear_write() override { writeIDs.clear(); }
    void capture(const void * attr, RootCodec & codec) override {
        writeIDs.push_back(codec.ref_id(*static_cast<const mem::Ref<T> *>(attr)));
    }
    void append_default() override { writeIDs.push_back(0); }
    void restore_at(std::size_t index, void * attr, RootCodec & codec) override {
        if(!readIDs || index >= readIDs->size()) {
            raise("ROOT codec: missing ref column value %s", name.c_str());
        }
        *static_cast<mem::Ref<T> *>(attr) = codec.lookup_ref<T>((*readIDs)[index]);
    }
};

/// Linear collection of trivial values. Each object contributes a size and a
/// flat run of values, so the event row stays columnar.
template<typename Vec>
struct VectorField : FieldIO {
    using Value = typename Vec::value_type;
    std::string sizesName;
    std::string valuesName;
    std::vector<std::uint32_t> writeSizes;
    std::vector<Value> writeValues;
    std::vector<std::uint32_t> * readSizes = nullptr;
    std::vector<Value> * readValues = nullptr;
    explicit VectorField(const char * name)
        : sizesName(std::string(name) + "__n")
        , valuesName(name)
        {}
    void bind_write(TTree & tree) override {
        tree.Branch(sizesName.c_str(), &writeSizes);
        tree.Branch(valuesName.c_str(), &writeValues);
    }
    void bind_read(TTree & tree) override {
        tree.SetBranchAddress(sizesName.c_str(), &readSizes);
        tree.SetBranchAddress(valuesName.c_str(), &readValues);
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
        if(!readSizes || index >= readSizes->size()) {
            raise("ROOT codec: missing vector column size %s", valuesName.c_str());
        }
        const std::size_t begin = offset(index);
        const std::size_t n = (*readSizes)[index];
        if(!readValues || begin + n > readValues->size()) {
            raise("ROOT codec: missing vector column values %s", valuesName.c_str());
        }
        dest.reserve(n);
        for(std::size_t i = 0; i < n; ++i) dest.push_back((*readValues)[begin + i]);
    }
    std::size_t offset(std::size_t index) const {
        std::size_t begin = 0;
        for(std::size_t i = 0; i < index; ++i) begin += (*readSizes)[i];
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

    std::vector<std::uint32_t> * readSizes = nullptr;
    std::vector<Key> * readKeys = nullptr;
    std::vector<unsigned char> * readPackedKeys = nullptr;
    std::vector<std::uint32_t> * readIDs = nullptr;
    std::vector<Mapped> * readMapped = nullptr;
    std::vector<unsigned char> * readPackedMapped = nullptr;

    explicit MapField(const char * name)
        : sizesName(std::string(name) + "__n")
        , keysName(std::string(name) + "__keys")
        , valuesName(std::string(name) + (mappedRef ? "__ids" : "__values"))
        {}

    void bind_write(TTree & tree) override {
        tree.Branch(sizesName.c_str(), &writeSizes);
        if constexpr(keyArith) tree.Branch(keysName.c_str(), &writeKeys);
        else tree.Branch(keysName.c_str(), &writePackedKeys);
        if constexpr(mappedRef) tree.Branch(valuesName.c_str(), &writeIDs);
        else if constexpr(mappedArith) tree.Branch(valuesName.c_str(), &writeMapped);
        else tree.Branch(valuesName.c_str(), &writePackedMapped);
    }

    void bind_read(TTree & tree) override {
        tree.SetBranchAddress(sizesName.c_str(), &readSizes);
        if constexpr(keyArith) tree.SetBranchAddress(keysName.c_str(), &readKeys);
        else tree.SetBranchAddress(keysName.c_str(), &readPackedKeys);
        if constexpr(mappedRef) tree.SetBranchAddress(valuesName.c_str(), &readIDs);
        else if constexpr(mappedArith) tree.SetBranchAddress(valuesName.c_str(), &readMapped);
        else tree.SetBranchAddress(valuesName.c_str(), &readPackedMapped);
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
        if(!readSizes || index >= readSizes->size()) {
            raise("ROOT codec: missing map column size %s", sizesName.c_str());
        }
        const std::size_t begin = offset(index);
        const std::size_t n = (*readSizes)[index];
        for(std::size_t i = 0; i < n; ++i) {
            Key key{};
            if constexpr(keyArith) {
                if(!readKeys || begin + i >= readKeys->size()) {
                    raise("ROOT codec: missing map key column %s", keysName.c_str());
                }
                key = (*readKeys)[begin + i];
            } else {
                if(!readPackedKeys || (begin + i + 1) * sizeof(Key) > readPackedKeys->size()) {
                    raise("ROOT codec: missing packed map key column %s", keysName.c_str());
                }
                std::memcpy(&key, readPackedKeys->data() + (begin + i) * sizeof(Key), sizeof(Key));
            }
            Mapped mapped{};
            if constexpr(mappedRef) {
                using Target = typename Mapped::element_type;
                if(!readIDs || begin + i >= readIDs->size()) {
                    raise("ROOT codec: missing map id column %s", valuesName.c_str());
                }
                mapped = codec.lookup_ref<Target>((*readIDs)[begin + i]);
            } else if constexpr(mappedArith) {
                if(!readMapped || begin + i >= readMapped->size()) {
                    raise("ROOT codec: missing map value column %s", valuesName.c_str());
                }
                mapped = (*readMapped)[begin + i];
            } else {
                if(!readPackedMapped || (begin + i + 1) * sizeof(Mapped) > readPackedMapped->size()) {
                    raise("ROOT codec: missing packed map value column %s", valuesName.c_str());
                }
                std::memcpy(&mapped, readPackedMapped->data() + (begin + i) * sizeof(Mapped), sizeof(Mapped));
            }
            dest.emplace(std::move(key), std::move(mapped));
        }
    }

    std::size_t offset(std::size_t index) const {
        std::size_t begin = 0;
        for(std::size_t i = 0; i < index; ++i) begin += (*readSizes)[i];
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
    std::vector<std::uint32_t> * readIndex = nullptr;
    std::vector<std::unique_ptr<FieldIO>> payloads;

    explicit UnionField(const char * name_)
        : name(name_)
        , indexName(std::string(name_) + "__index")
        {
        make_payloads(std::make_index_sequence<std::variant_size<Variant>::value>{});
    }

    void bind_write(TTree & tree) override {
        tree.Branch(indexName.c_str(), &writeIndex);
        for(auto & payload : payloads) payload->bind_write(tree);
    }
    void bind_read(TTree & tree) override {
        tree.SetBranchAddress(indexName.c_str(), &readIndex);
        for(auto & payload : payloads) payload->bind_read(tree);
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
        if(!readIndex || index >= readIndex->size()) {
            raise("ROOT codec: missing union index column %s", indexName.c_str());
        }
        const auto alt = (*readIndex)[index];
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

}  // namespace edm
}  // namespace arenaedm
