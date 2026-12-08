#
# Build-time helpers for the fork that change how fast Sunshine compiles, never what it compiles into.
#
# * A compiler cache (ccache or sccache) is used as the launcher when one is installed. Builds without either tool
#   are unchanged, and a launcher given on the command line always wins.
# * Precompiled headers for the standard library and Boost.Log are added to the sunshine and test targets after all
#   targets exist, by default only when no compiler cache is used. See cmake/targets/precompiled_headers.cmake.
# * The build version definitions only reach the files that use them, so a new version or commit does not change
#   every compile command. See cmake/targets/version_definitions.cmake.
#
include_guard(GLOBAL)

option(SUNSHINE_USE_COMPILER_CACHE "Use ccache or sccache as the compiler launcher when one is found." ON)

set(SUNSHINE_COMPILER_LAUNCHER "")
if(SUNSHINE_USE_COMPILER_CACHE AND NOT CMAKE_CXX_COMPILER_LAUNCHER AND NOT CMAKE_C_COMPILER_LAUNCHER)
    find_program(SUNSHINE_COMPILER_CACHE_PROGRAM NAMES ccache sccache DOC "Compiler cache used as the launcher")
    if(SUNSHINE_COMPILER_CACHE_PROGRAM)
        set(SUNSHINE_COMPILER_LAUNCHER "${SUNSHINE_COMPILER_CACHE_PROGRAM}")
    else()
        message(STATUS "Compiler cache: none found (install ccache or sccache to speed up rebuilds)")
    endif()
endif()

# GCC writes a different precompiled header (about 580 MB) on every build, so with a compiler cache every source that
# uses it misses the cache. A warm cache is much faster than precompiled headers, so they are only the default without
# one.
if(SUNSHINE_COMPILER_LAUNCHER OR CMAKE_CXX_COMPILER_LAUNCHER)
    set(_sunshine_pch_default OFF)
else()
    set(_sunshine_pch_default ON)
endif()
option(SUNSHINE_USE_PRECOMPILED_HEADERS "Precompile the standard library and Boost.Log headers."
        ${_sunshine_pch_default})

if(SUNSHINE_COMPILER_LAUNCHER)
    get_filename_component(SUNSHINE_COMPILER_CACHE_NAME "${SUNSHINE_COMPILER_CACHE_PROGRAM}" NAME_WE)
    if(SUNSHINE_USE_PRECOMPILED_HEADERS AND SUNSHINE_COMPILER_CACHE_NAME STREQUAL "ccache")
        # ccache only caches sources that use a precompiled header with these relaxations.
        list(APPEND SUNSHINE_COMPILER_LAUNCHER
                "sloppiness=pch_defines,time_macros,include_file_mtime,include_file_ctime")
    endif()
    message(STATUS "Compiler cache: ${SUNSHINE_COMPILER_LAUNCHER}")
    set(CMAKE_C_COMPILER_LAUNCHER "${SUNSHINE_COMPILER_LAUNCHER}")
    set(CMAKE_CXX_COMPILER_LAUNCHER "${SUNSHINE_COMPILER_LAUNCHER}")
endif()
message(STATUS "Precompiled headers: ${SUNSHINE_USE_PRECOMPILED_HEADERS}")

# The targets are created later in the configure step, so these run once the top-level directory is done.
cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}"
        CALL include "${CMAKE_SOURCE_DIR}/cmake/targets/version_definitions.cmake")
if(SUNSHINE_USE_PRECOMPILED_HEADERS)
    cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}"
            CALL include "${CMAKE_SOURCE_DIR}/cmake/targets/precompiled_headers.cmake")
endif()
