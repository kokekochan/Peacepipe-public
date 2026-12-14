include(CTest)
find_package(Qt6 REQUIRED COMPONENTS Core Test)

add_executable(peacepipe_core_tests
  core_tests.cpp
  ../include/peacepipe/models.h
  ../include/peacepipe/state_store.h
)
target_link_libraries(peacepipe_core_tests PRIVATE peacepipe_client Qt6::Core Qt6::Test)
add_test(NAME peacepipe_core_tests COMMAND peacepipe_core_tests)
set_tests_properties(peacepipe_core_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)