find_package(Qt6 REQUIRED COMPONENTS Core Network Test)

add_executable(peacepipe_dsp_engine_probe
  dsp_engine_probe.cpp
)
target_link_libraries(peacepipe_dsp_engine_probe PRIVATE
  peacepipe_daemon_core
  Qt6::Core)
set_target_properties(peacepipe_dsp_engine_probe PROPERTIES EXCLUDE_FROM_ALL TRUE)
add_executable(peacepipe_daemon_tests
  daemon_tests.cpp
)
target_link_libraries(peacepipe_daemon_tests PRIVATE
  peacepipe_daemon_core
  Qt6::Core
  Qt6::Network
  Qt6::Test
)
add_test(NAME peacepipe_daemon_tests COMMAND peacepipe_daemon_tests)
set_tests_properties(peacepipe_daemon_tests PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
)

add_executable(peacepipe_daemon_bench EXCLUDE_FROM_ALL
  daemon_bench.cpp
)
target_link_libraries(peacepipe_daemon_bench PRIVATE
  peacepipe_daemon_core
  Qt6::Core
)

# Export a synthetic card with one speaker/headphone jack pair in the
# isolated routing fixture. The installed binaries never use this target.
add_executable(peacepipe_jack_probe EXCLUDE_FROM_ALL jack_probe.cpp)
target_link_libraries(peacepipe_jack_probe PRIVATE PkgConfig::PIPEWIRE PkgConfig::SPA)
