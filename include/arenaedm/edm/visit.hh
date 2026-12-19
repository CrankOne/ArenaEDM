#pragma once

#include "arenaedm/edm/detect.hh"
#include "arenaedm/edm/identity.hh"
#include "arenaedm/edm/traits.hh"

#include <cstddef>
#include <utility>
#include <variant>

namespace arenaedm {
namespace edm {

/// Walks a compound through Traits<T>::for_each_attr.
template<typename T, typename Visitor>
void walk_attrs(Visitor & visitor, T & obj) {
    Traits<detail::bare<T>>::for_each_attr(visitor, obj);
}

}  // namespace edm
}  // namespace arenaedm
