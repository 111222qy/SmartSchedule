cmake_minimum_required(VERSION 3.21)
project(SmartSchedule VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(SMARTSCHEDULE_BUILD_DESKTOP "Build the Windows desktop baseline" ${WIN32})
option(SMARTSCHEDULE_BUILD_LEGACY_C "Keep the original C demo/tests" ON)
option(SMARTSCHEDULE_STATIC_GNU_RUNTIME "Avoid extra MinGW runtime DLLs" ON)

if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
elseif(MINGW AND SMARTSCHEDULE_STATIC_GNU_RUNTIME)
    add_link_options(-static)
endif()

function(ss_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

add_library(ss_domain STATIC domain/model.cpp domain/conflict_checker.cpp)
target_include_directories(ss_domain PUBLIC "${PROJECT_SOURCE_DIR}")
ss_warnings(ss_domain)

# Compose the reviewed implementations from both members.
add_library(ss_agent STATIC
    agent/candidate_generator.cpp
    agent/plan_evaluator.cpp
    agent/schedule_agent.cpp)
target_link_libraries(ss_agent PUBLIC ss_domain)
ss_warnings(ss_agent)
add_library(ss_application STATIC application/baseline_preview.cpp application/services.cpp application/planning_service.cpp)
target_link_libraries(ss_application PUBLIC ss_domain ss_agent)
ss_warnings(ss_application)

add_library(sqlite3_vendor STATIC third_party/sqlite/sqlite3.c)
target_include_directories(sqlite3_vendor PUBLIC third_party/sqlite)
target_compile_definitions(sqlite3_vendor PRIVATE SQLITE_THREADSAFE=1)
file(READ "${PROJECT_SOURCE_DIR}/docs/sql/001_initial.sql" SMARTSCHEDULE_SCHEMA)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS docs/sql/001_initial.sql)
configure_file(infrastructure/sqlite/initial_schema.h.in generated/initial_schema.h @ONLY)
add_library(ss_sqlite STATIC infrastructure/sqlite/database_connection.cpp
    infrastructure/sqlite/json.cpp infrastructure/sqlite/snapshot_json.cpp
    infrastructure/sqlite/sqlite_schedule_repository.cpp)
target_link_libraries(ss_sqlite PUBLIC ss_domain sqlite3_vendor)
target_include_directories(ss_sqlite PRIVATE "${PROJECT_BINARY_DIR}/generated")
ss_warnings(ss_sqlite)

find_package(Threads REQUIRED)
add_library(ss_planning_task STATIC app/planning_task.cpp)
target_link_libraries(ss_planning_task PUBLIC ss_application Threads::Threads)
ss_warnings(ss_planning_task)

# dbdump prints table sizes, the schema version and the current revision of a
# database file, so reports can quote real numbers without external tooling.
add_executable(dbdump tools/dbdump.cpp)
target_link_libraries(dbdump PRIVATE sqlite3_vendor)
ss_warnings(dbdump)
if(MINGW)
    target_link_options(dbdump PRIVATE -static -municode)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(baseline_tests tests/baseline/baseline_tests.cpp app/preview/view_data.cpp)
    target_link_libraries(baseline_tests PRIVATE ss_application ss_sqlite)
    ss_warnings(baseline_tests)
    add_test(NAME baseline_tests COMMAND baseline_tests)

    add_executable(conflict_checker_tests tests/domain/conflict_checker_tests.cpp)
    target_link_libraries(conflict_checker_tests PRIVATE ss_domain)
    ss_warnings(conflict_checker_tests)
    add_test(NAME conflict_checker_tests COMMAND conflict_checker_tests)

    add_executable(sqlite_repository_tests tests/infrastructure/sqlite_repository_tests.cpp)
    target_link_libraries(sqlite_repository_tests PRIVATE ss_sqlite)
    ss_warnings(sqlite_repository_tests)
    add_test(NAME sqlite_repository_tests COMMAND sqlite_repository_tests)

    add_executable(services_tests tests/application/services_tests.cpp)
    target_link_libraries(services_tests PRIVATE ss_application ss_sqlite)
    ss_warnings(services_tests)
    add_test(NAME services_tests COMMAND services_tests)

    add_executable(agent_tests
        tests/agent/agent_tests.cpp
        tests/agent/independent_oracle.cpp)
    target_link_libraries(agent_tests PRIVATE ss_application)
    ss_warnings(agent_tests)
    add_test(NAME agent_tests COMMAND agent_tests)

    add_executable(planning_tests tests/integration/planning_tests.cpp)
    target_link_libraries(planning_tests PRIVATE ss_planning_task ss_sqlite)
    ss_warnings(planning_tests)
    add_test(NAME planning_tests COMMAND planning_tests)
    set_tests_properties(planning_tests PROPERTIES TIMEOUT 45)

    add_executable(agent_benchmark EXCLUDE_FROM_ALL tools/agent_benchmark.cpp)
    target_link_libraries(agent_benchmark PRIVATE ss_application ss_sqlite)
    ss_warnings(agent_benchmark)
endif()

if(SMARTSCHEDULE_BUILD_DESKTOP)
    if(NOT WIN32)
        message(FATAL_ERROR "The desktop requires Windows. Set SMARTSCHEDULE_BUILD_DESKTOP=OFF for core tests.")
    endif()
    add_executable(SmartScheduleApp WIN32 app/bootstrap.cpp app/main_window.cpp app/session.cpp
        app/text.cpp app/ui/dialogs.cpp app/ui/editors.cpp app/ui/planning_dialog.cpp
        app/preview/timetable_view.cpp app/preview/view_data.cpp)
    target_link_libraries(SmartScheduleApp PRIVATE ss_application ss_sqlite ss_planning_task
        d2d1 dwrite windowscodecs ole32 shell32 uuid user32 gdi32 comctl32 comdlg32)
    target_compile_definitions(SmartScheduleApp PRIVATE UNICODE _UNICODE NOMINMAX _WIN32_WINNT=0x0A00)
    if(MINGW)
        target_link_options(SmartScheduleApp PRIVATE -municode)
    endif()
    ss_warnings(SmartScheduleApp)
    add_custom_command(TARGET SmartScheduleApp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:SmartScheduleApp>/resources"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${PROJECT_SOURCE_DIR}/resources/background.jpg"
            "$<TARGET_FILE_DIR:SmartScheduleApp>/resources/background.jpg")
    install(TARGETS SmartScheduleApp RUNTIME DESTINATION .)
    install(FILES resources/background.jpg DESTINATION resources)
    install(FILES docs/BASELINE-RUN.txt DESTINATION . RENAME README.txt)
    install(FILES third_party/sqlite/README.md DESTINATION licenses RENAME SQLite.txt)
endif()

if(SMARTSCHEDULE_BUILD_LEGACY_C)
    add_library(schedule STATIC csrc/schedule.c)
    target_include_directories(schedule PUBLIC include)
    ss_warnings(schedule)
    add_executable(smart_schedule_demo csrc/main.c)
    target_link_libraries(smart_schedule_demo PRIVATE schedule)
    if(BUILD_TESTING)
        add_executable(schedule_tests ctests/test_schedule.c)
        target_link_libraries(schedule_tests PRIVATE schedule)
        if(MSVC)
            target_compile_options(schedule_tests PRIVATE /UNDEBUG)
        else()
            target_compile_options(schedule_tests PRIVATE -UNDEBUG)
        endif()
        add_test(NAME legacy_c_tests COMMAND schedule_tests)
    endif()
endif()

# CPack provides the portable ZIP; package_installer.ps1 builds the user installer.
set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_FILE_NAME "SmartSchedule-${PROJECT_VERSION}-win64")
include(CPack)
