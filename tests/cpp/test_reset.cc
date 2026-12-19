#include "arenaedm/arenaedm.hh"

#include <cmath>
#include <iostream>
#include <limits>
#include <variant>
#include <vector>

int main() {
    double x = 1.0;
    arenaedm::edm::reset(x);
    if(!std::isnan(x)) {
        std::cerr << "floating reset should produce NaN\n";
        return 1;
    }

    int n = 7;
    arenaedm::edm::reset(n);
    if(n != std::numeric_limits<int>::min()) {
        std::cerr << "integer reset should produce min()\n";
        return 1;
    }

    double arr[3] = {1, 2, 3};
    arenaedm::edm::reset(arr);
    if(!std::isnan(arr[0]) || !std::isnan(arr[2])) {
        std::cerr << "array reset failed\n";
        return 1;
    }

    arenaedm::mem::Ref<int> ref = std::make_shared<int>(4);
    arenaedm::edm::reset(ref);
    if(ref) {
        std::cerr << "ref reset should drop the handle\n";
        return 1;
    }

    std::variant<std::monostate, int> v = 3;
    arenaedm::edm::reset(v);
    if(!std::holds_alternative<std::monostate>(v)) {
        std::cerr << "variant reset should select monostate\n";
        return 1;
    }

    std::vector<int> seq{1, 2, 3};
    arenaedm::edm::reset(seq);
    if(!seq.empty()) {
        std::cerr << "collection reset should clear the container\n";
        return 1;
    }
    return 0;
}
