cmake_minimum_required(VERSION 3.15)
project(latency_cache CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Threads REQUIRED)

# Header-only library.
add_library(latency_cache INTERFACE)
target_include_directories(latency_cache
  INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/include)

add_executable(cache_tests tests/test_cache.cpp)
target_link_libraries(cache_tests PRIVATE latency_cache Threads::Threads)

add_executable(cache_bench bench/bench_cache.cpp)
target_compile_options(cache_bench PRIVATE -O2)
target_link_libraries(cache_bench PRIVATE latency_cache Threads::Threads)

enable_testing()
add_test(NAME cache_tests COMMAND cache_tests)
