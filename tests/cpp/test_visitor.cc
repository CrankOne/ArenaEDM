#include "arenaedm/arenaedm.hh"

#include <gtest/gtest.h>

#include <functional>

struct DetKey {
    int id;
    bool operator==(const DetKey & other) const { return id == other.id; }
};

namespace std {
template<>
struct hash<DetKey> {
    size_t operator()(const DetKey & key) const {
        return static_cast<size_t>(key.id);
    }
};
}  // namespace std

namespace toy {

struct Hit {
    DetKey id;
    double energy;
    Hit() : id{0}, energy(0) {}
    explicit Hit(arenaedm::LocalMemory &) : Hit() {}
};

struct Cluster {
    arenaedm::Map<DetKey, Hit, arenaedm::MapTag::sparse_ambig> hits;
    explicit Cluster(arenaedm::LocalMemory & lmem) : hits(lmem) {}
};

struct Score {
    arenaedm::mem::Ref<Score> parent;
    double value;
    Score() : value(0) {}
    explicit Score(arenaedm::LocalMemory &) : Score() {}
};

struct Raw {
    arenaedm::MapTraits<std::size_t, int, arenaedm::MapTag::ordered>::type samples;
    std::variant<std::monostate, arenaedm::mem::Ref<Hit>, arenaedm::mem::Ref<Cluster>> payload;
    float window[4];
    explicit Raw(arenaedm::LocalMemory & lmem) : samples(lmem) {
        window[0] = window[1] = window[2] = window[3] = 0;
    }
};

struct Event {
    int run;
    arenaedm::mem::Ref<Hit> truth;
    arenaedm::Map<DetKey, Hit, arenaedm::MapTag::sparse> hits;
    arenaedm::Map<DetKey, Cluster, arenaedm::MapTag::sparse_ambig> clusters;
    arenaedm::Map<std::size_t, Score, arenaedm::MapTag::ordered> scores;
    explicit Event(arenaedm::LocalMemory & lmem)
        : run(0), hits(lmem), clusters(lmem), scores(lmem) {}
};

}  // namespace toy

#define _M_toy_Hit_fields(m) \
    m(0, id, (DetKey), "", "id") \
    m(1, energy, (double), "", "energy")

#define _M_toy_Cluster_fields(m) \
    m(0, hits, (arenaedm::Map<DetKey, toy::Hit, arenaedm::MapTag::sparse_ambig>), "", "hits")

#define _M_toy_Score_fields(m) \
    m(0, parent, (arenaedm::mem::Ref<toy::Score>), "", "parent") \
    m(1, value, (double), "", "value")

#define _M_toy_Raw_fields(m) \
    m(0, samples, (arenaedm::MapTraits<std::size_t, int, arenaedm::MapTag::ordered>::type), "", "samples") \
    m(1, payload, (std::variant<std::monostate, arenaedm::mem::Ref<toy::Hit>, arenaedm::mem::Ref<toy::Cluster>>), "", "payload") \
    m(2, window, (float), "[4]", "window")

#define _M_toy_Event_fields(m) \
    m(0, run, (int), "", "run") \
    m(1, truth, (arenaedm::mem::Ref<toy::Hit>), "", "truth") \
    m(2, hits, (arenaedm::Map<DetKey, toy::Hit, arenaedm::MapTag::sparse>), "", "hits") \
    m(3, clusters, (arenaedm::Map<DetKey, toy::Cluster, arenaedm::MapTag::sparse_ambig>), "", "clusters") \
    m(4, scores, (arenaedm::Map<std::size_t, toy::Score, arenaedm::MapTag::ordered>), "", "scores")

namespace arenaedm {
namespace mem {
template<> struct PoolTraits<toy::Hit> { static constexpr int id = 0; };
template<> struct PoolTraits<toy::Cluster> { static constexpr int id = 1; };
template<> struct PoolTraits<toy::Score> { static constexpr int id = 2; };
template<> struct PoolTraits<toy::Raw> { static constexpr int id = 3; };
template<> struct PoolTraits<toy::Event> { static constexpr int id = 4; };
}  // namespace mem

namespace edm {
template<> struct Traits<toy::Hit> {
    static constexpr char typeName[] = "Hit";
    template<typename CallableT, typename ObjectT = toy::Hit>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        _M_toy_Hit_fields(_M_arenaedm_traits_visit)
    }
};
template<> struct Traits<toy::Cluster> {
    static constexpr char typeName[] = "Cluster";
    template<typename CallableT, typename ObjectT = toy::Cluster>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        _M_toy_Cluster_fields(_M_arenaedm_traits_visit)
    }
};
template<> struct Traits<toy::Score> {
    static constexpr char typeName[] = "Score";
    template<typename CallableT, typename ObjectT = toy::Score>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        _M_toy_Score_fields(_M_arenaedm_traits_visit)
    }
};
template<> struct Traits<toy::Raw> {
    static constexpr char typeName[] = "Raw";
    template<typename CallableT, typename ObjectT = toy::Raw>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        _M_toy_Raw_fields(_M_arenaedm_traits_visit)
    }
};
template<> struct Traits<toy::Event> {
    static constexpr char typeName[] = "Event";
    template<typename CallableT, typename ObjectT = toy::Event>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        _M_toy_Event_fields(_M_arenaedm_traits_visit)
    }
};
}  // namespace edm
}  // namespace arenaedm

