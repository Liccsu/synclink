cmake_minimum_required(VERSION 3.10)

set(SYNCLINK_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_command.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_codec.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_crc.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_status.c
)

# 可直接放在 ESP-IDF 工程的 components/ 下。
if(COMMAND idf_component_register)
    idf_component_register(SRCS ${SYNCLINK_SOURCES} INCLUDE_DIRS src)
    return()
endif()

project(synclink VERSION 2.0.0 LANGUAGES C)
include(GNUInstallDirs)

function(synclink_warnings target)
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    elseif(MSVC)
        target_compile_options(${target} PRIVATE /W4 /utf-8)
    endif()
endfunction()

add_library(synclink STATIC ${SYNCLINK_SOURCES})
add_library(synclink::synclink ALIAS synclink)
target_compile_features(synclink PUBLIC c_std_99)
target_include_directories(synclink PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
synclink_warnings(synclink)

# 不在此处重复头文件中的默认值。PUBLIC 让库和调用方的实例布局保持一致。
set(SYNCLINK_CUSTOM_CONFIG OFF)
foreach(key TX_PAYLOAD_SIZE RX_PAYLOAD_SIZE MAX_VALUE_SIZE MAX_PENDING
            ENABLE_CMD_RX CMD_WINDOW CMD_ACK_TIMEOUT_MS CMD_MAX_RETRIES)
    if(DEFINED SYNCLINK_${key})
        set(value "${SYNCLINK_${key}}")
        if(key STREQUAL "ENABLE_CMD_RX" AND value MATCHES "^(ON|OFF)$")
            if(value)
                set(value 1)
            else()
                set(value 0)
            endif()
        endif()
        if(NOT value MATCHES "^(0|[1-9][0-9]*)$")
            message(FATAL_ERROR "SYNCLINK_${key} must be a decimal integer")
        endif()
        target_compile_definitions(synclink PUBLIC SYNCLINK_${key}=${value})
        set(SYNCLINK_CUSTOM_CONFIG ON)
    endif()
endforeach()

set(host_build OFF)
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR AND NOT CMAKE_CROSSCOMPILING)
    set(host_build ON)
endif()
set(tests_default ${host_build})
if(DEFINED BUILD_TESTING AND NOT BUILD_TESTING)
    set(tests_default OFF)
endif()
option(SYNCLINK_BUILD_TESTS "Build SyncLink tests" ${tests_default})
option(SYNCLINK_BUILD_BENCHMARKS "Build the host microbenchmark" OFF)
option(SYNCLINK_INSTALL "Generate install and find_package rules" ${host_build})
if(SYNCLINK_CUSTOM_CONFIG)
    set(host_build OFF)
endif()
option(SYNCLINK_BUILD_EXAMPLES "Build quickstart and loopback" ${host_build})

if(SYNCLINK_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(SYNCLINK_BUILD_EXAMPLES)
    add_executable(quickstart examples/quickstart.c)
    add_executable(demo_loopback examples/demo_loopback.c
                   examples/example_gd32.c examples/example_esp32.c)
    foreach(target quickstart demo_loopback)
        target_link_libraries(${target} PRIVATE synclink)
        synclink_warnings(${target})
        if(SYNCLINK_BUILD_TESTS AND NOT SYNCLINK_CUSTOM_CONFIG)
            add_test(NAME ${target} COMMAND ${target})
        endif()
    endforeach()
endif()

if(SYNCLINK_BUILD_BENCHMARKS)
    add_executable(synclink_bench benchmarks/benchmark.c)
    target_link_libraries(synclink_bench PRIVATE synclink)
    synclink_warnings(synclink_bench)
endif()

if(SYNCLINK_INSTALL)
    include(CMakePackageConfigHelpers)
    set(config_dir "${CMAKE_INSTALL_LIBDIR}/cmake/synclink")
    install(TARGETS synclink EXPORT synclinkTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/synclink)
    install(DIRECTORY src/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} FILES_MATCHING
            PATTERN "*.h" PATTERN "synclink_internal.h" EXCLUDE)
    install(EXPORT synclinkTargets NAMESPACE synclink:: FILE synclinkConfig.cmake
            DESTINATION ${config_dir})
    write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/synclinkConfigVersion.cmake"
                                    COMPATIBILITY SameMajorVersion)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/synclinkConfigVersion.cmake" DESTINATION ${config_dir})
endif()
