#!/bin/sh
# 与库采用不同的枚举宽度。覆盖按值参数、回调、配置报告和 C++ 调用。
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cd "$tmp"
cc=${CC:-cc}
cxx=${CXX:-c++}
for lib in short normal; do
    if [ "$lib" = short ]; then
        build=-fshort-enums
        app=-fno-short-enums
    else
        build=-fno-short-enums
        app=-fshort-enums
    fi
    "$cc" -std=c99 -Os "$build" -c "$root"/src/*.c
    "$cc" -std=c11 -I"$root/src" "$app" "$root/tests/test_fields.c" ./*.o -o fields
    "$cc" -std=c99 -I"$root/src" "$app" "$root/tests/test_setup.c" ./*.o -o setup
    "$cc" -std=c99 -I"$root/src" "$app" "$root/tests/test_main.c" \
        "$root/tests/test_commands.c" "$root/tests/test_codec.c" \
        "$root/tests/test_instances.c" "$root/tests/test_synclink.c" ./*.o -o api
    "$cxx" -std=c++11 -I"$root/src" "$app" "$root/tests/consumer/main.cpp" ./*.o -o consumer
    ./fields
    ./setup
    ./api
    ./consumer
    echo "Passed library $build, application $app"
done
