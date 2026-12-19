#include "arenaedm/arenaedm.hh"

#include <gtest/gtest.h>

namespace arenaedm {
namespace toy {

struct Hit {
    double energy;
    Hit() : energy(0) {}
    explicit Hit(LocalMemory &) : energy(0) {}
};

struct BadId {
    BadId() = default;
    explicit BadId(LocalMemory &) {}
};

}  // namespace toy

namespace mem {
template<>
struct PoolTraits<toy::Hit> {
    static constexpr int id = 0;
};

template<>
struct PoolTraits<toy::BadId> {
    static constexpr int id = -1;
};
}  // namespace mem
}  // namespace arenaedm

TEST(Pools, CreatesSharedObjectsAndResetsPool) {
    arenaedm::mem::MemoryBlock block(4096);
    arenaedm::LocalMemory lmem(block);

    auto a = lmem.create<arenaedm::toy::Hit>(lmem);
    auto b = lmem.create<arenaedm::toy::Hit>(lmem);
    a->energy = 1.5;
    b->energy = 2.5;

    EXPECT_EQ(lmem.pool_of<arenaedm::toy::Hit>().size(), 2u);
    EXPECT_GE(a.use_count(), 2);

    lmem.reset();
    EXPECT_TRUE(lmem.pool_of<arenaedm::toy::Hit>().empty());
    EXPECT_EQ(a.use_count(), 1);
    EXPECT_DOUBLE_EQ(a->energy, 1.5);
}

TEST(Pools, RejectsOutOfRangePoolId) {
    arenaedm::mem::MemoryBlock block(1024);
    arenaedm::LocalMemory lmem(block);
    EXPECT_THROW(lmem.pool_of<arenaedm::toy::BadId>(), arenaedm::Error);
}
