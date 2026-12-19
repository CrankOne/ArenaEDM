#pragma once

#include <memory>

namespace arenaedm {
namespace mem {

template<typename T>
using Ref = std::shared_ptr<T>;

}  // namespace mem
}  // namespace arenaedm
