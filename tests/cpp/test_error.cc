#include "arenaedm/error.hh"

#include <gtest/gtest.h>

#include <string>

TEST(Error, FormatsMessageWithSnprintf) {
    try {
        _M_arenaedm_raise("block %p exhausted after %zu bytes",
                          static_cast<void *>(nullptr), size_t(16));
        FAIL() << "expected arenaedm::Error";
    } catch(const arenaedm::Error & e) {
        EXPECT_NE(std::string(e.what()).find("exhausted after 16 bytes"),
                  std::string::npos)
            << e.what();
    }
}

TEST(Error, NullFormatStillThrows) {
    EXPECT_THROW(arenaedm::raise(nullptr), arenaedm::Error);
}

TEST(Error, ConstructsFromString) {
    arenaedm::Error err(std::string("plain"));
    EXPECT_STREQ(err.what(), "plain");
}
