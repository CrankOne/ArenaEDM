#pragma once

/// Optional ROOT backend for the collection-plus-ID visitor model.
///
/// The file stores one TTree per compound type. Each row is one object:
/// `arenaedm_id` plus one branch group per field. References are object IDs,
/// not nested ROOT objects, so shared hits and self-references keep identity.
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

/// Type-erased branch buffer for one field or union alternative.
struct FieldIO {
    virtual ~FieldIO() = default;
    virtual void bind_write(TTree & tree) = 0;
    virtual void bind_read(TTree & tree) = 0;
    virtual void capture(const void * attr, RootCodec & codec) = 0;
    virtual void restore(void * attr, RootCodec & codec) = 0;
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
        ops.bind_read = [](RootCodec & self, TTree & tree, TypeState & state) {
            self.bind_read_row<T>(tree, state);
        };
        ops.read_row = [](RootCodec & self, void * ptr, TypeState & state,
                          LocalMemory & lmem) {
            self.read_row(*static_cast<T *>(ptr), state, lmem);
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
            TypeState & state = ensure_write_tree(typeName);
            const auto & ops = require_ops(typeName);
            auto objects = _writeObjects.find(typeName);
            if(objects == _writeObjects.end()) continue;
            for(const void * ptr : objects->second) {
                state.id = _writeIDs[typeName][ptr];
                state.eventNo = static_cast<std::uint32_t>(_nEvents);
                ops.write_row(*this, ptr, *state.tree, state);
                state.tree->Fill();
            }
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
                const auto & ops = require_ops(typeName);
                TypeState & state = _states[typeName];
                state.reset_read();
                state.tree = root_io::require_tree(*_file, typeName.c_str());
                state.tree->SetBranchAddress("arenaedm_id", &state.id);
                state.tree->SetBranchAddress("arenaedm_event", &state.eventNo);
                ops.bind_read(*this, *state.tree, state);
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
            Long64_t entry;
        };
        std::vector<Pending> pending;

        // First pass creates every object of this event. Field restore happens
        // later so a ref may point at a row that appears after its owner.
        for(const auto & typeName : _fileTypes) {
            const auto & ops = require_ops(typeName);
            TypeState & state = _states[typeName];
            const Long64_t n = state.tree->GetEntries();
            while(state.nextEntry < n) {
                if(state.tree->GetEntry(state.nextEntry) <= 0) {
                    raise("ROOT codec: cannot read %s entry %lld",
                          typeName.c_str(),
                          static_cast<long long>(state.nextEntry));
                }
                if(static_cast<int>(state.eventNo) != _nextEvent) break;
                ops.create(*this, lmem, state.id);
                pending.push_back(Pending{
                        typeName, state.id,
                        _readObjects[typeName][state.id],
                        state.nextEntry});
                ++state.nextEntry;
            }
        }

