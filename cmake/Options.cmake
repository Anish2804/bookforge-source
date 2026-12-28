# Interface target carrying the project's warning, sanitizer and ISA flags.
add_library(bf_options INTERFACE)
target_compile_options(bf_options INTERFACE
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Wnon-virtual-dtor
    -Wold-style-cast -Wcast-align
    # Exception: GCC 13 at -O3 reports -Wnull-dereference inside libstdc++ headers, so only Clang uses it.
    $<$<CXX_COMPILER_ID:Clang>:-Wnull-dereference>)
if(BF_WERROR)
    target_compile_options(bf_options INTERFACE -Werror)
endif()
if(BF_SANITIZE)
    target_compile_options(bf_options INTERFACE -fsanitize=${BF_SANITIZE} -fno-omit-frame-pointer -fno-sanitize-recover=all)
    target_link_options(bf_options INTERFACE -fsanitize=${BF_SANITIZE})
endif()
if(BF_MARCH)
    target_compile_options(bf_options INTERFACE -march=${BF_MARCH})
endif()
if(BF_FUZZ)
    # Coverage feedback from every library; only the targets link the driver.
    target_compile_options(bf_options INTERFACE -fsanitize=fuzzer-no-link)
endif()
if(BF_COVERAGE)
    target_compile_options(bf_options INTERFACE --coverage -O0)
    target_link_options(bf_options INTERFACE --coverage)
endif()
if(EMSCRIPTEN)
    # Native WebAssembly exceptions; the JavaScript emulation is larger and slower.
    target_compile_options(bf_options INTERFACE -fwasm-exceptions)
    # Growth also makes a failed allocation throw instead of ending the module.
    target_link_options(bf_options INTERFACE -fwasm-exceptions
        -sALLOW_MEMORY_GROWTH -sINITIAL_MEMORY=32MB -sMAXIMUM_MEMORY=1GB -sSTACK_SIZE=1MB)
endif()
