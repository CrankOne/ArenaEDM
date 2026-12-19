#pragma once

#include "arenaedm/edm/xmacro.hh"

namespace arenaedm {
namespace edm {

using StdFloat_t = float;

/// Default traits are undefined. Generated types specialise Traits<T>.
template<typename T, typename = void>
struct Traits;

struct CallableTraitsDefault {
    template<typename ParentT, typename CallableT>
    static CallableT & inherited(CallableT & callable) {
        return callable;
    }

    static const char * attr_id(int, const char * attrName) {
        return attrName;
    }
};

template<typename CallableT>
struct CallableTraits : CallableTraitsDefault {};

}  // namespace edm
}  // namespace arenaedm

/// Field callback used while expanding Traits::for_each_attr.
#define ARENAEDM_TRAITS_VISIT(index, name, cppType, staticSize, doc)            \
    callable(                                                                  \
        ::arenaedm::edm::CallableTraits<CallableT>::attr_id(index, #name),     \
        obj.name);
