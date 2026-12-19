#pragma once

#include "arenaedm/mem/allocator.hh"
#include "arenaedm/mem/memory_block.hh"
#include "arenaedm/mem/ref.hh"

#include <cstddef>
#include <map>
#include <type_traits>
#include <unordered_map>
#include <vector>

namespace arenaedm {

struct MapTag {
    enum Code {
        ordered = 0x1,
        sparse = 0x2,
        ambig = 0x4,
        ordered_sparse = ordered | sparse,
        ordered_ambig = ordered | ambig,
        sparse_ambig = sparse | ambig,
        sparse_ambig_ordered = sparse | ambig | ordered,
    };
};

namespace mem {
namespace detail {

template<typename T>
struct is_plain_value
    : std::integral_constant<bool,
          std::is_standard_layout<T>::value && std::is_trivial<T>::value>
    {};

}  // namespace detail
}  // namespace mem

template<typename KeyT
        , typename ValueT
        , MapTag::Code Tag
        , typename StrategyT = mem::MemoryBlock
        , typename Enable = void
        >
struct MapTraits;

/// Ordered, dense, non-plain values use std::map.
template<typename KeyT, typename ValueT, typename StrategyT>
struct MapTraits<KeyT, ValueT, MapTag::ordered, StrategyT,
        typename std::enable_if<!mem::detail::is_plain_value<ValueT>::value>::type> {
    static constexpr int mapTag = MapTag::ordered;
    using type = std::map<KeyT, ValueT, std::less<KeyT>,
            mem::Allocator<std::pair<const KeyT, ValueT>, StrategyT>>;
};

/// Linear enumerated unambiguous collections, ordered with size_t keys of
/// plain values, use std::vector.
template<typename ValueT, typename StrategyT>
struct MapTraits<std::size_t, ValueT, MapTag::ordered, StrategyT,
        typename std::enable_if<mem::detail::is_plain_value<ValueT>::value>::type> {
    static constexpr int mapTag = MapTag::ordered;
    using type = std::vector<ValueT, mem::Allocator<ValueT, StrategyT>>;
};

template<typename KeyT, typename ValueT, typename StrategyT>
struct MapTraits<KeyT, ValueT, MapTag::sparse, StrategyT> {
    static constexpr int mapTag = MapTag::sparse;
    using type = std::unordered_map<KeyT, ValueT, std::hash<KeyT>, std::equal_to<KeyT>,
            mem::Allocator<std::pair<const KeyT, ValueT>, StrategyT>>;
};

template<typename KeyT, typename ValueT, typename StrategyT>
struct MapTraits<KeyT, ValueT, MapTag::ambig, StrategyT> {
    static constexpr int mapTag = MapTag::ambig;
    using type = std::unordered_multimap<KeyT, ValueT, std::hash<KeyT>, std::equal_to<KeyT>,
            mem::Allocator<std::pair<const KeyT, ValueT>, StrategyT>>;
};

template<typename KeyT, typename ValueT, typename StrategyT>
struct MapTraits<KeyT, ValueT, MapTag::ordered_sparse, StrategyT> {
    static constexpr int mapTag = MapTag::ordered_sparse;
    using type = std::map<KeyT, ValueT, std::less<KeyT>,
            mem::Allocator<std::pair<const KeyT, ValueT>, StrategyT>>;
};

template<typename KeyT, typename ValueT, typename StrategyT>
struct MapTraits<KeyT, ValueT, MapTag::ordered_ambig, StrategyT> {
    static constexpr int mapTag = MapTag::ordered_ambig;
    using type = std::multimap<KeyT, ValueT, std::less<KeyT>,
            mem::Allocator<std::pair<const KeyT, ValueT>, StrategyT>>;
};

template<typename KeyT, typename ValueT, typename StrategyT>
struct MapTraits<KeyT, ValueT, MapTag::sparse_ambig, StrategyT> {
    static constexpr int mapTag = MapTag::sparse_ambig;
    using type = std::unordered_multimap<KeyT, ValueT, std::hash<KeyT>, std::equal_to<KeyT>,
            mem::Allocator<std::pair<const KeyT, ValueT>, StrategyT>>;
};

template<typename KeyT, typename ValueT, typename StrategyT>
struct MapTraits<KeyT, ValueT, MapTag::sparse_ambig_ordered, StrategyT> {
    static constexpr int mapTag = MapTag::sparse_ambig_ordered;
    using type = std::multimap<KeyT, ValueT, std::less<KeyT>,
            mem::Allocator<std::pair<const KeyT, ValueT>, StrategyT>>;
};

/// Collection of Ref<ValueT> keyed by KeyT, using the default MemoryBlock strategy.
template<typename KeyT, typename ValueT, MapTag::Code Tag,
         typename StrategyT = mem::MemoryBlock>
using Map = typename MapTraits<KeyT, mem::Ref<ValueT>, Tag, StrategyT>::type;

}  // namespace arenaedm
