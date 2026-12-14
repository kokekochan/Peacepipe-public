cmake_minimum_required(VERSION 3.16)

# Keep the DSP library usable both as a standalone project and through
# add_subdirectory(dsp) from the Peacepipe parent project.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(peacepipe_dsp LANGUAGES CXX)
    set(peacepipe_dsp_standalone ON)
else()
    set(peacepipe_dsp_standalone OFF)
endif()

add_library(peacepipe_dsp STATIC
    src/biquad.cpp
    src/effects.cpp
    src/filter.cpp
    src/response.cpp
)
add_library(peacepipe::dsp ALIAS peacepipe_dsp)

target_compile_features(peacepipe_dsp PUBLIC cxx_std_17)
set_target_properties(peacepipe_dsp PROPERTIES
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ON
)

target_include_directories(peacepipe_dsp
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
)

# Warnings are scoped to this target; no global -Werror is imposed on consumers.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(peacepipe_dsp PRIVATE -Wall -Wextra -Wpedantic -Werror)
endif()

option(PEACEPIPE_DSP_BUILD_TESTS "Build Peacepipe DSP tests" ${peacepipe_dsp_standalone})

if(PEACEPIPE_DSP_BUILD_TESTS)
    enable_testing()
    find_package(GTest REQUIRED)
    include(GoogleTest)

    add_executable(peacepipe_dsp_tests
        tests/test_filter.cpp
        tests/test_biquad.cpp
        tests/test_effects.cpp
        tests/test_response.cpp
    )
    target_link_libraries(peacepipe_dsp_tests
        PRIVATE
            peacepipe_dsp
            GTest::gtest
            GTest::gtest_main
    )
    if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(peacepipe_dsp_tests PRIVATE -Wall -Wextra -Wpedantic -Werror)
    endif()

    gtest_discover_tests(peacepipe_dsp_tests
        DISCOVERY_TIMEOUT 30
    )
endif()
add_executable(peacepipe_dsp_bench EXCLUDE_FROM_ALL
  tests/bench_dsp.cpp
)
target_link_libraries(peacepipe_dsp_bench PRIVATE peacepipe_dsp)
