#include "arenaedm/arenaedm.hh"

#include <gtest/gtest.h>

#include <type_traits>

namespace arenaedm {
namespace toy {

struct Hit {
    int id;
    Hit() : id(0) {}
    explicit Hit(LocalMemory &) : id(0) {}
};

struct Sequence {
    MapTraits<std::size_t, int, MapTag::ordered>::type samples;
    explicit Sequence(LocalMemory & lmem) : samples(lmem) {}
};

struct Event {
    Map<int, Hit, MapTag::sparse> hits;
    Map<int, Hit, MapTag::ordered_sparse> orderedHits;
    explicit Event(LocalMemory & lmem) : hits(lmem), orderedHits(lmem) {}
};

}  // namespace toy

namespace mem {
template<> struct PoolTraits<toy::Hit> { static constexpr int id = 1; };
template<> struct PoolTraits<toy::Sequence> { static constexpr int id = 2; };
template<> struct PoolTraits<toy::Event> { static constexpr int id = 3; };
}  // namespace mem
}  // namespace arenaedm

TEST(Mapping, OrderedSizeTPlainValuesUseVector) {
    using Seq = arenaedm::MapTraits<std::size_t, int, arenaedm::MapTag::ordered>::type;
    static_assert(std::is_same<Seq, std::vector<int, arenaedm::mem::Allocator<int, arenaedm::mem::MemoryBlock>>>::value,
                  "ordered size_t/plain maps must be vectors");

    arenaedm::mem::MemoryBlock block(8192);
    arenaedm::LocalMemory lmem(block);

    auto seq = lmem.create<arenaedm::toy::Sequence>(lmem);
    seq->samples.push_back(7);
    seq->samples.push_back(9);
    ASSERT_EQ(seq->samples.size(), 2u);
    EXPECT_EQ(seq->samples[1], 9);
}

TEST(Mapping, SparseMapSharesHitRefs) {
    arenaedm::mem::MemoryBlock block(8192);
    arenaedm::LocalMemory lmem(block);

    auto event = lmem.create<arenaedm::toy::Event>(lmem);
    auto hit = lmem.create<arenaedm::toy::Hit>(lmem);
    hit->id = 42;
    event->hits.emplace(11, hit);
    auto found = event->hits.find(11);
    ASSERT_NE(found, event->hits.end());
    EXPECT_EQ(found->second->id, 42);
    EXPECT_GE(hit.use_count(), 3);

    event->orderedHits.emplace(11, hit);
    EXPECT_EQ(event->orderedHits.at(11)->id, 42);
}
