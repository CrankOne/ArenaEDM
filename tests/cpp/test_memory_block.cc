#include "arenaedm/mem/memory_block.hh"

#include <cstdint>
#include <iostream>

int main() {
    arenaedm::mem::MemoryBlock block(256);

    int * a = block.acquire<int>(2);
    double * b = block.acquire<double>(1);
    if(reinterpret_cast<std::uintptr_t>(b) % alignof(double) != 0) {
        std::cerr << "double allocation is not aligned\n";
        return 1;
    }
    a[0] = 1;
    a[1] = 2;
    b[0] = 3.5;
    if(block.used() == 0) {
        std::cerr << "expected the block cursor to advance\n";
        return 1;
    }

    block.reset();
    if(block.used() != 0) {
        std::cerr << "reset did not rewind the block\n";
        return 1;
    }

    try {
        block.acquire<char>(1024);
        std::cerr << "expected MemoryBlockExhausted\n";
        return 1;
    } catch(const arenaedm::mem::MemoryBlockExhausted & e) {
        if(e.capacity != 256) {
            std::cerr << "unexpected capacity " << e.capacity << "\n";
            return 1;
        }
    }
    return 0;
}
