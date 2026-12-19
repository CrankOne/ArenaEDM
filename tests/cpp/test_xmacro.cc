#include "arenaedm/arenaedm.hh"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

struct Hit {
    double energy;
    float time;
    int samples[2];
};

#define ARENAEDM_Hit_FIELDS(F)                                                 \
    F(0, energy,  double, "",    "deposited energy")                           \
    F(1, time,    float,  "",    "hit time")                                   \
    F(2, samples, int,    "[2]", "adc samples")

namespace arenaedm {
namespace edm {
template<>
struct Traits<Hit> {
    static constexpr char typeName[] = "Hit";

    template<typename CallableT, typename ObjectT = Hit>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        ARENAEDM_Hit_FIELDS(ARENAEDM_TRAITS_VISIT)
    }
};
}  // namespace edm
}  // namespace arenaedm

struct CollectNames {
    std::vector<std::string> names;
    template<typename T>
    void operator()(const char * id, T &) {
        names.emplace_back(id);
    }
};

int main() {
    int nFields = 0;
#define COUNT_FIELD(index, name, cppType, staticSize, doc) ++nFields;
    ARENAEDM_Hit_FIELDS(COUNT_FIELD)
#undef COUNT_FIELD
    if(nFields != 3) {
        std::cerr << "expected three fields from the X-macro\n";
        return 1;
    }

    Hit hit{1.5, 2.5f, {3, 4}};
    CollectNames collect;
    arenaedm::edm::Traits<Hit>::for_each_attr(collect, hit);
    if(collect.names.size() != 3
            || collect.names[0] != "energy"
            || collect.names[2] != "samples") {
        std::cerr << "traits expansion did not visit Hit fields\n";
        return 1;
    }
    if(std::strcmp(ARENAEDM_X_FIELD_DOC(0, energy, double, "", "deposited energy"),
                   "deposited energy") != 0) {
        std::cerr << "field documentation helper failed\n";
        return 1;
    }
    return 0;
}
