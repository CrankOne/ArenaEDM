#include "arenaedm/mem/memory_block.hh"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

TEST(MemoryBlock, AllocatesAlignedStorageAndResets) {
    arenaedm::mem::MemoryBlock block(256);

    int * a = block.acquire<int>(2);
    double * b = block.acquire<double>(1);
    ASSERT_NE(a, nullptr);
    ASSERT_NE(b, nullptr);
    EXPECT_EQ(reinterpret_cast<std::uintptr_t>(b) % alignof(double), 0u);

    a[0] = 1;
    a[1] = 2;
    b[0] = 3.5;
    EXPECT_GT(block.used(), 0u);

    block.reset();
    EXPECT_EQ(block.used(), 0u);
    EXPECT_EQ(block.capacity(), 256u);
}

TEST(MemoryBlock, WrapsExternalBuffer) {
    std::vector<char> storage(128);
    arenaedm::mem::MemoryBlock block(storage.data(), storage.size());
    char * p = block.acquire<char>(8);
    ASSERT_NE(p, nullptr);
    EXPECT_EQ(block.data(), storage.data());
}

TEST(MemoryBlock, RejectsEmptyBuffer) {
    EXPECT_THROW(arenaedm::mem::MemoryBlock(nullptr, 16), arenaedm::Error);
    EXPECT_THROW(arenaedm::mem::MemoryBlock(static_cast<std::size_t>(0)),
                 arenaedm::Error);
}

TEST(MemoryBlock, ThrowsWhenExhausted) {
    arenaedm::mem::MemoryBlock block(256);
    try {
        block.acquire<char>(1024);
        FAIL() << "expected MemoryBlockExhausted";
    } catch(const arenaedm::mem::MemoryBlockExhausted & e) {
        EXPECT_EQ(e.capacity, 256u);
        EXPECT_EQ(e.blockPtr, block.data());
    }
}

TEST(MemoryBlock, ReportsRemainingCapacity) {
    arenaedm::mem::MemoryBlock block(64);
    EXPECT_EQ(block.remaining_for<char>(), 64u);
    block.acquire<char>(4);
    EXPECT_LT(block.remaining_for<char>(), 64u);
}

TEST(Allocator, RequiresBoundStrategy) {
    EXPECT_THROW((arenaedm::mem::Allocator<int, arenaedm::mem::MemoryBlock>()),
                 arenaedm::Error);
}
