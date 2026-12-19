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
target_include_directories(arenaedm-unittests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/cpp
)
target_link_libraries(arenaedm-unittests
    PRIVATE
        ArenaEDM::arenaedm
        GTest::gtest_main
)
arenaedm_enable_coverage(arenaedm-unittests)

gtest_discover_tests(arenaedm-unittests)

# ROOT round-trip tests are built only when the optional codec is enabled.
if(ARENAEDM_WITH_ROOT)
    add_executable(arenaedm-root-unittests
        cpp/test_root.cc
    )
    target_include_directories(arenaedm-root-unittests
        PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/cpp
    )
    target_compile_features(arenaedm-root-unittests PRIVATE cxx_std_20)
    target_link_libraries(arenaedm-root-unittests
        PRIVATE
            ArenaEDM::arenaedm_root
            GTest::gtest_main
    )
    arenaedm_enable_coverage(arenaedm-root-unittests)
    gtest_discover_tests(arenaedm-root-unittests)
endif()
