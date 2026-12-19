#include "arenaedm/arenaedm.hh"

#include <iostream>

namespace arenaedm {
namespace toy {

struct Hit {
    double energy;
    Hit() : energy(0) {}
    explicit Hit(LocalMemory &) : energy(0) {}
};

}  // namespace toy

namespace mem {
template<>
struct PoolTraits<toy::Hit> {
    static constexpr int id = 0;
};
}  // namespace mem
}  // namespace arenaedm

int main() {
    arenaedm::mem::MemoryBlock block(4096);
    arenaedm::LocalMemory lmem(block);

    auto a = lmem.create<arenaedm::toy::Hit>(lmem);
    auto b = lmem.create<arenaedm::toy::Hit>(lmem);
    a->energy = 1.5;
    b->energy = 2.5;

    if(lmem.pool_of<arenaedm::toy::Hit>().size() != 2) {
        std::cerr << "expected two pooled hits\n";
        return 1;
    }
    if(a.use_count() < 2) {
        std::cerr << "pool should share ownership of created hits\n";
        return 1;
    }

    lmem.reset();
    if(!lmem.pool_of<arenaedm::toy::Hit>().empty()) {
        std::cerr << "reset should clear the hit pool\n";
        return 1;
    }
    if(a.use_count() != 1 || a->energy != 1.5) {
        std::cerr << "external refs must keep objects alive after pool reset\n";
        return 1;
    }
    return 0;
}
