#pragma once

#include "arenaedm/config.hh"
#include "arenaedm/error.hh"
#include "arenaedm/mem/allocator.hh"
#include "arenaedm/mem/memory_block.hh"
#include "arenaedm/mem/ref.hh"

#include <memory>
#include <utility>
#include <vector>

namespace arenaedm {
namespace mem {

struct AbstractPool {
    virtual void clear() = 0;
    virtual ~AbstractPool() = default;
};

/// Pool of Ref<T> objects allocated from StrategyT.
template<typename T, typename StrategyT>
class Pool : public AbstractPool
           , public std::vector<Ref<T>> {
    Allocator<T, StrategyT> _objAlloc;
public:
    using Parent = std::vector<Ref<T>>;

    Pool(StrategyT & strategy, Allocator<Ref<T>, StrategyT>)
        : _objAlloc(strategy)
        {}

    template<typename... Args>
    Ref<T> create(Args &&... args) {
        auto ptr = std::allocate_shared<T>(
                _objAlloc, std::forward<Args>(args)...);
        this->push_back(ptr);
        return ptr;
    }

    void clear() override { Parent::clear(); }
};

/// Generated specializations provide a unique id for each pooled type.
template<typename T>
struct PoolTraits;

/// Set of type pools bound to one MemoryBlock / strategy instance.
template<typename StrategyT>
class Pools {
    std::vector<std::unique_ptr<AbstractPool>> _pools;
    StrategyT & _strategy;
public:
    explicit Pools(StrategyT & strategy)
        : _pools(static_cast<std::size_t>(_M_arenaedm_max_pools))
        , _strategy(strategy)
        {}

    Pools(const Pools &) = delete;
    Pools & operator=(const Pools &) = delete;

    StrategyT & strategy() noexcept { return _strategy; }
    const StrategyT & strategy() const noexcept { return _strategy; }

    void reset() {
        for(auto & pool : _pools) {
            if(pool) pool->clear();
        }
    }

    template<typename T>
    Pool<T, StrategyT> & pool_of() {
        const int id = PoolTraits<T>::id;
        if(id < 0 || id >= _M_arenaedm_max_pools) {
            raise("pool id %d is outside [0, %d)", id, _M_arenaedm_max_pools);
        }
        auto & slot = _pools[static_cast<std::size_t>(id)];
        if(!slot) {
            slot.reset(new Pool<T, StrategyT>(
                    _strategy, Allocator<Ref<T>, StrategyT>(_strategy)));
        }
        return static_cast<Pool<T, StrategyT> &>(*slot);
    }

    template<typename T>
    operator Allocator<T, StrategyT>() {
        return Allocator<T, StrategyT>(_strategy);
    }

    template<typename T, typename... Args>
    Ref<T> create(Args &&... args) {
        return pool_of<T>().create(std::forward<Args>(args)...);
    }
};

}  // namespace mem

using LocalMemory = mem::Pools<mem::MemoryBlock>;

}  // namespace arenaedm
