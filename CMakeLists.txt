cmake_minimum_required(VERSION 3.20)
project(inf VERSION 1.0
            LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)  # helps VS Code IntelliSense

if(MSVC)
  set(INFSIM_WARNINGS /W4 /permissive-)
else()
  set(INFSIM_WARNINGS -Wall -Wextra -Wpedantic)
endif()

# --- Library ---
add_library(infsim STATIC
  src/scheduler.cpp
  src/workload.cpp
  src/block_manager.cpp
  src/cost_model.cpp
  src/hardware.cpp
  src/simulator.cpp
  src/metrics.cpp
)
target_include_directories(infsim PUBLIC include)
target_compile_options(infsim PRIVATE ${INFSIM_WARNINGS})
target_compile_features(infsim PUBLIC cxx_std_20)

# --- Executable ---
add_executable(inf src/main.cpp)
target_link_libraries(inf PRIVATE infsim)
target_compile_options(inf PRIVATE ${INFSIM_WARNINGS})

# --- GoogleTest ---
include(FetchContent)
FetchContent_Declare(
  googletest
  URL https://github.com/google/googletest/archive/03597a01ee50ed33e9dfd640b249b4be3799d395.zip
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
# On MSVC, link GoogleTest against the same (DLL) C runtime as our targets.
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(googletest)

enable_testing()
include(GoogleTest)

add_executable(scheduler_test tests/scheduler_test.cc)
target_link_libraries(scheduler_test PRIVATE infsim GTest::gtest_main)
target_compile_options(scheduler_test PRIVATE ${INFSIM_WARNINGS})
gtest_discover_tests(scheduler_test DISCOVERY_MODE PRE_TEST)

add_executable(workload_test tests/workload_test.cc)
target_link_libraries(workload_test PRIVATE infsim GTest::gtest_main)
target_compile_options(workload_test PRIVATE ${INFSIM_WARNINGS})
gtest_discover_tests(workload_test DISCOVERY_MODE PRE_TEST)

add_executable(block_manager_test tests/block_manager_test.cc)
target_link_libraries(block_manager_test PRIVATE infsim GTest::gmock GTest::gtest_main)
target_compile_options(block_manager_test PRIVATE ${INFSIM_WARNINGS})
gtest_discover_tests(block_manager_test DISCOVERY_MODE PRE_TEST)

add_executable(cost_model_test tests/cost_model_test.cc)
target_link_libraries(cost_model_test PRIVATE infsim GTest::gtest_main)
target_compile_options(cost_model_test PRIVATE ${INFSIM_WARNINGS})
gtest_discover_tests(cost_model_test DISCOVERY_MODE PRE_TEST)

add_executable(simulator_test tests/simulator_test.cc)
target_link_libraries(simulator_test PRIVATE infsim GTest::gtest_main)
target_compile_options(simulator_test PRIVATE ${INFSIM_WARNINGS})
gtest_discover_tests(simulator_test DISCOVERY_MODE PRE_TEST)
