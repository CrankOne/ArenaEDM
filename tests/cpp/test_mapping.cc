#include "arenaedm/arenaedm.hh"

#include <iostream>
#include <type_traits>

namespace arenaedm {
namespace toy {

struct Hit {
    int id;
    Hit() : id(0) {}
    explicit Hit(LocalMemory &) : id(0) {}
};

struct Wave {
    MapTraits<std::size_t, int, MapTag::ordered>::type samples;
    explicit Wave(LocalMemory & lmem) : samples(lmem) {}
};

struct Event {
    Map<int, Hit, MapTag::sparse> hits;
    explicit Event(LocalMemory & lmem) : hits(lmem) {}
};

}  // namespace toy

namespace mem {
template<> struct PoolTraits<toy::Hit> { static constexpr int id = 1; };
template<> struct PoolTraits<toy::Wave> { static constexpr int id = 2; };
template<> struct PoolTraits<toy::Event> { static constexpr int id = 3; };
}  // namespace mem
}  // namespace arenaedm

int main() {
    using WaveVec = arenaedm::MapTraits<std::size_t, int, arenaedm::MapTag::ordered>::type;
    static_assert(std::is_same<WaveVec, std::vector<int, arenaedm::mem::Allocator<int, arenaedm::mem::MemoryBlock>>>::value,
                  "ordered size_t/plain maps must be vectors");

    arenaedm::mem::MemoryBlock block(8192);
    arenaedm::LocalMemory lmem(block);

    auto wave = lmem.create<arenaedm::toy::Wave>(lmem);
    wave->samples.push_back(7);
    wave->samples.push_back(9);
    if(wave->samples.size() != 2 || wave->samples[1] != 9) {
        std::cerr << "waveform vector allocation failed\n";
        return 1;
    }

    auto event = lmem.create<arenaedm::toy::Event>(lmem);
    auto hit = lmem.create<arenaedm::toy::Hit>(lmem);
    hit->id = 42;
    event->hits.emplace(11, hit);
    auto found = event->hits.find(11);
    if(found == event->hits.end() || found->second->id != 42) {
        std::cerr << "sparse hit map lookup failed\n";
        return 1;
    }
    if(hit.use_count() < 3) {
        std::cerr << "hit should be shared by pool, map, and local ref\n";
        return 1;
    }
    return 0;
}
