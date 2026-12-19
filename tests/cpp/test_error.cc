#include "arenaedm/error.hh"

#include <cstring>
#include <iostream>

int main() {
    try {
        arenaedm::raise("block %p exhausted after %zu bytes", static_cast<void *>(nullptr), size_t(16));
        std::cerr << "expected arenaedm::Error\n";
        return 1;
    } catch(const arenaedm::Error & e) {
        if(!std::strstr(e.what(), "exhausted after 16 bytes")) {
            std::cerr << "unexpected message: " << e.what() << "\n";
            return 1;
        }
    }
    return 0;
}
