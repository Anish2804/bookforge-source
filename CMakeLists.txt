cmake_minimum_required(VERSION 3.28)
project(bookforge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

option(BF_WERROR "Treat warnings as errors" ON)
set(BF_SANITIZE "" CACHE STRING "Sanitizer list, e.g. address,undefined")
set(BF_MARCH "" CACHE STRING "Optional -march value; empty is the portable baseline")
option(BF_COVERAGE "Instrument for coverage" OFF)

include(cmake/Options.cmake)

add_library(bf_core STATIC
    src/domain/decimal.cpp
    src/domain/event.cpp
    src/domain/event_json.cpp
    src/domain/event_file.cpp
    src/domain/canonical.cpp
    src/book/hand_ladder.cpp
    src/book/reference_book.cpp
    src/net/udp.cpp
    src/platform/arena.cpp
    src/platform/tsc.cpp
    src/recovery/readiness.cpp
    src/replay/journal.cpp
    src/replay/timeline.cpp
    src/recovery/snapshot.cpp
    src/wire/itch.cpp
    src/wire/mold.cpp)
target_include_directories(bf_core PUBLIC include)
target_link_libraries(bf_core PUBLIC bf_options)

add_executable(bf_replay apps/bf_replay.cpp)
target_link_libraries(bf_replay PRIVATE bf_core)
add_executable(bf_gen apps/bf_gen.cpp)
target_link_libraries(bf_gen PRIVATE bf_core)
foreach(app bf_profile bf_primitives bf_corescan bf_wire bf_feedlab bf_recoverylab bf_recoverybench bf_timetravel bf_enginebench)
    add_executable(${app} apps/${app}.cpp)
    target_link_libraries(${app} PRIVATE bf_core)
endforeach()

find_package(Threads REQUIRED)
target_link_libraries(bf_feedlab PRIVATE Threads::Threads)
target_link_libraries(bf_enginebench PRIVATE Threads::Threads)

enable_testing()
add_subdirectory(tests)

# Baselines, plus whatever candidate translation units the generator wrote to BF_CANDIDATE_DIR.
set(BF_CANDIDATE_DIR "" CACHE PATH "Directory of generated candidate sources")
file(GLOB BF_BENCH_SOURCES CONFIGURE_DEPENDS bench/baselines/*.cpp bench/variants/*.cpp)
if(BF_CANDIDATE_DIR)
    file(GLOB BF_CANDIDATE_SOURCES CONFIGURE_DEPENDS ${BF_CANDIDATE_DIR}/*.cpp)
    list(APPEND BF_BENCH_SOURCES ${BF_CANDIDATE_SOURCES})
endif()
foreach(source ${BF_BENCH_SOURCES})
    get_filename_component(name ${source} NAME_WE)
    add_executable(${name} ${source})
    target_include_directories(${name} PRIVATE bench)
    target_link_libraries(${name} PRIVATE bf_core)
endforeach()
