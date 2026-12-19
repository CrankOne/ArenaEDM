#pragma once

#include "arenaedm/edm/codec_io.hh"
#include "arenaedm/edm/detect.hh"
#include "arenaedm/edm/identity.hh"
#include "arenaedm/edm/traits.hh"
#include "arenaedm/error.hh"
#include "arenaedm/mem/pools.hh"

#include <algorithm>
#include <cstring>
#include <string>
#include <type_traits>
#include <typeindex>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

namespace arenaedm {
namespace edm {

enum class ValueTag : std::uint32_t {
    trivial = 1,
    array = 2,
    ref = 3,
    map = 4,
    vector = 5,
    uni = 6,
};

/// Collection-plus-ID codec that stores a reachable object graph in memory.
///
/// Compound objects are written once per identity. References store type name
/// and object ID. Collections store keys and either values or IDs.
class MemoryCodec {
public:
    using Buffer = codec_io::Buffer;

    template<typename T>
    void bind() {
        TypeOps ops;
        ops.name = Traits<T>::typeName;
        ops.collect = [](MemoryCodec & self, const void * ptr) {
            self.collect_one(*static_cast<const T *>(ptr));
        };
        ops.write = [](MemoryCodec & self, const void * ptr, Buffer & out) {
            self.write_one(*static_cast<const T *>(ptr), out);
        };
        ops.create = [](MemoryCodec & self, LocalMemory & lmem, ObjectID id) {
            auto obj = lmem.create<T>(lmem);
            self.typed_read_refs<T>()[id] = obj;
            self._readObjects[Traits<T>::typeName][id] = obj.get();
        };
        ops.skip = [](MemoryCodec & self, void * ptr, const Buffer & in,
                      std::size_t & pos) {
            self.skip_one(*static_cast<T *>(ptr), in, pos);
        };
        ops.fill = [](MemoryCodec & self, void * ptr, const Buffer & in,
                      std::size_t & pos, LocalMemory & lmem) {
            self.fill_one(*static_cast<T *>(ptr), in, pos, lmem);
        };
        _ops[ops.name] = ops;
        _names[std::type_index(typeid(T))] = ops.name;
    }

    template<typename Root>
    Buffer write(Root & root) {
        _writeIDs.clear();
        _writeObjects.clear();
        _writeOrder.clear();
        collect_one(root);

        Buffer out;
        codec_io::write_bytes(out, "AEDM", 4);
        codec_io::write_u32(out, 1);
        codec_io::write_string(out, Traits<Root>::typeName);
        codec_io::write_u32(out, id_of(root));
        codec_io::write_u32(out, static_cast<std::uint32_t>(_writeOrder.size()));
        for(const auto & typeName : _writeOrder) {
            codec_io::write_string(out, typeName);
            const auto & objects = _writeObjects[typeName];
            codec_io::write_u32(out, static_cast<std::uint32_t>(objects.size()));
            const auto & ops = require_ops(typeName);
            for(const void * ptr : objects) {
                codec_io::write_u32(out, _writeIDs[typeName][ptr]);
                ops.write(*this, ptr, out);
            }
        }
        return out;
    }

    template<typename Root>
    mem::Ref<Root> read(const Buffer & in, LocalMemory & lmem) {
        _readObjects.clear();
        clear_root_maps();
        std::size_t pos = 0;
        char magic[4];
        codec_io::read_bytes(in, pos, magic, 4);
        if(std::memcmp(magic, "AEDM", 4) != 0) {
            raise("memory codec: bad magic");
        }
        const auto version = codec_io::read_u32(in, pos);
        if(version != 1) {
            raise("memory codec: unsupported version %u", version);
        }
        const auto rootType = codec_io::read_string(in, pos);
        const auto rootID = codec_io::read_u32(in, pos);
        const auto nTypes = codec_io::read_u32(in, pos);

        struct Pending {
            std::string type;
            void * ptr;
            std::size_t payload;
        };
        std::vector<Pending> pending;
        for(std::uint32_t t = 0; t < nTypes; ++t) {
            const auto typeName = codec_io::read_string(in, pos);
            const auto & ops = require_ops(typeName);
            const auto nObjects = codec_io::read_u32(in, pos);
            for(std::uint32_t i = 0; i < nObjects; ++i) {
                const auto id = codec_io::read_u32(in, pos);
                ops.create(*this, lmem, id);
                void * ptr = _readObjects[typeName][id];
                pending.push_back(Pending{typeName, ptr, pos});
                ops.skip(*this, ptr, in, pos);
            }
        }
        for(const auto & item : pending) {
            pos = item.payload;
            require_ops(item.type).fill(*this, item.ptr, in, pos, lmem);
        }
        if(rootType != Traits<Root>::typeName) {
            raise("memory codec: root type %s does not match %s",
                  rootType.c_str(), Traits<Root>::typeName);
        }
        auto it = _readObjects[rootType].find(rootID);
        if(it == _readObjects[rootType].end()) {
            raise("memory codec: missing root object %u", rootID);
        }
        return find_root<Root>(rootID);
    }

private:
    struct TypeOps {
        std::string name;
        void (*collect)(MemoryCodec &, const void *);
        void (*write)(MemoryCodec &, const void *, Buffer &);
        void (*create)(MemoryCodec &, LocalMemory &, ObjectID);
        void (*skip)(MemoryCodec &, void *, const Buffer &, std::size_t &);
        void (*fill)(MemoryCodec &, void *, const Buffer &, std::size_t &, LocalMemory &);
    };

