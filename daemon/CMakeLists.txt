find_package(Qt6 REQUIRED COMPONENTS Core Network)

add_library(peacepipe_daemon_core STATIC
  src/audio_router.cpp
  src/control_server.cpp
  src/dsp_engine.cpp
  src/paths.cpp
  src/pipewire_graph.cpp
  src/playback_recorder.cpp
  src/playback_recorder.h
  src/audio_router.h
  src/channel_layout.h
  src/control_server.h
  src/dsp_engine.h
  src/pipewire_graph.h
)
target_include_directories(peacepipe_daemon_core PUBLIC src)
target_link_libraries(peacepipe_daemon_core PUBLIC
  peacepipe_client
  peacepipe_dsp
  peacepipe_compat
  Qt6::Core Qt6::Network
  PkgConfig::PIPEWIRE PkgConfig::SPA)
target_compile_options(peacepipe_daemon_core PRIVATE -Wall -Wextra)

add_executable(peacepiped main.cpp)
target_link_libraries(peacepiped PRIVATE peacepipe_daemon_core)

add_executable(peacepipe-ctl cli.cpp)
target_link_libraries(peacepipe-ctl PRIVATE peacepipe_client Qt6::Core Qt6::Network)

include(GNUInstallDirs)
install(TARGETS peacepiped peacepipe-ctl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
# Resolve the final prefix at install time too. --stage --no-build can
# legitimately reuse a build tree configured for a different home directory.
set(service_bindir "${CMAKE_INSTALL_BINDIR}")
if(NOT IS_ABSOLUTE "${service_bindir}")
  set(service_bindir "\${CMAKE_INSTALL_PREFIX}/${service_bindir}")
endif()
install(CODE "
  set(CMAKE_INSTALL_FULL_BINDIR \"${service_bindir}\")
  configure_file(\"${CMAKE_CURRENT_SOURCE_DIR}/peacepipe.service.in\"
                 \"${CMAKE_CURRENT_BINARY_DIR}/peacepipe.service\" @ONLY)
")
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/peacepipe.service
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/systemd/user)

if(BUILD_TESTING)
  add_subdirectory(tests)
endif()