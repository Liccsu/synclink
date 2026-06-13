cmake_minimum_required(VERSION 3.10)
project(synclink C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# 核心库：纯软件、无硬件依赖，可移植到 GD32 / ESP32-S3
add_library(synclink STATIC
    src/synclink_crc.c
    src/synclink_codec.c
    src/synclink.c
)
target_include_directories(synclink PUBLIC src)

# 回环演示：把两端用内存管道互连，跑通整条链路
add_executable(demo_loopback examples/demo_loopback.c)
target_link_libraries(demo_loopback PRIVATE synclink)

# 编译检查：确保两端集成示例能通过编译（不含 main，编入校验库）
add_library(examples_check STATIC
    examples/example_gd32.c
    examples/example_esp32.c
)
target_link_libraries(examples_check PRIVATE synclink)

# 测试
enable_testing()
add_executable(synclink_tests
    tests/test_main.c
    tests/test_codec.c
    tests/test_synclink.c
)
target_link_libraries(synclink_tests PRIVATE synclink)
target_include_directories(synclink_tests PRIVATE tests)

add_test(NAME synclink_tests COMMAND synclink_tests)
