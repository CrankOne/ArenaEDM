#include "arenaedm/version.hh"

#include <cstring>
#include <iostream>

int main() {
    if(arenaedm::version_major() != 0 || arenaedm::version_minor() != 1) {
        std::cerr << "unexpected version "
                  << arenaedm::version_string() << "\n";
        return 1;
    }
    if(std::strcmp(arenaedm::version_string(), "0.1.0") != 0) {
        std::cerr << "unexpected version string "
                  << arenaedm::version_string() << "\n";
        return 1;
    }
    return 0;
}
