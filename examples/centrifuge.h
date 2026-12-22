/* 示例业务表。两个固件共用 ID、类型、容量，分别声明访问权限。 */
#ifndef CENTRIFUGE_H
#define CENTRIFUGE_H

#include "synclink.h"

enum { FIELD_RPM = 1, FIELD_TEMP, FIELD_RUNNING, FIELD_TARGET_RPM, FIELD_MODEL };

typedef struct {
    uint32_t rpm;
    float temperature;
    uint8_t running;
    uint32_t target_rpm;
    char model[24];
} centrifuge_t;

#define CENTRIFUGE_FIELDS(state, telemetry, target) {                           \
    SYNCLINK_FIELD(FIELD_RPM,        SYNCLINK_U32,    (state).rpm, telemetry),  \
    SYNCLINK_FIELD(FIELD_TEMP,       SYNCLINK_F32,    (state).temperature, telemetry), \
    SYNCLINK_FIELD(FIELD_RUNNING,    SYNCLINK_BOOL,   (state).running, telemetry), \
    SYNCLINK_FIELD(FIELD_TARGET_RPM, SYNCLINK_U32,    (state).target_rpm, target), \
    SYNCLINK_FIELD(FIELD_MODEL,      SYNCLINK_STRING, (state).model, telemetry)  \
}

extern centrifuge_t gd32_state;
extern centrifuge_t esp32_mirror;

int gd32_setup(synclink_t *link, synclink_config_t io);
int gd32_publish_fast(synclink_t *link);
int esp32_setup(synclink_t *link, synclink_config_t io);
int esp32_set_target_rpm(synclink_t *link, uint32_t rpm, uint32_t *request);

#endif
