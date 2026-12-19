find_package(GTest REQUIRED)
include(GoogleTest)

add_executable(arenaedm-unittests
    cpp/test_error.cc
    cpp/test_version.cc
    cpp/test_memory_block.cc
    cpp/test_pools.cc
    cpp/test_mapping.cc
    cpp/test_reset.cc
    cpp/test_xmacro.cc
    cpp/test_visitor.cc
)
target_link_libraries(arenaedm-unittests
    PRIVATE
        ArenaEDM::arenaedm
        GTest::gtest_main
)
arenaedm_enable_coverage(arenaedm-unittests)

gtest_discover_tests(arenaedm-unittests)
