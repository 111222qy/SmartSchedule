cmake_minimum_required(VERSION 3.16)
project(SmartSchedule C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_library(schedule STATIC csrc/schedule.c)
target_include_directories(schedule PUBLIC include)
target_compile_options(schedule PRIVATE -Wall -Wextra -Wpedantic)

add_executable(smart_schedule_demo csrc/main.c)
target_link_libraries(smart_schedule_demo PRIVATE schedule)

add_executable(schedule_tests ctests/test_schedule.c)
target_link_libraries(schedule_tests PRIVATE schedule)

enable_testing()
add_test(NAME schedule_tests COMMAND schedule_tests)
