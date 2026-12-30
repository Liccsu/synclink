# 将上一级目录添加到 EXTRA_COMPONENT_DIRS，组件名为 synclink。
set(sync_src "${CMAKE_CURRENT_LIST_DIR}/../../../src")
idf_component_register(
    SRCS "${sync_src}/synclink.c" "${sync_src}/synclink_init.c" "${sync_src}/synclink_command.c"
         "${sync_src}/synclink_value.c" "${sync_src}/synclink_assign.c" "${sync_src}/synclink_batch.c"
         "${sync_src}/synclink_codec.c" "${sync_src}/synclink_crc.c"
         "${sync_src}/synclink_status.c" "${sync_src}/synclink_manager.c"
    INCLUDE_DIRS "${sync_src}"
)
