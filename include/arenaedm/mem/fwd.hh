#pragma once

namespace arenaedm {
namespace mem {

class MemoryBlock;
template<typename T, typename StrategyT> class Allocator;
template<typename T, typename StrategyT> class Pool;
template<typename StrategyT> class Pools;
template<typename T> struct PoolTraits;

}  // namespace mem

using LocalMemory = mem::Pools<mem::MemoryBlock>;

}  // namespace arenaedm
