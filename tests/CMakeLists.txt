add_executable(synclink_profile test_profile.c)
target_link_libraries(synclink_profile PRIVATE synclink)
synclink_warnings(synclink_profile)
add_test(NAME synclink_profile COMMAND synclink_profile)

# 完整场景使用默认的字段容量、重传和帧长。用户自定义时只检查实际配置。
if(SYNCLINK_CUSTOM_CONFIG)
    return()
endif()

add_executable(synclink_tests test_main.c test_codec.c test_synclink.c test_commands.c test_instances.c)
target_link_libraries(synclink_tests PRIVATE synclink)
synclink_warnings(synclink_tests)
add_test(NAME synclink_tests COMMAND synclink_tests)

function(synclink_test_variant name)
    add_executable(${name} test_profile.c ${SYNCLINK_SOURCES})
    target_include_directories(${name} PRIVATE ../src)
    target_compile_features(${name} PRIVATE c_std_99)
    target_compile_definitions(${name} PRIVATE ${ARGN})
    synclink_warnings(${name})
    add_test(NAME ${name} COMMAND ${name})
endfunction()

synclink_test_variant(data_only SYNCLINK_ENABLE_CMD_TX=0 SYNCLINK_ENABLE_CMD_RX=0
    SYNCLINK_MAX_VALUE_SIZE=8 SYNCLINK_TX_PAYLOAD_SIZE=10 SYNCLINK_RX_PAYLOAD_SIZE=10)
synclink_test_variant(receiver SYNCLINK_ENABLE_CMD_TX=0)
synclink_test_variant(tiny SYNCLINK_MAX_PENDING=1 SYNCLINK_CMD_WINDOW=1
    SYNCLINK_CMD_MAX_RETRIES=0 SYNCLINK_MAX_VALUE_SIZE=8
    SYNCLINK_TX_PAYLOAD_SIZE=4 SYNCLINK_RX_PAYLOAD_SIZE=16)
synclink_test_variant(maximum SYNCLINK_MAX_VALUE_SIZE=255 SYNCLINK_MAX_PENDING=255
    SYNCLINK_CMD_WINDOW=255 SYNCLINK_CMD_MAX_RETRIES=255
    SYNCLINK_TX_PAYLOAD_SIZE=65273 SYNCLINK_RX_PAYLOAD_SIZE=65273)

if(SYNCLINK_BUILD_MANAGER)
    add_executable(synclink_manager_tests test_manager.c)
    target_link_libraries(synclink_manager_tests PRIVATE synclink)
    synclink_warnings(synclink_manager_tests)
    add_test(NAME synclink_manager_tests COMMAND synclink_manager_tests)
endif()
