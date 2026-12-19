cmake_minimum_required(VERSION 3.16)
project(ArenaEDM VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(ARENAEDM_BUILD_TESTS "Build ArenaEDM unit tests" ON)
option(ARENAEDM_ENABLE_COVERAGE "Instrument the C++ library and tests for coverage" OFF)
option(ARENAEDM_WITH_ROOT "Build the optional ROOT I/O codec" OFF)
option(ARENAEDM_WITH_AVRO "Build the optional Avro I/O codec" OFF)
option(ARENAEDM_WITH_HDF5 "Build the optional HDF5 I/O codec" OFF)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/Coverage.cmake)

configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/include/arenaedm/config.hh.in
    ${CMAKE_CURRENT_BINARY_DIR}/include/arenaedm/config.hh
    @ONLY
)

add_library(arenaedm
    src/error.cc
    src/version.cc
)
add_library(ArenaEDM::arenaedm ALIAS arenaedm)

target_include_directories(arenaedm
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

target_compile_features(arenaedm PUBLIC cxx_std_17)
arenaedm_enable_coverage(arenaedm)

set_target_properties(arenaedm PROPERTIES
    OUTPUT_NAME arenaedm
    VERSION ${PROJECT_VERSION}
    SOVERSION 0
    POSITION_INDEPENDENT_CODE ON
)

if(ARENAEDM_WITH_ROOT)
    list(APPEND CMAKE_PREFIX_PATH "$ENV{ROOTSYS}")
    find_package(ROOT REQUIRED)
    message(STATUS "ArenaEDM: ROOT I/O enabled (${ROOT_VERSION})")
    # ROOT codec sources are added when the visitor backend lands.
    # This ROOT build requires C++20; keep that requirement on the codec
    # target, not on the core library.
endif()

if(ARENAEDM_WITH_AVRO)
    message(FATAL_ERROR "ARENAEDM_WITH_AVRO is reserved; the Avro codec is not implemented yet.")
endif()

if(ARENAEDM_WITH_HDF5)
    message(FATAL_ERROR "ARENAEDM_WITH_HDF5 is reserved; the HDF5 codec is not implemented yet.")
endif()

if(ARENAEDM_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
    if(ARENAEDM_ENABLE_COVERAGE)
        arenaedm_add_coverage_target()
    endif()
elseif(ARENAEDM_ENABLE_COVERAGE)
    message(FATAL_ERROR "ARENAEDM_ENABLE_COVERAGE requires ARENAEDM_BUILD_TESTS=ON")
endif()

install(TARGETS arenaedm
    EXPORT ArenaEDMTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(DIRECTORY include/arenaedm
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILES_MATCHING PATTERN "*.hh"
)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/include/arenaedm/config.hh
    DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/arenaedm
)

install(EXPORT ArenaEDMTargets
    FILE ArenaEDMTargets.cmake
    NAMESPACE ArenaEDM::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ArenaEDM
)

configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/ArenaEDMConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/ArenaEDMConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ArenaEDM
)
write_basic_package_version_file(
    ${CMAKE_CURRENT_BINARY_DIR}/ArenaEDMConfigVersion.cmake
    VERSION ${PROJECT_VERSION}
    COMPATIBILITY SameMajorVersion
)
install(FILES
    ${CMAKE_CURRENT_BINARY_DIR}/ArenaEDMConfig.cmake
    ${CMAKE_CURRENT_BINARY_DIR}/ArenaEDMConfigVersion.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/ArenaEDM
)
