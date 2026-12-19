#pragma once

#include "arenaedm/edm/traits.hh"
#include "arenaedm/mem/ref.hh"

#include <type_traits>
#include <utility>
#include <variant>

namespace arenaedm {
namespace edm {
namespace detail {

template<typename T, typename = void>
struct has_traits : std::false_type {};

template<typename T>
struct has_traits<T, std::void_t<decltype(Traits<T>::typeName)>> : std::true_type {};

template<typename T, typename = void>
struct is_map_like : std::false_type {};

template<typename T>
struct is_map_like<T, std::void_t<
        typename T::key_type,
        typename T::mapped_type,
        typename T::iterator>> : std::true_type {};

template<typename T, typename = void>
struct is_vector_like : std::false_type {};

template<typename T>
struct is_vector_like<T, std::void_t<
        typename T::value_type,
        typename T::allocator_type,
        decltype(std::declval<T &>().push_back(std::declval<typename T::value_type>())),
        decltype(std::declval<T &>().size())>>
    : std::integral_constant<bool, !is_map_like<T>::value> {};

template<typename T>
struct is_ref : std::false_type {};

template<typename T>
struct is_ref<mem::Ref<T>> : std::true_type {};

template<typename T>
struct is_variant : std::false_type {};

template<typename... Ts>
struct is_variant<std::variant<Ts...>> : std::true_type {};

template<typename T>
using bare = typename std::remove_cv<typename std::remove_reference<T>::type>::type;

}  // namespace detail
}  // namespace edm
}  // namespace arenaedm
