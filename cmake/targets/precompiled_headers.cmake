#
# Precompiled headers for the sunshine executable and its test executable, enabled by SUNSHINE_USE_PRECOMPILED_HEADERS.
# Included at the end of the top-level configure step by cmake/prep/build_speed.cmake.
#
# The set holds only the standard library and Boost.Log, which src/logging.h pulls into most sources. Nothing here
# includes Windows.h or Boost.Asio, so the Windows macro setup of each source stays as written.
#
include_guard(GLOBAL)

set(SUNSHINE_PRECOMPILED_HEADERS
        <algorithm>
        <array>
        <atomic>
        <chrono>
        <condition_variable>
        <cstddef>
        <cstdint>
        <filesystem>
        <format>
        <functional>
        <map>
        <memory>
        <mutex>
        <optional>
        <string>
        <string_view>
        <thread>
        <unordered_map>
        <utility>
        <vector>
        <boost/log/common.hpp>
        <boost/log/sinks.hpp>
)

# Sources that set macros before their first include, so a forced include would change what they see.
set(SUNSHINE_PRECOMPILED_HEADERS_SKIP
        src/confighttp.cpp
        src/httpcommon.cpp
        src/nvhttp.cpp
        src/process.cpp
        src/rtsp.cpp
        src/system_tray.cpp
        src/platform/windows/audio.cpp
        src/platform/windows/input.cpp
)

function(sunshine_add_precompiled_headers target)
    if(NOT TARGET ${target})
        return()
    endif()

    get_target_property(target_dir ${target} SOURCE_DIR)
    get_target_property(target_sources ${target} SOURCES)
    foreach(source IN LISTS target_sources)
        if(source MATCHES "\\$<")  # generated object lists, such as the resource object, have no headers to share
            continue()
        endif()
        cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${target_dir}" NORMALIZE OUTPUT_VARIABLE source_path)
        cmake_path(RELATIVE_PATH source_path BASE_DIRECTORY "${CMAKE_SOURCE_DIR}" OUTPUT_VARIABLE source_relative)
        # Only first-party C++ sources share the header; third-party sources keep their own flags and macros.
        if(NOT source_relative MATCHES "^(src|tests)/.*\\.cpp$" OR source_relative IN_LIST SUNSHINE_PRECOMPILED_HEADERS_SKIP)
            set_source_files_properties("${source}" DIRECTORY "${target_dir}" PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
        endif()
    endforeach()

    # C++ only; $<ANGLE-R> keeps the closing bracket of each header name out of the generator expression syntax.
    set(cxx_headers "")
    foreach(header IN LISTS SUNSHINE_PRECOMPILED_HEADERS)
        string(REGEX REPLACE ">$" "$<ANGLE-R>" header "${header}")
        list(APPEND cxx_headers "$<$<COMPILE_LANGUAGE:CXX>:${header}>")
    endforeach()
    target_precompile_headers(${target} PRIVATE ${cxx_headers})
endfunction()

sunshine_add_precompiled_headers(sunshine)
sunshine_add_precompiled_headers(test_sunshine)
