#pragma once

#include "arenaedm/mem/ref.hh"

#include <limits>
#include <type_traits>
#include <utility>
#include <variant>

namespace arenaedm {
namespace edm {
namespace detail {

template<typename T, typename = void>
struct has_clear : std::false_type {};

template<typename T>
struct has_clear<T, std::void_t<decltype(std::declval<T &>().clear())>>
    : std::true_type {};

}  // namespace detail

template<typename T>
typename std::enable_if<std::numeric_limits<T>::has_quiet_NaN>::type
reset_arithmetic_value(T & v) {
    v = std::numeric_limits<T>::quiet_NaN();
}

template<typename T>
typename std::enable_if<!std::numeric_limits<T>::has_quiet_NaN>::type
reset_arithmetic_value(T & v) {
    v = std::numeric_limits<T>::min();
}

template<typename T>
typename std::enable_if<std::is_arithmetic<T>::value>::type
reset(T & v) {
    reset_arithmetic_value(v);
}

template<typename T>
typename std::enable_if<std::is_array<T>::value>::type
reset(T & v) {
    for(std::size_t i = 0; i < std::extent<T>::value; ++i) {
        reset(v[i]);
    }
}

template<typename T>
void reset(mem::Ref<T> & ref) {
    ref.reset();
}

template<typename T>
void reset(T *& ptr) {
    ptr = nullptr;
}

template<typename... ArgsT>
void reset(std::variant<std::monostate, ArgsT...> & v) {
    v = std::monostate{};
}

template<typename T>
typename std::enable_if<
        detail::has_clear<T>::value
        && !std::is_array<T>::value
        && !std::is_arithmetic<T>::value
    >::type
reset(T & v) {
    v.clear();
}

}  // namespace edm
}  // namespace arenaedm
