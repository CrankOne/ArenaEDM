#include "arenaedm/version.hh"

#include <gtest/gtest.h>

TEST(Version, ReportsConfiguredNumbers) {
    EXPECT_EQ(arenaedm::version_major(), _M_arenaedm_version_major);
    EXPECT_EQ(arenaedm::version_minor(), _M_arenaedm_version_minor);
    EXPECT_EQ(arenaedm::version_patch(), _M_arenaedm_version_patch);
    EXPECT_STREQ(arenaedm::version_string(), _M_arenaedm_version_string);
}
