find_package(Qt6 REQUIRED COMPONENTS Gui Qml Quick QuickControls2 Test)

file(GLOB peacepipe_app_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM peacepipe_app_sources ${CMAKE_CURRENT_SOURCE_DIR}/src/main.cpp)
add_library(peacepipe_app_core STATIC ${peacepipe_app_sources})
target_include_directories(peacepipe_app_core PUBLIC src)
# The installed widget and the embedded QML share the same brand file.
set(brand_file "${CMAKE_CURRENT_SOURCE_DIR}/../quick/Brand.js")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${brand_file}")
file(STRINGS "${brand_file}" brand_line REGEX "^var blue = ")
string(REGEX MATCH "#[0-9a-fA-F]+" brand_color "${brand_line}")
string(LENGTH "${brand_color}" brand_length)
if(NOT brand_length EQUAL 7)
  message(FATAL_ERROR "Expected a six-digit blue token in quick/Brand.js")
endif()
string(SUBSTRING "${brand_color}" 1 6 brand_rgb)
target_compile_definitions(peacepipe_app_core PRIVATE PEACEPIPE_BRAND_RGB=0x${brand_rgb})
target_link_libraries(peacepipe_app_core PUBLIC
  peacepipe_client
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(peacepipe_app_core PUBLIC -Wall -Wextra)

add_executable(peacepipe src/main.cpp src/resources.qrc)
target_link_libraries(peacepipe PRIVATE peacepipe_app_core)

add_executable(peacepipe_app_tests tests/peacepipe_tests.cpp src/resources.qrc)
target_link_libraries(peacepipe_app_tests PRIVATE peacepipe_app_core Qt6::Test)
add_test(NAME peacepipe_app_tests COMMAND peacepipe_app_tests)
set_tests_properties(peacepipe_app_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

include(GNUInstallDirs)
install(TARGETS peacepipe RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/peacepipe.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/peacepipe.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(DIRECTORY share/icons/hicolor/ DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor)