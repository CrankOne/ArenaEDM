#include "toy_event.hh"

#include <gtest/gtest.h>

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
