#include "toy_event.hh"

#include "arenaedm/io/root_codec.hh"

#include <gtest/gtest.h>

#include <cstdio>
#include <string>

namespace {

std::string temp_root_path(const char * stem, arenaedm::edm::RootFormat format) {
    const char * tag = format == arenaedm::edm::RootFormat::TTree ? "ttree" : "rntuple";
    return std::string("/tmp/arenaedm-") + stem + "-" + tag + ".root";
}

const arenaedm::edm::RootFormat kRootFormats[] = {
    arenaedm::edm::RootFormat::TTree,
    arenaedm::edm::RootFormat::RNTuple
};

void bind_toy(arenaedm::edm::RootCodec & codec) {
    codec.bind<toy::Hit>();
    codec.bind<toy::Cluster>();
    codec.bind<toy::Score>();
    codec.bind<toy::Raw>();
    codec.bind<toy::Event>();
}

}  // namespace

TEST(RootIO, RoundTripsSharedHitsUnionsVectorsAndSelfRefs) {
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

    for(auto format : kRootFormats) {
        arenaedm::edm::RootCodec codec;
        codec.set_format(format);
        bind_toy(codec);

        const std::string eventPath = temp_root_path("event", format);
        const std::string rawPath = temp_root_path("raw", format);
        codec.write(eventPath, *event);
        codec.write(rawPath, *raw);

        arenaedm::mem::MemoryBlock block2(1 << 16);
        arenaedm::LocalMemory lmem2(block2);
        auto restored = codec.read<toy::Event>(eventPath, lmem2);

        ASSERT_TRUE(restored);
        EXPECT_EQ(restored->run, 12);
        ASSERT_TRUE(restored->truth);
        EXPECT_EQ(restored->truth->id.id, 7);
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

        auto restoredRaw = codec.read<toy::Raw>(rawPath, lmem2);
        ASSERT_EQ(restoredRaw->samples.size(), 2u);
        EXPECT_EQ(restoredRaw->samples[1], 5);
        EXPECT_FLOAT_EQ(restoredRaw->window[2], 1.5f);
        ASSERT_TRUE(std::holds_alternative<arenaedm::mem::Ref<toy::Hit>>(restoredRaw->payload));
        EXPECT_DOUBLE_EQ(std::get<arenaedm::mem::Ref<toy::Hit>>(restoredRaw->payload)->energy, 3.5);

        event->truth.reset();
        const std::string nullPath = temp_root_path("null-truth", format);
        codec.write(nullPath, *event);
        auto restoredNull = codec.read<toy::Event>(nullPath, lmem2);
        EXPECT_FALSE(restoredNull->truth);
        EXPECT_EQ(restoredNull->hits.begin()->second.get(),
                  restoredNull->clusters.begin()->second->hits.begin()->second.get());
        event->truth = hit;

        std::remove(eventPath.c_str());
        std::remove(rawPath.c_str());
        std::remove(nullPath.c_str());
    }
}

TEST(RootIO, StreamsSeveralEventsFromOneFile) {
    for(auto format : kRootFormats) {
        const std::string path = temp_root_path("stream", format);
        arenaedm::edm::RootCodec codec;
        codec.set_format(format);
        bind_toy(codec);

        {
            arenaedm::mem::MemoryBlock block(1 << 16);
            arenaedm::LocalMemory lmem(block);
            codec.open_output(path);
            for(int run = 1; run <= 2; ++run) {
                auto event = lmem.create<toy::Event>(lmem);
                event->run = run;
                auto hit = lmem.create<toy::Hit>(lmem);
                hit->id = DetKey{run};
                hit->energy = 1.5 * run;
                event->truth = hit;
                event->hits.emplace(DetKey{run}, hit);
                codec.write_event(*event);
                lmem.reset();
                block.reset();
            }
            codec.close_output();
        }

        codec.open_input(path);
        EXPECT_EQ(codec.n_events(), 2);
        EXPECT_EQ(codec.format(), format);

        arenaedm::mem::MemoryBlock block(1 << 16);
        arenaedm::LocalMemory lmem(block);
        auto first = codec.read_event<toy::Event>(lmem);
        ASSERT_TRUE(first);
        EXPECT_EQ(first->run, 1);
        EXPECT_DOUBLE_EQ(first->truth->energy, 1.5);

        lmem.reset();
        block.reset();
        auto second = codec.read_event<toy::Event>(lmem);
        ASSERT_TRUE(second);
        EXPECT_EQ(second->run, 2);
        EXPECT_DOUBLE_EQ(second->truth->energy, 3.0);

        lmem.reset();
        block.reset();
        EXPECT_FALSE(codec.read_event<toy::Event>(lmem));
        codec.close_input();
        std::remove(path.c_str());
    }
}