        for(const auto & item : pending) {
            TypeState & state = _states[item.type];
            if(state.tree->GetEntry(item.entry) <= 0) {
                raise("ROOT codec: cannot refill %s entry %lld",
                      item.type.c_str(),
                      static_cast<long long>(item.entry));
            }
            require_ops(item.type).read_row(*this, item.ptr, state, lmem);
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
    /// Per-type TTree, object-id buffer, and field buffers.
    struct TypeState {
        std::string name;
        TTree * tree = nullptr;
        std::uint32_t id = 0;
        std::uint32_t eventNo = 0;
        Long64_t nextEntry = 0;
        std::unordered_map<std::string, std::unique_ptr<root_detail::FieldIO>> fields;

        void reset_write() {
            tree = nullptr;
            id = 0;
            eventNo = 0;
            nextEntry = 0;
            fields.clear();
        }

        void reset_read() {
            tree = nullptr;
            id = 0;
            eventNo = 0;
            nextEntry = 0;
            fields.clear();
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
        void (*bind_read)(RootCodec &, TTree &, TypeState &);
        void (*read_row)(RootCodec &, void *, TypeState &, LocalMemory &);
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
            // One tree per type. arenaedm_event groups rows of the same event;
            // arenaedm_id restores shared identity inside that event.
            state.tree = new TTree(typeName.c_str(), typeName.c_str());
            state.tree->Branch("arenaedm_id", &state.id);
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
    void bind_read_row(TTree & tree, TypeState & state) {
        // Types with a default constructor can publish their field schema
        // before the first row is read. Collection types need LocalMemory,
        // so their buffers are created later from the first restored object.
        if constexpr(std::is_default_constructible<T>::value) {
            BindVisitor visitor{*this, tree, state};
            T proto{};
            Traits<T>::for_each_attr(visitor, proto);
        }
    }

    template<typename T>
    void read_row(T & obj, TypeState & state, LocalMemory & lmem) {
        if(state.fields.empty()) {
            BindVisitor visitor{*this, *state.tree, state};
            // Collection types reach this path. Create the field buffers from
            // the live object, attach them to the open tree, then reload the
            // current entry so the new branch addresses are populated.
            Traits<T>::for_each_attr(visitor, obj);
            if(state.tree->GetEntry(state.tree->GetReadEntry()) <= 0) {
                raise("ROOT codec: cannot reload current entry");
            }
        }
        ReadVisitor visitor{*this, state};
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
        template<typename T>
        void operator()(const char * name, T & attr) {
            state.field(name).restore(&attr, codec);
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

// --- field buffers -------------------------------------------------------

namespace root_detail {

inline const char * leaf_code(const std::type_info & info) {
    if(info == typeid(bool)) return "O";
    if(info == typeid(char) || info == typeid(std::int8_t)) return "B";
    if(info == typeid(unsigned char) || info == typeid(std::uint8_t)) return "b";
    if(info == typeid(short) || info == typeid(std::int16_t)) return "S";
    if(info == typeid(unsigned short) || info == typeid(std::uint16_t)) return "s";
    if(info == typeid(int) || info == typeid(std::int32_t)) return "I";
    if(info == typeid(unsigned int) || info == typeid(std::uint32_t)) return "i";
    if(info == typeid(long) || info == typeid(std::int64_t)) return "L";
    if(info == typeid(unsigned long) || info == typeid(std::uint64_t)) return "l";
    if(info == typeid(long long)) return "L";
    if(info == typeid(unsigned long long)) return "l";
    if(info == typeid(float)) return "F";
    if(info == typeid(double)) return "D";
    return nullptr;
}

template<typename T>
constexpr bool is_arith_scalar =
        std::is_arithmetic<T>::value && !std::is_same<T, bool>::value
        || std::is_same<T, bool>::value;

}  // namespace root_detail

namespace root_detail {

/// Arithmetic scalar stored in one native ROOT leaf.
template<typename T>
struct ArithField : FieldIO {
    std::string name;
    T value{};
    explicit ArithField(const char * name_) : name(name_) {}
    void bind_write(TTree & tree) override { tree.Branch(name.c_str(), &value); }
    void bind_read(TTree & tree) override { tree.SetBranchAddress(name.c_str(), &value); }
    void capture(const void * attr, RootCodec &) override {
        value = *static_cast<const T *>(attr);
    }
    void restore(void * attr, RootCodec &) override {
        *static_cast<T *>(attr) = value;
    }
};

/// Trivially copyable non-arithmetic value stored as raw bytes.
///
/// Extern types such as DetKey have no ROOT dictionary, so the codec writes
/// their object representation instead of asking ROOT to split the struct.
template<typename T>
struct BytesField : FieldIO {
    std::string name;
    std::string leaf;
    unsigned char bytes[sizeof(T)]{};
    explicit BytesField(const char * name_)
        : name(name_)
        , leaf(name + "[" + std::to_string(sizeof(T)) + "]/b")
        {}
    void bind_write(TTree & tree) override {
        tree.Branch(name.c_str(), bytes, leaf.c_str());
    }
    void bind_read(TTree & tree) override {
        tree.SetBranchAddress(name.c_str(), bytes);
    }
    void capture(const void * attr, RootCodec &) override {
        std::memcpy(bytes, attr, sizeof(T));
    }
    void restore(void * attr, RootCodec &) override {
        std::memcpy(attr, bytes, sizeof(T));
    }
};

/// Fixed C array. Arithmetic elements use a ROOT array leaf; other trivially
/// copyable elements are packed as bytes.
template<typename T, std::size_t N>
struct ArrayField : FieldIO {
    std::string name;
    std::string leaf;
    T values[N]{};
    explicit ArrayField(const char * name_) : name(name_) {
        if constexpr(std::is_arithmetic<T>::value) {
            leaf = name + "[" + std::to_string(N) + "]/"
                    + root_detail::leaf_code(typeid(T));
        } else {
            leaf = name + "[" + std::to_string(N * sizeof(T)) + "]/b";
        }
    }
    void bind_write(TTree & tree) override {
        tree.Branch(name.c_str(), values, leaf.c_str());
    }
    void bind_read(TTree & tree) override {
        tree.SetBranchAddress(name.c_str(), values);
    }
    void capture(const void * attr, RootCodec &) override {
        std::memcpy(values, attr, sizeof(values));
    }
    void restore(void * attr, RootCodec &) override {
        std::memcpy(attr, values, sizeof(values));
    }
};

/// Nullable or shared reference stored as the target object ID.
template<typename T>
struct RefField : FieldIO {
    std::string name;
    std::uint32_t id = 0;
    explicit RefField(const char * name_) : name(name_) {}
    void bind_write(TTree & tree) override { tree.Branch(name.c_str(), &id); }
    void bind_read(TTree & tree) override { tree.SetBranchAddress(name.c_str(), &id); }
    void capture(const void * attr, RootCodec & codec) override {
        id = codec.ref_id(*static_cast<const mem::Ref<T> *>(attr));
    }
    void restore(void * attr, RootCodec & codec) override {
        *static_cast<mem::Ref<T> *>(attr) = codec.lookup_ref<T>(id);
    }
};

/// Linear collection of trivial values, including the size_t/plain MapTraits case.
template<typename Vec>
struct VectorField : FieldIO {
    using Value = typename Vec::value_type;
    std::string name;
    std::vector<Value> writeValues;
    std::vector<Value> * readValues = nullptr;
    explicit VectorField(const char * name_) : name(name_) {}
    void bind_write(TTree & tree) override { tree.Branch(name.c_str(), &writeValues); }
    void bind_read(TTree & tree) override { tree.SetBranchAddress(name.c_str(), &readValues); }
    void capture(const void * attr, RootCodec &) override {
        const auto & src = *static_cast<const Vec *>(attr);
        writeValues.assign(src.begin(), src.end());
    }
    void restore(void * attr, RootCodec &) override {
        auto & dest = *static_cast<Vec *>(attr);
        dest.clear();
        if(!readValues) return;
        dest.reserve(readValues->size());
        for(const auto & item : *readValues) dest.push_back(item);
    }
};

/// Map or multimap stored as parallel key and value branches.
///
/// A mapped Ref becomes an ID. A trivial mapped value is stored directly.
/// Non-arithmetic keys are packed into a byte vector.
template<typename Map>
struct MapField : FieldIO {
    using Key = typename Map::key_type;
    using Mapped = typename Map::mapped_type;
    static constexpr bool keyArith = std::is_arithmetic<Key>::value;
    static constexpr bool mappedRef = detail::is_ref<Mapped>::value;
    static constexpr bool mappedArith = std::is_arithmetic<Mapped>::value;

    std::string keysName;
    std::string valuesName;
    std::vector<Key> writeKeys;
    std::vector<unsigned char> writePackedKeys;
    std::vector<std::uint32_t> writeIDs;
    std::vector<Mapped> writeMapped;
    std::vector<unsigned char> writePackedMapped;

    std::vector<Key> * readKeys = nullptr;
    std::vector<unsigned char> * readPackedKeys = nullptr;
    std::vector<std::uint32_t> * readIDs = nullptr;
    std::vector<Mapped> * readMapped = nullptr;
    std::vector<unsigned char> * readPackedMapped = nullptr;

    explicit MapField(const char * name)
        : keysName(std::string(name) + "__keys")
        , valuesName(std::string(name) + (mappedRef ? "__ids" : "__values"))
        {}

    void bind_write(TTree & tree) override {
        if constexpr(keyArith) tree.Branch(keysName.c_str(), &writeKeys);
        else tree.Branch(keysName.c_str(), &writePackedKeys);
        if constexpr(mappedRef) tree.Branch(valuesName.c_str(), &writeIDs);
        else if constexpr(mappedArith) tree.Branch(valuesName.c_str(), &writeMapped);
        else tree.Branch(valuesName.c_str(), &writePackedMapped);
    }

    void bind_read(TTree & tree) override {
        if constexpr(keyArith) tree.SetBranchAddress(keysName.c_str(), &readKeys);
        else tree.SetBranchAddress(keysName.c_str(), &readPackedKeys);
        if constexpr(mappedRef) tree.SetBranchAddress(valuesName.c_str(), &readIDs);
        else if constexpr(mappedArith) tree.SetBranchAddress(valuesName.c_str(), &readMapped);
        else tree.SetBranchAddress(valuesName.c_str(), &readPackedMapped);
    }

    void capture(const void * attr, RootCodec & codec) override {
        const auto & src = *static_cast<const Map *>(attr);
        writeKeys.clear();
        writePackedKeys.clear();
        writeIDs.clear();
        writeMapped.clear();
        writePackedMapped.clear();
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

    void restore(void * attr, RootCodec & codec) override {
        auto & dest = *static_cast<Map *>(attr);
        dest.clear();
        const std::size_t n = key_count();
        if(value_count() != n) {
            raise("ROOT codec: map key/value size mismatch");
        }
        for(std::size_t i = 0; i < n; ++i) {
            Key key{};
            if constexpr(keyArith) {
                key = (*readKeys)[i];
            } else {
                std::memcpy(&key, readPackedKeys->data() + i * sizeof(Key), sizeof(Key));
            }
            Mapped mapped{};
            if constexpr(mappedRef) {
                using Target = typename Mapped::element_type;
                mapped = codec.lookup_ref<Target>((*readIDs)[i]);
            } else if constexpr(mappedArith) {
                mapped = (*readMapped)[i];
            } else {
                std::memcpy(&mapped, readPackedMapped->data() + i * sizeof(Mapped), sizeof(Mapped));
            }
            dest.emplace(std::move(key), std::move(mapped));
        }
    }

    std::size_t key_count() const {
        if constexpr(keyArith) return readKeys ? readKeys->size() : 0;
        else return readPackedKeys ? readPackedKeys->size() / sizeof(Key) : 0;
    }

    std::size_t value_count() const {
        if constexpr(mappedRef) return readIDs ? readIDs->size() : 0;
        else if constexpr(mappedArith) return readMapped ? readMapped->size() : 0;
        else return readPackedMapped ? readPackedMapped->size() / sizeof(Mapped) : 0;
    }
};

/// Union stored as an alternative index plus one payload field per non-empty
/// alternative. Index 0 is reserved for std::monostate.
template<typename Variant>
struct UnionField : FieldIO {
    std::string name;
    std::string indexName;
    std::uint32_t index = 0;
    std::vector<std::unique_ptr<FieldIO>> payloads;

    explicit UnionField(const char * name_)
        : name(name_)
        , indexName(std::string(name_) + "__index")
        {
        make_payloads(std::make_index_sequence<std::variant_size<Variant>::value>{});
    }

    void bind_write(TTree & tree) override {
        tree.Branch(indexName.c_str(), &index);
        for(auto & payload : payloads) payload->bind_write(tree);
    }
    void bind_read(TTree & tree) override {
        tree.SetBranchAddress(indexName.c_str(), &index);
        for(auto & payload : payloads) payload->bind_read(tree);
    }
    void capture(const void * attr, RootCodec & codec) override {
        const auto & src = *static_cast<const Variant *>(attr);
        index = static_cast<std::uint32_t>(src.index());
        if(index == 0) return;
        capture_alt(src, codec, std::make_index_sequence<std::variant_size<Variant>::value>{});
    }
    void restore(void * attr, RootCodec & codec) override {
        auto & dest = *static_cast<Variant *>(attr);
        if(index == 0) {
            dest = std::monostate{};
            return;
        }
        restore_alt(dest, codec, std::make_index_sequence<std::variant_size<Variant>::value>{});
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
        ((I == src.index() && I != 0
            ? (payloads[I - 1]->capture(&std::get<I>(src), codec), true)
            : false), ...);
    }

    template<std::size_t... I>
    void restore_alt(Variant & dest, RootCodec & codec, std::index_sequence<I...>) {
        bool matched = false;
        ((I == index && I != 0
            ? (dest.template emplace<I>(),
               payloads[I - 1]->restore(&std::get<I>(dest), codec),
               matched = true)
            : false), ...);
        if(!matched) {
            raise("ROOT codec: union index %u is out of range", index);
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
