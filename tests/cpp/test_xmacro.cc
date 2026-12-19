#include "arenaedm/arenaedm.hh"

#include <gtest/gtest.h>

#include <cstring>
#include <string>
#include <vector>

struct Hit {
    double energy;
    float time;
    int samples[2];
};

#define _M_arenaedm_Hit_fields(m)                                              \
    m(0, energy,  double, "",    "deposited energy")                           \
    m(1, time,    float,  "",    "hit time")                                   \
    m(2, samples, int,    "[2]", "adc samples")

namespace arenaedm {
namespace edm {
template<>
struct Traits<Hit> {
    static constexpr char typeName[] = "Hit";

    template<typename CallableT, typename ObjectT = Hit>
    static void for_each_attr(CallableT & callable, ObjectT & obj) {
        _M_arenaedm_Hit_fields(_M_arenaedm_traits_visit)
    }
};
}  // namespace edm
}  // namespace arenaedm

struct CollectNames {
    std::vector<int> indices;
    std::vector<std::string> names;
    template<typename T>
    void operator()(int index, const char * id, T &) {
        indices.push_back(index);
        names.emplace_back(id);
    }
};

TEST(XMacro, IteratesFieldsAndTraits) {
    int nFields = 0;
#define _M_count_field(index, name, cppType, staticSize, doc) ++nFields;
    _M_arenaedm_Hit_fields(_M_count_field)
#undef _M_count_field
    EXPECT_EQ(nFields, 3);

    Hit hit{1.5, 2.5f, {3, 4}};
    CollectNames collect;
    arenaedm::edm::Traits<Hit>::for_each_attr(collect, hit);
    ASSERT_EQ(collect.names.size(), 3u);
    EXPECT_EQ(collect.names[0], "energy");
    EXPECT_EQ(collect.names[2], "samples");
    ASSERT_EQ(collect.indices.size(), 3u);
    EXPECT_EQ(collect.indices[0], 0);
    EXPECT_EQ(collect.indices[1], 1);
    EXPECT_EQ(collect.indices[2], 2);
    EXPECT_STREQ(_M_arenaedm_x_field_doc(0, energy, double, "", "deposited energy"),
                 "deposited energy");
    EXPECT_EQ(_M_arenaedm_x_field_index(1, time, float, "", "hit time"), 1);
}