TEST(Identity, AssignsStableIDsAndRejectsUnknownReads) {
    toy::Hit a, b;
    arenaedm::edm::WriteIndex<toy::Hit> write;
    arenaedm::edm::ObjectID idA = 0, idA2 = 0, idB = 0;
    EXPECT_TRUE(write.insert(&a, idA));
    EXPECT_FALSE(write.insert(&a, idA2));
    EXPECT_EQ(idA, idA2);
    EXPECT_TRUE(write.insert(&b, idB));
    EXPECT_NE(idA, idB);
    EXPECT_EQ(write.id_of(&a), idA);

    arenaedm::edm::ReadIndex<toy::Hit> read;
    auto ref = std::make_shared<toy::Hit>();
    read.insert(idA, ref);
    EXPECT_EQ(read.get(idA).get(), ref.get());
    EXPECT_THROW(read.get(99), arenaedm::Error);
}

TEST(Visitor, RoundTripsSharedHitsUnionsVectorsAndSelfRefs) {
    arenaedm::mem::MemoryBlock block(1 << 16);
    arenaedm::LocalMemory lmem(block);

    auto event = lmem.create<toy::Event>(lmem);
    event->run = 12;
    auto hit = lmem.create<toy::Hit>(lmem);
    hit->id = DetKey{7};
    hit->energy = 3.5;
    event->truth = hit;
    event->hits.emplace(DetKey{7}, hit);

    auto cluster = lmem.create<toy::Cluster>(lmem);
    cluster->hits.emplace(DetKey{7}, hit);
    event->clusters.emplace(DetKey{1}, cluster);

    auto parent = lmem.create<toy::Score>(lmem);
    parent->value = 1.0;
    auto child = lmem.create<toy::Score>(lmem);
    child->value = 2.0;
    child->parent = parent;
    event->scores.emplace(0, child);

    auto raw = lmem.create<toy::Raw>(lmem);
    raw->samples.push_back(4);
    raw->samples.push_back(5);
    raw->window[2] = 1.5f;
    raw->payload = hit;

    arenaedm::edm::MemoryCodec codec;
    codec.bind<toy::Hit>();
    codec.bind<toy::Cluster>();
    codec.bind<toy::Score>();
    codec.bind<toy::Raw>();
    codec.bind<toy::Event>();

    auto bytes = codec.write(*event);
    auto rawBytes = codec.write(*raw);

    arenaedm::mem::MemoryBlock block2(1 << 16);
    arenaedm::LocalMemory lmem2(block2);
    auto restored = codec.read<toy::Event>(bytes, lmem2);

    ASSERT_TRUE(restored);
    EXPECT_EQ(restored->run, 12);
    ASSERT_TRUE(restored->truth);
    EXPECT_DOUBLE_EQ(restored->truth->energy, 3.5);
    ASSERT_EQ(restored->hits.size(), 1u);
    EXPECT_EQ(restored->hits.begin()->second.get(), restored->truth.get());
    ASSERT_EQ(restored->clusters.size(), 1u);
    auto restoredCluster = restored->clusters.begin()->second;
    ASSERT_EQ(restoredCluster->hits.size(), 1u);
    EXPECT_EQ(restoredCluster->hits.begin()->second.get(), restored->truth.get());
    ASSERT_EQ(restored->scores.size(), 1u);
    auto restoredScore = restored->scores.begin()->second;
    EXPECT_DOUBLE_EQ(restoredScore->value, 2.0);
    ASSERT_TRUE(restoredScore->parent);
    EXPECT_DOUBLE_EQ(restoredScore->parent->value, 1.0);

    auto restoredRaw = codec.read<toy::Raw>(rawBytes, lmem2);
    ASSERT_EQ(restoredRaw->samples.size(), 2u);
    EXPECT_EQ(restoredRaw->samples[1], 5);
    EXPECT_FLOAT_EQ(restoredRaw->window[2], 1.5f);
    ASSERT_TRUE(std::holds_alternative<arenaedm::mem::Ref<toy::Hit>>(restoredRaw->payload));
    EXPECT_DOUBLE_EQ(std::get<arenaedm::mem::Ref<toy::Hit>>(restoredRaw->payload)->energy, 3.5);

    event->truth.reset();
    auto nullBytes = codec.write(*event);
    auto restoredNull = codec.read<toy::Event>(nullBytes, lmem2);
    EXPECT_FALSE(restoredNull->truth);
    EXPECT_EQ(restoredNull->hits.begin()->second.get(),
              restoredNull->clusters.begin()->second->hits.begin()->second.get());
}
