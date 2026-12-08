#
# Keeps the build version out of the compile command of files that do not use it.
#
# cmake/prep/build_version.cmake puts PROJECT_VERSION* (a timestamp in CI) and PROJECT_VERSION_COMMIT in
# SUNSHINE_DEFINITIONS, which every source of sunshine and test_sunshine and their precompiled header receive. Each new
# version would then change every compile command, so a compiler cache never hits and a local build after a commit
# recompiles everything. This file runs after all targets exist and moves those definitions from the targets to the
# sources that mention them. Every file that uses a version macro still gets exactly the same definitions.
#
include_guard(GLOBAL)

function(sunshine_localize_version_definitions target)
    if(NOT TARGET ${target})
        return()
    endif()

    get_target_property(_definitions ${target} COMPILE_DEFINITIONS)
    if(NOT _definitions)
        return()
    endif()
    set(_version_definitions "${_definitions}")
    list(FILTER _version_definitions INCLUDE REGEX "^PROJECT_VERSION")
    if(NOT _version_definitions)
        return()
    endif()

    # remove them from the target, both for its own sources and for anything that links it
    list(FILTER _definitions EXCLUDE REGEX "^PROJECT_VERSION")
    set_property(TARGET ${target} PROPERTY COMPILE_DEFINITIONS "${_definitions}")
    get_target_property(_interface_definitions ${target} INTERFACE_COMPILE_DEFINITIONS)
    if(_interface_definitions)
        list(FILTER _interface_definitions EXCLUDE REGEX "^PROJECT_VERSION")
        set_property(TARGET ${target} PROPERTY INTERFACE_COMPILE_DEFINITIONS "${_interface_definitions}")
    endif()

    # and give them back, unchanged, to every source that mentions one of the macros
    get_target_property(_source_dir ${target} SOURCE_DIR)
    get_target_property(_sources ${target} SOURCES)
    foreach(_source IN LISTS _sources)
        if(_source MATCHES "\\$<")
            continue()
        endif()
        cmake_path(ABSOLUTE_PATH _source BASE_DIRECTORY "${_source_dir}" OUTPUT_VARIABLE _path)
        if(NOT EXISTS "${_path}" OR IS_DIRECTORY "${_path}")
            continue()
        endif()
        file(STRINGS "${_path}" _uses LIMIT_COUNT 1 REGEX "PROJECT_VERSION")
        if(_uses)
            set_property(SOURCE "${_path}" TARGET_DIRECTORY ${target}
                    APPEND PROPERTY COMPILE_DEFINITIONS "${_version_definitions}")
        endif()
    endforeach()
endfunction()

sunshine_localize_version_definitions(sunshine)
sunshine_localize_version_definitions(test_sunshine)
