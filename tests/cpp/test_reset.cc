#include "arenaedm/arenaedm.hh"

#include <gtest/gtest.h>

#include <cmath>
#include <limits>
#include <variant>
#include <vector>

TEST(Reset, ArithmeticValues) {
    double x = 1.0;
    arenaedm::edm::reset(x);
    EXPECT_TRUE(std::isnan(x));

    int n = 7;
    arenaedm::edm::reset(n);
    EXPECT_EQ(n, std::numeric_limits<int>::min());
}

TEST(Reset, ArraysRefsPointersVariantsAndCollections) {
    double arr[3] = {1, 2, 3};
    arenaedm::edm::reset(arr);
    EXPECT_TRUE(std::isnan(arr[0]));
    EXPECT_TRUE(std::isnan(arr[2]));

    arenaedm::mem::Ref<int> ref = std::make_shared<int>(4);
    arenaedm::edm::reset(ref);
    EXPECT_FALSE(ref);

    int value = 5;
    int * ptr = &value;
    arenaedm::edm::reset(ptr);
    EXPECT_EQ(ptr, nullptr);

    std::variant<std::monostate, int> v = 3;
    arenaedm::edm::reset(v);
    EXPECT_TRUE(std::holds_alternative<std::monostate>(v));

    std::vector<int> seq{1, 2, 3};
    arenaedm::edm::reset(seq);
    EXPECT_TRUE(seq.empty());
}
