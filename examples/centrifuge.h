/* 示例业务表。两个固件共用 ID、类型、容量，分别声明访问权限。 */
#ifndef CENTRIFUGE_H
#define CENTRIFUGE_H

#include "synclink_schema.h"

SL_FIELD(FIELD_RPM,        1, U32);
SL_FIELD(FIELD_TEMP,       2, F32);
SL_FIELD(FIELD_RUNNING,    3, BOOL);
SL_FIELD(FIELD_TARGET_RPM, 4, U32);
SL_STRING(FIELD_MODEL,     5, 24);

typedef struct {
    FIELD_RPM_t rpm;
    FIELD_TEMP_t temperature;
    FIELD_RUNNING_t running;
    FIELD_TARGET_RPM_t target_rpm;
    FIELD_MODEL_t model;
} centrifuge_t;

#define CENTRIFUGE_FIELDS(state, telemetry, target) {                \
    SL_BIND(FIELD_RPM,        (state).rpm, telemetry),                \
    SL_BIND(FIELD_TEMP,       (state).temperature, telemetry),        \
    SL_BIND(FIELD_RUNNING,    (state).running, telemetry),            \
    SL_BIND(FIELD_TARGET_RPM, (state).target_rpm, target),            \
    SL_BIND(FIELD_MODEL,      (state).model, telemetry)               \
}

extern centrifuge_t gd32_state;
extern centrifuge_t esp32_mirror;

int gd32_setup(synclink_t *link, synclink_config_t io);
int gd32_publish_fast(synclink_t *link);
int esp32_setup(synclink_t *link, synclink_config_t io);
int esp32_set_target_rpm(synclink_t *link, uint32_t rpm, uint32_t *request);

#endif
