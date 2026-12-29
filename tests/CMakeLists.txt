cmake_minimum_required(VERSION 3.16)
project(Tests LANGUAGES C CXX)

find_package(Catch2 3 REQUIRED)

include(CTest)
include(Catch)

set(TEST_CONFIG_DIR "${CMAKE_CURRENT_BINARY_DIR}")

add_executable(cp932 unit-tests/core/tjs2/cp932.cpp
    ../cpp/core/utils/encoding/jis2unicode.c)
target_include_directories(cp932 PRIVATE ../cpp/core/utils)
target_link_libraries(cp932 PRIVATE Catch2::Catch2WithMain)
catch_discover_tests(cp932)

add_subdirectory(unit-tests/core/movie)
add_subdirectory(unit-tests/core/visual)
add_subdirectory(unit-tests/core/tjs2)

add_subdirectory(unit-tests/plugins)

set(TEST_FILES_PATH ${CMAKE_CURRENT_SOURCE_DIR}/test_files)
configure_file(test_config.h.in test_config.h)

add_executable(packinone_datapack_test
    unit/plugins/packinone/packinone_datapack_test.cpp
    ../cpp/plugins/packinone_datapack.cpp)
target_include_directories(packinone_datapack_test PRIVATE ../cpp/plugins)
find_package(lz4 CONFIG REQUIRED)
find_package(xxHash CONFIG REQUIRED)
find_package(ZLIB REQUIRED)
target_link_libraries(packinone_datapack_test PRIVATE Catch2::Catch2WithMain
    lz4::lz4 xxHash::xxhash ZLIB::ZLIB)
catch_discover_tests(packinone_datapack_test)
