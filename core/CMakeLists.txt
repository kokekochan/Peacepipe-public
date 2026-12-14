cmake_minimum_required(VERSION 3.21)
find_package(Qt6 REQUIRED COMPONENTS Core Network)

add_library(peacepipe_client STATIC
  src/models.cpp
  src/state_store.cpp
  src/ipc_client.cpp
  include/peacepipe/models.h
  include/peacepipe/state_store.h
  include/peacepipe/ipc_client.h
)
qt_add_resources(peacepipe_client "eq_presets" PREFIX "/peacepipe" FILES builtin-presets.json)
target_include_directories(peacepipe_client PUBLIC include)
target_link_libraries(peacepipe_client PUBLIC Qt6::Core Qt6::Network)
target_compile_options(peacepipe_client PRIVATE -Wall -Wextra -Wpedantic)