/* 同一批字段在三条不同容量的链路上立即发布或合并发送。仅计算帧和字节。 */
#include "synclink_manager.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

enum { FIELD_COUNT = 8, ROUNDS = 50000 };
static uint32_t values[FIELD_COUNT];
static size_t frames, bytes;
static synclink_manager_t manager;

static size_t count_frame(void *user, const uint8_t *data, size_t len)
{
    (void)user;
    (void)data;
    ++frames;
    bytes += len;
    return len;
}

static void check(int rc)
{
    if (rc) {
        fprintf(stderr, "%s\n", synclink_strerror(rc));
        exit(EXIT_FAILURE);
    }
}

static void measure(bool coalesce)
{
    frames = bytes = 0;
    clock_t start = clock();
    for (unsigned round = 0; round < ROUNDS; ++round) {
        for (unsigned pass = 0; pass < 2; ++pass) {
            for (uint8_t id = 0; id < FIELD_COUNT; ++id) {
                ++values[id];
                check(coalesce ? synclink_mark_changed(&manager, id) :
                                 synclink_publish(&manager, id));
            }
        }
        check(synclink_process(&manager));
    }
    clock_t end = clock();
    printf("%s: %zu frames, %zu bytes, %.1f ns/round\n",
           coalesce ? "coalesced" : "immediate", frames / ROUNDS, bytes / ROUNDS,
           (double)(end - start) * 1.0e9 / CLOCKS_PER_SEC / (double)ROUNDS);
    if (frames != (coalesce ? 5u : 36u) * ROUNDS || bytes != (coalesce ? 138u : 432u) * ROUNDS) {
        fputs("unexpected delivery count\n", stderr);
        exit(EXIT_FAILURE);
    }
}

int main(void)
{
    SYNCLINK_DEFINE_DATA(a, 6, 0);
    SYNCLINK_DEFINE_DATA(b, 24, 0);
    SYNCLINK_DEFINE_DATA(c, 48, 0);
    synclink_peer_t peers[] = {{.link = &a}, {.link = &b}, {.link = &c}};
    const uint8_t subset[] = {SYNCLINK_PUBLISH, SYNCLINK_PUBLISH};
    synclink_field_t fields[FIELD_COUNT];
    for (uint8_t i = 0; i < FIELD_COUNT; ++i) {
        fields[i] = (synclink_field_t)SYNCLINK_FIELD(i, SYNCLINK_U32, values[i], SYNCLINK_PUBLISH);
    }
    synclink_config_t first = {SYNCLINK_FIELDS(fields), SYNCLINK_ACCESS(subset), .write = count_frame};
    synclink_config_t full = {SYNCLINK_FIELDS(fields), .write = count_frame};
    check(synclink_init(&a, &first));
    check(synclink_init(&b, &full));
    check(synclink_init(&c, &full));
    check(synclink_manager_init(&manager, peers, SYNCLINK_COUNT_OF(peers)));
    measure(false);
    measure(true);
    return 0;
}
