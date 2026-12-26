# SPDX-License-Identifier: AGPL-3.0-only
cmake_minimum_required(VERSION 3.20)
project(Comfy3DAutoHarness VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(COMFY3D_BUILD_TESTS "Build CTest unit and end-to-end tests" ON)

find_package(PNG REQUIRED)
find_package(JPEG REQUIRED)
find_package(Threads REQUIRED)

add_library(comfy3d_core STATIC
    src/sha256.cpp
    src/json.cpp
    src/process.cpp
    src/config.cpp
    src/http_client.cpp
    src/slicer.cpp
    src/workflow.cpp
    src/comfy_client.cpp
    src/state.cpp
    src/git_sync.cpp
    src/postprocess.cpp
    src/daemon.cpp
)

target_include_directories(comfy3d_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(comfy3d_core PUBLIC PNG::PNG JPEG::JPEG Threads::Threads)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(comfy3d_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(comfy3d-harness src/main.cpp)
target_link_libraries(comfy3d-harness PRIVATE comfy3d_core)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(comfy3d-harness PRIVATE -Wall -Wextra -Wpedantic)
endif()

install(TARGETS comfy3d-harness RUNTIME DESTINATION bin)

if(COMFY3D_BUILD_TESTS)
    enable_testing()

    add_executable(test_core tests/test_core.cpp)
    target_link_libraries(test_core PRIVATE comfy3d_core)
    add_test(NAME test_core COMMAND test_core)

    add_executable(test_slicer tests/test_slicer.cpp)
    target_link_libraries(test_slicer PRIVATE comfy3d_core)
    add_test(NAME test_slicer COMMAND test_slicer)

    add_executable(test_e2e_harness tests/test_e2e_harness.cpp)
    target_link_libraries(test_e2e_harness PRIVATE comfy3d_core)
    add_test(NAME test_e2e_harness COMMAND test_e2e_harness)
endif()
