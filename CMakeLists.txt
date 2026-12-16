cmake_minimum_required(VERSION 3.16)
project(os_course_work LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(allocator STATIC src/allocator.c)
target_include_directories(allocator PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/src")

add_executable(allocator_bench src/benchmark.c)
target_compile_definitions(allocator_bench PRIVATE _DEFAULT_SOURCE)
target_link_libraries(allocator_bench PRIVATE allocator)

include(CTest)
if(BUILD_TESTING)
    add_executable(allocator_test tests/allocator_test.c)
    target_link_libraries(allocator_test PRIVATE allocator)
    add_test(NAME allocator_checks COMMAND allocator_test)
endif()
