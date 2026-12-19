#include "arenaedm/version.hh"

namespace arenaedm {

const char * version_string() noexcept {
    return ARENAEDM_VERSION_STRING;
}

int version_major() noexcept {
    return ARENAEDM_VERSION_MAJOR;
}

int version_minor() noexcept {
    return ARENAEDM_VERSION_MINOR;
}

int version_patch() noexcept {
    return ARENAEDM_VERSION_PATCH;
}

}  // namespace arenaedm
