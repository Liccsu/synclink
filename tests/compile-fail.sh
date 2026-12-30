#!/bin/sh
# 校验错误用法必须被编译器拒绝。先编译合法对照，避免因环境或头文件损坏误报成功。
set -eu
cd "$(dirname "$0")/.."
compile() {
    printf '%s\n' '#include "synclink_schema.h"' "$2" |
        "${CC:-cc}" -x c "-std=$1" -Isrc -fsyntax-only -pedantic-errors -
}
reject() {
    if compile "$1" "$2" 2>/dev/null; then
        printf 'Unexpectedly accepted (%s) %s\n' "$1" "$2" >&2
        exit 1
    fi
}
for std in c99 c11; do
    compile "$std" 'SL_FIELD(A, 0, U32); static uint32_t a;
        const synclink_field_t f = SL_BIND(A, a, SYNCLINK_PUBLISH);'
    reject "$std" 'SL_FIELD(A, -1, U8);'
    reject "$std" 'SL_FIELD(A, 256, U8);'
    reject "$std" 'SL_STRING(A, 3, 257);'
    reject "$std" 'SL_BYTES(A, 3, 0);'
    reject "$std" 'SL_BYTES(A, 3, 256);'
    reject "$std" 'SL_FIELD(A, 1, U32); static float a;
        const synclink_field_t f = SL_BIND(A, a, SYNCLINK_PUBLISH);'
    reject "$std" 'SL_STRING(A, 1, 16); static char a[15];
        const synclink_field_t f = SL_BIND(A, a, SYNCLINK_SUBSCRIBE);'
    reject "$std" 'int count(synclink_field_t *p) { return SYNCLINK_FIELD_COUNT(p); }'
    reject "$std" 'SYNCLINK_DEFINE_CUSTOM(bad, 0, 4, 8, 1, 0);'
    reject "$std" 'SYNCLINK_DEFINE_PUBLISHER(bad, 65274);'
done
compile c11 'static uint32_t a; const synclink_field_t f = SL_PUBLISH(255, a);'
reject c11 'static char *a; const synclink_field_t f = SL_PUBLISH(1, a);'
reject c11 'static const int32_t a; const synclink_field_t f = SL_SUBSCRIBE(1, a);'
reject c11 'static uint16_t a[2]; const synclink_field_t f = SL_PUBLISH(1, a);'
reject c11 'static int32_t a; const synclink_field_t f = SL_PUBLISH(256, a);'
echo "All invalid configurations were rejected."
