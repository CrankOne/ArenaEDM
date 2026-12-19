#pragma once

#include "arenaedm/config.hh"

namespace arenaedm {

const char * version_string() noexcept;
int version_major() noexcept;
int version_minor() noexcept;
int version_patch() noexcept;

}  // namespace arenaedm
