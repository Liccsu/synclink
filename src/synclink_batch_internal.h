#ifndef SYNCLINK_BATCH_INTERNAL_H
#define SYNCLINK_BATCH_INTERNAL_H

#include "synclink_batch.h"
#include "synclink_internal.h"

static inline void sl_mark(synclink_changes_t *changes, uint8_t id)
{
    sl_set(changes->dirty, id);
    changes->pending = true;
}

static inline int sl_first_error(int current, int next)
{
    return current == SYNCLINK_OK ? next : current;
}

void sl_refresh_pending(synclink_changes_t *changes);
int sl_publish_set(synclink_t *sl, synclink_changes_t *changes, bool all);

#endif
