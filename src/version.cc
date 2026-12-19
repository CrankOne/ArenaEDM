#include "arenaedm/version.hh"

namespace arenaedm {

const char * version_string() noexcept {
    return _M_arenaedm_version_string;
}

int version_major() noexcept {
    return _M_arenaedm_version_major;
}

int version_minor() noexcept {
    return _M_arenaedm_version_minor;
}

int version_patch() noexcept {
    return _M_arenaedm_version_patch;
}

}  // namespace arenaedm
