cmake_minimum_required(VERSION 3.21)
project(Peacepipe VERSION 3.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

include(CTest)
find_package(Qt6 REQUIRED COMPONENTS Core Network DBus)
find_package(PkgConfig REQUIRED)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3)
pkg_check_modules(SPA REQUIRED IMPORTED_TARGET libspa-0.2)

option(PEACEPIPE_BUILD_APP "Build the standalone Peacepipe application" ON)
option(PEACEPIPE_BUILD_DAEMON "Build the native control daemon" ON)
option(PEACEPIPE_INTEGRATION_TESTS "Run live PipeWire signal integration tests" ON)
option(PEACEPIPE_SANITIZERS "Build with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
option(PEACEPIPE_THREAD_SANITIZER "Build with ThreadSanitizer" OFF)

if(PEACEPIPE_SANITIZERS AND PEACEPIPE_THREAD_SANITIZER)
  message(FATAL_ERROR "ASan/UBSan and TSan cannot be combined in one build")
endif()
if(PEACEPIPE_SANITIZERS)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer -O1 -g)
  add_link_options(-fsanitize=address,undefined)
endif()
if(PEACEPIPE_THREAD_SANITIZER)
  add_compile_options(-fsanitize=thread -fno-omit-frame-pointer -O1 -g)
  add_link_options(-fsanitize=thread)
endif()
set(PEACEPIPE_DSP_BUILD_TESTS ON CACHE BOOL "Build DSP tests" FORCE)
set(PEACEPIPE_COMPAT_BUILD_TESTS ON CACHE BOOL "Build compatibility tests" FORCE)

add_subdirectory(dsp)
add_subdirectory(compat)
add_subdirectory(core)
add_subdirectory(core/tests)
if(PEACEPIPE_BUILD_DAEMON)
  add_subdirectory(daemon)
endif()
if(PEACEPIPE_BUILD_APP)
  add_subdirectory(app)
endif()
if(BUILD_TESTING AND PEACEPIPE_INTEGRATION_TESTS)
  add_test(NAME dsp_signal_path
           COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/dsp-signal-test.sh)
  set_tests_properties(dsp_signal_path PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 60
    ENVIRONMENT "PEACEPIPE_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR};PEACEPIPE_BUILD_DIR=${CMAKE_BINARY_DIR}")
  add_test(NAME routing_signal_path
           COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/routing-signal-test.sh)
  set_tests_properties(routing_signal_path PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 120
    ENVIRONMENT "PEACEPIPE_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR};PEACEPIPE_BUILD_DIR=${CMAKE_BINARY_DIR}")
  add_test(NAME routing_multichannel
           COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/routing-signal-test.sh)
  set_tests_properties(routing_multichannel PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 150
    ENVIRONMENT "PEACEPIPE_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR};PEACEPIPE_BUILD_DIR=${CMAKE_BINARY_DIR};PEACEPIPE_TEST_CHANNELS=5")
  add_test(NAME ipc_latency
           COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/ipc-latency-test.py)
  set_tests_properties(ipc_latency PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 60
    ENVIRONMENT "PEACEPIPE_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR};PEACEPIPE_BUILD_DIR=${CMAKE_BINARY_DIR}")
  add_test(NAME control_plane_soak
           COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/soak-test.py)
  set_tests_properties(control_plane_soak PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 90
    ENVIRONMENT "PEACEPIPE_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR};PEACEPIPE_BUILD_DIR=${CMAKE_BINARY_DIR};PEACEPIPE_SOAK_SECONDS=30")
  add_test(NAME quick_panel_load
           COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/quick-panel-test.sh)
  set_tests_properties(quick_panel_load PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 60
    ENVIRONMENT "PEACEPIPE_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}")
  add_test(NAME installer_lifecycle
           COMMAND ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/install-lifecycle-test.sh)
  set_tests_properties(installer_lifecycle PROPERTIES
    SKIP_RETURN_CODE 77
    TIMEOUT 90
    ENVIRONMENT "PEACEPIPE_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR};PEACEPIPE_BUILD_DIR=${CMAKE_BINARY_DIR}")
endif()

include(GNUInstallDirs)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/peacepipe)
install(FILES LICENSES/Omarchy-App-Templates-MIT.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/peacepipe)
install(DIRECTORY quick/ DESTINATION ${CMAKE_INSTALL_DATADIR}/peacepipe/quick)