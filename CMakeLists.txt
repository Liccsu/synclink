cmake_minimum_required(VERSION 3.10)

set(SYNCLINK_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_init.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_value.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_assign.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_batch.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_command.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_codec.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_crc.c
    ${CMAKE_CURRENT_LIST_DIR}/src/synclink_status.c
)

project(synclink VERSION 4.0.0 LANGUAGES C)
option(SYNCLINK_BUILD_DIAGNOSTICS "Include detailed configuration reports" ON)
option(SYNCLINK_BUILD_MANAGER "Include the optional multi-link manager" ON)
if(SYNCLINK_BUILD_MANAGER)
    list(APPEND SYNCLINK_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/src/synclink_manager.c)
endif()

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
if(NOT SYNCLINK_BUILD_DIAGNOSTICS)
    target_compile_definitions(synclink PUBLIC SYNCLINK_ENABLE_DIAGNOSTICS=0)
endif()
if(NOT SYNCLINK_BUILD_MANAGER)
    target_compile_definitions(synclink PUBLIC SYNCLINK_ENABLE_MANAGER=0)
endif()
target_include_directories(synclink PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
synclink_warnings(synclink)

# 不在此处重复头文件中的默认值。PUBLIC 让库和调用方的实例布局保持一致。
set(SYNCLINK_CUSTOM_CONFIG OFF)
foreach(key TX_PAYLOAD_SIZE RX_PAYLOAD_SIZE MAX_VALUE_SIZE MAX_PENDING
            ENABLE_CMD_TX ENABLE_CMD_RX CMD_WINDOW CMD_ACK_TIMEOUT_MS CMD_MAX_RETRIES)
    if(DEFINED SYNCLINK_${key})
        set(value "${SYNCLINK_${key}}")
        if(key MATCHES "^ENABLE_CMD_(TX|RX)$" AND value MATCHES "^(ON|OFF)$")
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
option(SYNCLINK_BUILD_BENCHMARKS "Build host microbenchmarks" OFF)
option(SYNCLINK_INSTALL "Generate install and find_package rules" ${host_build})
if(SYNCLINK_CUSTOM_CONFIG)
    set(host_build OFF)
endif()
option(SYNCLINK_BUILD_EXAMPLES "Build runnable examples" ${host_build})

if(SYNCLINK_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(SYNCLINK_BUILD_EXAMPLES)
    add_subdirectory(examples)
endif()

if(SYNCLINK_BUILD_BENCHMARKS)
    add_executable(synclink_bench benchmarks/benchmark.c)
    target_link_libraries(synclink_bench PRIVATE synclink)
    synclink_warnings(synclink_bench)
    if(SYNCLINK_BUILD_MANAGER)
        add_executable(synclink_multi_bench benchmarks/multi_link.c)
        target_link_libraries(synclink_multi_bench PRIVATE synclink)
        synclink_warnings(synclink_multi_bench)
    endif()
endif()

if(SYNCLINK_INSTALL)
    include(CMakePackageConfigHelpers)
    set(config_dir "${CMAKE_INSTALL_LIBDIR}/cmake/synclink")
    install(TARGETS synclink EXPORT synclinkTargets ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
    install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/synclink)
    install(DIRECTORY src/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR} FILES_MATCHING
            PATTERN "*.h" PATTERN "*_internal.h" EXCLUDE PATTERN "synclink_manager.h" EXCLUDE)
    if(SYNCLINK_BUILD_MANAGER)
        install(FILES src/synclink_manager.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    endif()
    install(EXPORT synclinkTargets NAMESPACE synclink:: FILE synclinkConfig.cmake
            DESTINATION ${config_dir})
    write_basic_package_version_file("${CMAKE_CURRENT_BINARY_DIR}/synclinkConfigVersion.cmake"
                                    COMPATIBILITY SameMajorVersion)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/synclinkConfigVersion.cmake" DESTINATION ${config_dir})
endif()
