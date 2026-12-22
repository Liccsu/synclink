#ifndef SYNCLINK_TEST_FIXTURE_H
#define SYNCLINK_TEST_FIXTURE_H

#include "synclink.h"
#include "test_framework.h"
#include <string.h>

/* 每次写一帧。测试可以显式丢弃、复制、乱序投递或模拟短写。 */
typedef struct {
    uint8_t data[1024];
    size_t len;
} packet_t;

typedef struct {
    packet_t sent;
    uint32_t now, request;
    unsigned writes, ticks, updates, results, validations;
    uint8_t id;
    int result;
    bool short_write, reject;
} port_t;

static inline size_t capture_write(void *user, const uint8_t *data, size_t len)
{
    port_t *port = user;
    ++port->writes;
    if (len > sizeof(port->sent.data)) {
        return 0;
    }
    port->sent.len = len;
    memcpy(port->sent.data, data, len);
    return port->short_write ? len - 1 : len;
}

static inline uint32_t read_clock(void *user)
{
    port_t *port = user;
    ++port->ticks;
    return port->now;
}

static inline void on_update(void *user, uint8_t id)
{
    port_t *port = user;
    ++port->updates;
    port->id = id;
}

static inline int deliver(synclink_t *sl, const packet_t *p)
{
    return synclink_feed(sl, p->data, p->len);
}

/* 构造 CRC 正确、正文可能不合法的帧，覆盖高层验证路径。 */
static inline int inject(synclink_t *sl, synclink_frame_type_t type,
                         const uint8_t *body, size_t len)
{
    packet_t p;
    int rc = synclink_encode_frame(p.data, sizeof(p.data), type, body, len, &p.len);
    return rc ? rc : deliver(sl, &p);
}

#endif
