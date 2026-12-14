cmake_minimum_required(VERSION 3.16)

project(peacepipe_compat LANGUAGES CXX)

add_library(peacepipe_compat STATIC
    src/Document.cpp
    src/ApoParser.cpp
    src/PeaceParser.cpp
    src/Parser.cpp
)
add_library(peacepipe::compat ALIAS peacepipe_compat)

target_compile_features(peacepipe_compat PUBLIC cxx_std_17)
set_target_properties(peacepipe_compat PROPERTIES
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(peacepipe_compat
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(PEACEPIPE_COMPAT_BUILD_TESTS_DEFAULT ON)
else()
    set(PEACEPIPE_COMPAT_BUILD_TESTS_DEFAULT OFF)
endif()
option(PEACEPIPE_COMPAT_BUILD_TESTS
       "Build peacepipe compatibility tests"
       ${PEACEPIPE_COMPAT_BUILD_TESTS_DEFAULT})

if(PEACEPIPE_COMPAT_BUILD_TESTS)
    enable_testing()
    if(NOT TARGET GTest::gtest OR NOT TARGET GTest::gtest_main)
        find_package(GTest REQUIRED)
    endif()
    include(GoogleTest)

    add_executable(peacepipe_compat_tests
        tests/test_compat.cpp
    )
    target_link_libraries(peacepipe_compat_tests
        PRIVATE
            peacepipe_compat
            GTest::gtest
            GTest::gtest_main
    )
    target_compile_definitions(peacepipe_compat_tests PRIVATE
        PEACEPIPE_COMPAT_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data"
    )
    gtest_discover_tests(peacepipe_compat_tests
        DISCOVERY_TIMEOUT 30
    )
endif()