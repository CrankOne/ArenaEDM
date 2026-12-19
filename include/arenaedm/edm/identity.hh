#pragma once

#include "arenaedm/error.hh"
#include "arenaedm/mem/ref.hh"

#include <cstdint>
#include <unordered_map>
#include <vector>

namespace arenaedm {
namespace edm {

using ObjectID = std::uint32_t;
constexpr ObjectID kNullID = 0;

/// Write-side identity table for one compound type.
template<typename T>
class WriteIndex {
    std::unordered_map<const T *, ObjectID> _ids;
    std::vector<const T *> _objects;
public:
    bool contains(const T * ptr) const {
        return ptr && _ids.find(ptr) != _ids.end();
    }

    ObjectID id_of(const T * ptr) const {
        if(!ptr) return kNullID;
        auto it = _ids.find(ptr);
        if(it == _ids.end()) {
            raise("object %p has no assigned identity", static_cast<const void *>(ptr));
        }
        return it->second;
    }

    /// Assigns the next ID if `ptr` is new. Returns true when the object is new.
    bool insert(const T * ptr, ObjectID & id) {
        if(!ptr) {
            id = kNullID;
            return false;
        }
        auto it = _ids.find(ptr);
        if(it != _ids.end()) {
            id = it->second;
            return false;
        }
        id = static_cast<ObjectID>(_objects.size() + 1);
        _ids.emplace(ptr, id);
        _objects.push_back(ptr);
        return true;
    }

    const std::vector<const T *> & objects() const { return _objects; }
    void clear() {
        _ids.clear();
        _objects.clear();
    }
};

/// Read-side identity table for one compound type.
template<typename T>
class ReadIndex {
    std::unordered_map<ObjectID, mem::Ref<T>> _objects;
public:
    void insert(ObjectID id, mem::Ref<T> obj) {
        if(id == kNullID) {
            raise("cannot insert a null object identity");
        }
        _objects[id] = std::move(obj);
    }

    mem::Ref<T> get(ObjectID id) const {
        if(id == kNullID) return {};
        auto it = _objects.find(id);
        if(it == _objects.end()) {
            raise("unknown object identity %u", static_cast<unsigned>(id));
        }
        return it->second;
    }

    bool contains(ObjectID id) const {
        return id != kNullID && _objects.find(id) != _objects.end();
    }

    void clear() { _objects.clear(); }
};

}  // namespace edm
}  // namespace arenaedm
