cmake_minimum_required(VERSION 3.28)
project(bookforge VERSION 0.2.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

option(BF_WERROR "Treat warnings as errors" ON)
set(BF_SANITIZE "" CACHE STRING "Sanitizer list, e.g. address,undefined")
set(BF_MARCH "" CACHE STRING "Optional -march value; empty is the portable baseline")
option(BF_COVERAGE "Instrument for coverage" OFF)
option(BF_LTO "Optimize across translation units" OFF)
set(BF_PGO "" CACHE STRING "generate: record a profile in BF_PROFILE_DIR; use: optimize with it")
set(BF_PROFILE_DIR "${CMAKE_BINARY_DIR}/profile" CACHE PATH "Profile of BF_PGO")
option(BF_FUZZ "Build the fuzz targets; needs Clang" OFF)

include(cmake/Options.cmake)

add_library(bf_core STATIC
    src/domain/decimal.cpp
    src/domain/event.cpp
    src/domain/event_json.cpp
    src/domain/event_file.cpp
    src/domain/canonical.cpp
    src/book/hand_ladder.cpp
    src/book/reference_book.cpp
    src/platform/arena.cpp
    src/recovery/readiness.cpp
    src/replay/journal.cpp
    src/replay/timeline.cpp
    src/replay/timeline_json.cpp
    src/recovery/snapshot.cpp
    src/wire/itch.cpp
    src/wire/mold.cpp)
target_include_directories(bf_core PUBLIC include)
target_link_libraries(bf_core PUBLIC bf_options)

# Workloads and the recovery laboratory, shared by the command line tools and the browser module.
add_library(bf_lab STATIC src/lab/generator.cpp src/lab/profile.cpp src/lab/recovery_lab.cpp src/lab/trace.cpp)
target_link_libraries(bf_lab PUBLIC bf_core)

add_library(bf_portable_session STATIC src/portable/session.cpp src/portable/kernels.cpp src/portable/memory.cpp src/portable/trace_view.cpp)
target_link_libraries(bf_portable_session PUBLIC bf_lab)
foreach(ids DirectIds OpenIds PagedIds)
    add_library(bf_kernels_${ids} OBJECT src/portable/layout_kernels.cpp)
    target_compile_definitions(bf_kernels_${ids} PRIVATE BF_IDS=${ids})
    target_link_libraries(bf_kernels_${ids} PRIVATE bf_core)
    target_sources(bf_portable_session PRIVATE $<TARGET_OBJECTS:bf_kernels_${ids}>)
endforeach()

if(EMSCRIPTEN)
    # The browser build stops here: sockets, the cycle counter, threads and AVX2 have no counterpart.
    enable_testing()
    add_subdirectory(wasm)
    add_subdirectory(tests)
    return()
endif()

target_sources(bf_core PRIVATE src/net/udp.cpp src/net/endpoint.cpp src/net/local_link.cpp src/platform/tsc.cpp src/replay/background_journal.cpp)

add_executable(bf_replay apps/bf_replay.cpp)
target_link_libraries(bf_replay PRIVATE bf_lab)
add_executable(bf_gen apps/bf_gen.cpp)
target_link_libraries(bf_gen PRIVATE bf_lab)
foreach(app bf_profile bf_primitives bf_corescan bf_wire bf_feedlab bf_recoverylab bf_recoverybench bf_timetravel bf_enginebench bf_soak bf_reflect)
    add_executable(${app} apps/${app}.cpp)
    target_link_libraries(${app} PRIVATE bf_core)
endforeach()

add_executable(bf_bookcounters apps/bf_bookcounters.cpp)
target_include_directories(bf_bookcounters PRIVATE bench)
target_link_libraries(bf_bookcounters PRIVATE bf_core)

target_include_directories(bf_enginebench PRIVATE bench)

target_link_libraries(bf_recoverylab PRIVATE bf_lab)
target_link_libraries(bf_profile PRIVATE bf_lab)
add_executable(bf_portable apps/bf_portable.cpp)
target_link_libraries(bf_portable PRIVATE bf_portable_session)

find_package(Threads REQUIRED)
target_link_libraries(bf_core PUBLIC Threads::Threads)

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