    std::unordered_map<std::string, TypeOps> _ops;
    std::unordered_map<std::type_index, std::string> _names;
    std::unordered_map<std::string, std::unordered_map<const void *, ObjectID>> _writeIDs;
    std::unordered_map<std::string, std::vector<const void *>> _writeObjects;
    std::vector<std::string> _writeOrder;
    std::unordered_map<std::string, std::unordered_map<ObjectID, void *>> _readObjects;
    const TypeOps & require_ops(const std::string & name) const {
        auto it = _ops.find(name);
        if(it == _ops.end()) {
            raise("memory codec: type %s is not bound", name.c_str());
        }
        return it->second;
    }

    template<typename T>
    ObjectID id_of(const T & obj) const {
        const auto & ids = _writeIDs.at(Traits<T>::typeName);
        auto it = ids.find(&obj);
        if(it == ids.end()) {
            raise("memory codec: object has no identity");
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
    void write_one(const T & obj, Buffer & out) {
        WriteVisitor visitor{*this, out};
        Traits<T>::for_each_attr(visitor, const_cast<T &>(obj));
    }

    template<typename T>
    void fill_one(T & obj, const Buffer & in, std::size_t & pos, LocalMemory & lmem) {
        FillVisitor visitor{*this, in, pos, lmem};
        Traits<T>::for_each_attr(visitor, obj);
    }

    template<typename T>
    void skip_one(T & obj, const Buffer & in, std::size_t & pos) {
        SkipVisitor visitor{*this, in, pos};
        Traits<T>::for_each_attr(visitor, obj);
    }

    template<typename Root>
    mem::Ref<Root> find_root(ObjectID id) {
        // Pools keep the shared_ptr; recover it by wrapping the stored pointer
        // would lose ownership. Recreate a Ref from the raw pointer is unsafe.
        // The create() path stores the live object; look up via a typed holder.
        auto holder = _roots.find(std::type_index(typeid(Root)));
        if(holder == _roots.end()) {
            raise("memory codec: root holder missing");
        }
        auto * typed = static_cast<std::unordered_map<ObjectID, mem::Ref<Root>> *>(holder->second);
        auto it = typed->find(id);
        if(it == typed->end()) {
            raise("memory codec: missing root identity %u", id);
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

    std::unordered_map<std::type_index, void *> _roots;
    std::vector<void (*)(void *)> _rootDeleters;
    std::vector<void *> _rootMaps;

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

public:
    ~MemoryCodec() { clear_root_maps(); }

    MemoryCodec() = default;
    MemoryCodec(const MemoryCodec &) = delete;
    MemoryCodec & operator=(const MemoryCodec &) = delete;

private:
    struct CollectVisitor {
        MemoryCodec & codec;
        template<typename T>
        void operator()(int, const char *, T & attr) { codec.collect_attr(attr); }
    };

    struct WriteVisitor {
        MemoryCodec & codec;
        Buffer & out;
        template<typename T>
        void operator()(int, const char *, T & attr) { codec.write_attr(attr, out); }
    };

    struct SkipVisitor {
        MemoryCodec & codec;
        const Buffer & in;
        std::size_t & pos;
        template<typename T>
        void operator()(int, const char *, T & attr) { codec.skip_attr(attr, in, pos); }
    };

    struct FillVisitor {
        MemoryCodec & codec;
        const Buffer & in;
        std::size_t & pos;
        LocalMemory & lmem;
        template<typename T>
        void operator()(int, const char *, T & attr) { codec.fill_attr(attr, in, pos, lmem); }
    };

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
    void write_attr(T & attr, Buffer & out) {
        using U = detail::bare<T>;
        if constexpr(detail::is_ref<U>::value) {
            codec_io::write_u32(out, static_cast<std::uint32_t>(ValueTag::ref));
            write_ref(attr, out);
        } else if constexpr(detail::is_map_like<U>::value) {
            codec_io::write_u32(out, static_cast<std::uint32_t>(ValueTag::map));
            codec_io::write_u32(out, static_cast<std::uint32_t>(attr.size()));
            for(auto & entry : attr) {
                write_trivial_or_fail(entry.first, out, "map key");
                write_attr(entry.second, out);
            }
        } else if constexpr(detail::is_vector_like<U>::value) {
            codec_io::write_u32(out, static_cast<std::uint32_t>(ValueTag::vector));
            codec_io::write_u32(out, static_cast<std::uint32_t>(attr.size()));
            for(auto & item : attr) write_attr(item, out);
        } else if constexpr(std::is_array<U>::value) {
            codec_io::write_u32(out, static_cast<std::uint32_t>(ValueTag::array));
            codec_io::write_u32(out, static_cast<std::uint32_t>(std::extent<U>::value));
            for(std::size_t i = 0; i < std::extent<U>::value; ++i) write_attr(attr[i], out);
        } else if constexpr(detail::is_variant<U>::value) {
            codec_io::write_u32(out, static_cast<std::uint32_t>(ValueTag::uni));
            codec_io::write_u32(out, static_cast<std::uint32_t>(attr.index()));
            std::visit([this, &out](auto & alt) {
                using A = detail::bare<decltype(alt)>;
                if constexpr(!std::is_same<A, std::monostate>::value) {
                    this->write_attr(alt, out);
                }
            }, attr);
        } else if constexpr(detail::has_traits<U>::value) {
            codec_io::write_u32(out, static_cast<std::uint32_t>(ValueTag::ref));
            codec_io::write_string(out, Traits<U>::typeName);
            codec_io::write_u32(out, id_of(attr));
        } else {
            codec_io::write_u32(out, static_cast<std::uint32_t>(ValueTag::trivial));
            write_trivial_or_fail(attr, out, "attribute");
        }
    }

    template<typename T>
    void write_ref(const mem::Ref<T> & ref, Buffer & out) {
        codec_io::write_string(out, Traits<T>::typeName);
        codec_io::write_u32(out, ref ? id_of(*ref) : kNullID);
    }

    template<typename T>
    void write_trivial_or_fail(const T & value, Buffer & out, const char * what) {
        using U = detail::bare<T>;
        if constexpr(!std::is_trivially_copyable<U>::value) {
            raise("memory codec: %s is not trivially copyable", what);
        } else {
            codec_io::write_u32(out, static_cast<std::uint32_t>(sizeof(U)));
            codec_io::write_bytes(out, &value, sizeof(U));
        }
    }

    template<typename T>
    void fill_attr(T & attr, const Buffer & in, std::size_t & pos, LocalMemory & lmem) {
        using U = detail::bare<T>;
        const auto tag = static_cast<ValueTag>(codec_io::read_u32(in, pos));
        if constexpr(detail::is_ref<U>::value) {
            if(tag != ValueTag::ref) raise("memory codec: expected ref");
            read_ref(attr, in, pos);
        } else if constexpr(detail::is_map_like<U>::value) {
            if(tag != ValueTag::map) raise("memory codec: expected map");
            attr.clear();
            const auto n = codec_io::read_u32(in, pos);
            for(std::uint32_t i = 0; i < n; ++i) {
                typename U::key_type key{};
                read_trivial(key, in, pos);
                typename U::mapped_type value{};
                fill_attr(value, in, pos, lmem);
                attr.emplace(std::move(key), std::move(value));
            }
        } else if constexpr(detail::is_vector_like<U>::value) {
            if(tag != ValueTag::vector) raise("memory codec: expected vector");
            attr.clear();
            const auto n = codec_io::read_u32(in, pos);
            attr.reserve(n);
            for(std::uint32_t i = 0; i < n; ++i) {
                typename U::value_type item{};
                fill_attr(item, in, pos, lmem);
                attr.push_back(std::move(item));
            }
        } else if constexpr(std::is_array<U>::value) {
            if(tag != ValueTag::array) raise("memory codec: expected array");
            const auto n = codec_io::read_u32(in, pos);
            if(n != std::extent<U>::value) raise("memory codec: array size mismatch");
            for(std::size_t i = 0; i < n; ++i) fill_attr(attr[i], in, pos, lmem);
        } else if constexpr(detail::is_variant<U>::value) {
            if(tag != ValueTag::uni) raise("memory codec: expected union");
            const auto index = codec_io::read_u32(in, pos);
            fill_variant(attr, index, in, pos, lmem);
        } else {
            if(tag != ValueTag::trivial) raise("memory codec: expected trivial value");
            read_trivial(attr, in, pos);
        }
        (void) lmem;
    }

    template<typename T>
    void read_ref(mem::Ref<T> & ref, const Buffer & in, std::size_t & pos) {
        const auto typeName = codec_io::read_string(in, pos);
        const auto id = codec_io::read_u32(in, pos);
        if(typeName != Traits<T>::typeName) {
            raise("memory codec: ref type %s does not match %s",
                  typeName.c_str(), Traits<T>::typeName);
        }
        if(id == kNullID) {
            ref.reset();
            return;
        }
        auto & refs = typed_read_refs<T>();
        auto it = refs.find(id);
        if(it == refs.end()) {
            raise("memory codec: unknown %s identity %u",
                  Traits<T>::typeName, id);
        }
        ref = it->second;
    }

    template<typename T>
    void read_trivial(T & value, const Buffer & in, std::size_t & pos) {
        const auto n = codec_io::read_u32(in, pos);
        if(n != sizeof(T)) {
            raise("memory codec: trivial size mismatch");
        }
        codec_io::read_bytes(in, pos, &value, sizeof(T));
    }

    template<typename Variant, std::size_t I = 0>
    void fill_variant(Variant & attr, std::uint32_t index, const Buffer & in,
                      std::size_t & pos, LocalMemory & lmem) {
        if constexpr(I < std::variant_size<Variant>::value) {
            if(index == I) {
                if constexpr(I == 0) {
                    attr = std::monostate{};
                } else {
                    attr.template emplace<I>();
                    fill_attr(std::get<I>(attr), in, pos, lmem);
                }
                return;
            }
            fill_variant<Variant, I + 1>(attr, index, in, pos, lmem);
        } else {
            raise("memory codec: union index %u is out of range", index);
        }
    }

    template<typename T>
    void skip_attr(T & attr, const Buffer & in, std::size_t & pos) {
        using U = detail::bare<T>;
        const auto tag = static_cast<ValueTag>(codec_io::read_u32(in, pos));
        if constexpr(detail::is_ref<U>::value) {
            if(tag != ValueTag::ref) raise("memory codec: expected ref");
            codec_io::read_string(in, pos);
            codec_io::read_u32(in, pos);
        } else if constexpr(detail::is_map_like<U>::value) {
            if(tag != ValueTag::map) raise("memory codec: expected map");
            const auto n = codec_io::read_u32(in, pos);
            for(std::uint32_t i = 0; i < n; ++i) {
                typename U::key_type key{};
                skip_trivial(key, in, pos);
                typename U::mapped_type value{};
                skip_attr(value, in, pos);
            }
        } else if constexpr(detail::is_vector_like<U>::value) {
            if(tag != ValueTag::vector) raise("memory codec: expected vector");
            const auto n = codec_io::read_u32(in, pos);
            for(std::uint32_t i = 0; i < n; ++i) {
                typename U::value_type item{};
                skip_attr(item, in, pos);
            }
        } else if constexpr(std::is_array<U>::value) {
            if(tag != ValueTag::array) raise("memory codec: expected array");
            const auto n = codec_io::read_u32(in, pos);
            if(n != std::extent<U>::value) raise("memory codec: array size mismatch");
            for(std::size_t i = 0; i < n; ++i) {
                typename std::remove_extent<U>::type item{};
                skip_attr(item, in, pos);
            }
        } else if constexpr(detail::is_variant<U>::value) {
            if(tag != ValueTag::uni) raise("memory codec: expected union");
            const auto index = codec_io::read_u32(in, pos);
            skip_variant(attr, index, in, pos);
        } else {
            if(tag != ValueTag::trivial) raise("memory codec: expected trivial value");
            skip_trivial(attr, in, pos);
        }
        (void) attr;
    }

    template<typename T>
    void skip_trivial(T & value, const Buffer & in, std::size_t & pos) {
        const auto n = codec_io::read_u32(in, pos);
        if(n != sizeof(T)) {
            raise("memory codec: trivial size mismatch");
        }
        if(pos + n > in.size()) {
            raise("memory codec: truncated buffer");
        }
        pos += n;
        (void) value;
    }

    template<typename Variant, std::size_t I = 0>
    void skip_variant(Variant & attr, std::uint32_t index, const Buffer & in,
                      std::size_t & pos) {
        if constexpr(I < std::variant_size<Variant>::value) {
            if(index == I) {
                if constexpr(I != 0) {
                    typename std::variant_alternative<I, Variant>::type alt{};
                    skip_attr(alt, in, pos);
                }
                return;
            }
            skip_variant<Variant, I + 1>(attr, index, in, pos);
        } else {
            raise("memory codec: union index %u is out of range", index);
        }
        (void) attr;
    }
};

}  // namespace edm
}  // namespace arenaedm
