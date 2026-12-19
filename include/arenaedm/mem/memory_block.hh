#pragma once

#include "arenaedm/error.hh"
#include "arenaedm/mem/allocator.hh"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <new>
#include <utility>

namespace arenaedm {
namespace mem {

/// Indicates that a bounded MemoryBlock cannot satisfy an allocation.
class MemoryBlockExhausted : public Error {
public:
    const void * blockPtr;
    const std::size_t capacity;
    const std::size_t requested;

    MemoryBlockExhausted(const void * blockPtr_
                        , std::size_t capacity_
                        , std::size_t requested_
                        , const char * msg)
        : Error(msg)
        , blockPtr(blockPtr_)
        , capacity(capacity_)
        , requested(requested_)
        {}
};

/// Bounded bump allocator. Deallocation is a no-op; reset() rewinds the cursor.
///
/// Objects allocated from the block must be destroyed before reset() or
/// destruction of the block. The block does not grow.
class MemoryBlock {
    char * _block;
    char * _blockEnd;
    char * _cur;
    std::unique_ptr<char[]> _owned;

    static std::size_t align_up(std::uintptr_t value, std::size_t alignment) {
        const std::uintptr_t mask = static_cast<std::uintptr_t>(alignment) - 1;
        return static_cast<std::size_t>((value + mask) & ~mask);
    }

    [[noreturn]] void exhaust(std::size_t requested) const {
        char msg[160];
        std::snprintf(msg, sizeof(msg),
                      "memory block %p of size %zu B depleted by a request of %zu B",
                      static_cast<const void *>(_block),
                      capacity(),
                      requested);
        throw MemoryBlockExhausted(_block, capacity(), requested, msg);
    }
public:
    MemoryBlock(const MemoryBlock &) = delete;
    MemoryBlock & operator=(const MemoryBlock &) = delete;

    /// Wrap an external buffer. The caller keeps ownership of `block`.
    MemoryBlock(void * block, std::size_t nbytes)
        : _block(static_cast<char *>(block))
        , _blockEnd(_block + nbytes)
        , _cur(_block)
        {
        if(!_block || nbytes == 0) {
            raise("memory block requires a non-empty buffer");
        }
    }

    /// Allocate and own a buffer of `nbytes` bytes.
    explicit MemoryBlock(std::size_t nbytes)
        : MemoryBlock(static_cast<void *>(new char[nbytes]), nbytes)
        {
        _owned.reset(_block);
    }

    ~MemoryBlock() = default;

    template<typename T>
    T * acquire(std::size_t n) {
        if(n == 0) return nullptr;
        if(n > (static_cast<std::size_t>(-1) / sizeof(T))) {
            exhaust(n);
        }
        const std::size_t bytes = n * sizeof(T);
        const std::size_t alignment = alignof(T);
        const std::uintptr_t cur = reinterpret_cast<std::uintptr_t>(_cur);
        const std::uintptr_t aligned = align_up(cur, alignment);
        const std::uintptr_t end = reinterpret_cast<std::uintptr_t>(_blockEnd);
        if(aligned < cur || aligned > end || bytes > (end - aligned)) {
            exhaust(bytes);
        }
        _cur = reinterpret_cast<char *>(aligned + bytes);
        return reinterpret_cast<T *>(aligned);
    }

    template<typename T>
    void release(T *, std::size_t) noexcept {}

    template<typename T>
    std::size_t remaining_for() const noexcept {
        const std::uintptr_t cur = reinterpret_cast<std::uintptr_t>(_cur);
        const std::uintptr_t aligned = align_up(cur, alignof(T));
        const std::uintptr_t end = reinterpret_cast<std::uintptr_t>(_blockEnd);
        if(aligned >= end) return 0;
        return static_cast<std::size_t>(end - aligned) / sizeof(T);
    }

    template<typename T>
    Allocator<T, MemoryBlock> of() {
        return Allocator<T, MemoryBlock>(*this);
    }

    void reset() noexcept { _cur = _block; }

    const void * data() const noexcept { return _block; }
    std::size_t capacity() const noexcept {
        return static_cast<std::size_t>(_blockEnd - _block);
    }
    std::size_t used() const noexcept {
        return static_cast<std::size_t>(_cur - _block);
    }
};

}  // namespace mem
}  // namespace arenaedm
