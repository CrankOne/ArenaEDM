add_executable(arenaedm-test-error cpp/test_error.cc)
target_link_libraries(arenaedm-test-error PRIVATE ArenaEDM::arenaedm)
add_test(NAME error COMMAND arenaedm-test-error)

add_executable(arenaedm-test-version cpp/test_version.cc)
target_link_libraries(arenaedm-test-version PRIVATE ArenaEDM::arenaedm)
add_test(NAME version COMMAND arenaedm-test-version)
