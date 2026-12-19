#pragma once

#include "arenaedm/error.hh"

#include <cstddef>
#include <type_traits>

namespace arenaedm {
namespace mem {

/// Typed allocator bound to a shared memory strategy such as MemoryBlock.
template<typename T, typename StrategyT>
class Allocator {
    StrategyT * _strategy;
public:
    using value_type = T;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using propagate_on_container_move_assignment = std::true_type;
    using is_always_equal = std::false_type;

    Allocator()
        : _strategy(nullptr)
        {
        raise("allocator is not bound to a memory strategy");
    }

    Allocator(StrategyT & strategy) noexcept
        : _strategy(&strategy)
        {}

    template<typename U>
    Allocator(const Allocator<U, StrategyT> & other) noexcept
        : _strategy(other.strategy())
        {}

    StrategyT * strategy() const noexcept { return _strategy; }

    T * allocate(size_type n) {
        if(!_strategy) {
            raise("allocator is not bound to a memory strategy");
        }
        if(n == 0) return nullptr;
        return _strategy->template acquire<T>(n);
    }

    void deallocate(T *, size_type) noexcept {}

    bool operator==(const Allocator & other) const noexcept {
        return _strategy == other._strategy;
    }
    bool operator!=(const Allocator & other) const noexcept {
        return !(*this == other);
    }
};

}  // namespace mem
}  // namespace arenaedm
