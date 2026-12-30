#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
D="$UPSTREAM/drivers"
B="$PWD/build/adapted"
[ "$(git -C upstream/Vulkan-Headers rev-parse HEAD)" = b5c8f996196ba4aa6d8f97e52b5d3b6e70f7e4e2 ]
python3 tools/adapt.py
if [ ! -x build/glslangValidator ]; then
    install -m 0755 "${GLSLANG:-$HOME/Library/Android/sdk/emulator/lib64/vulkan/glslangValidator}" build/glslangValidator
fi
for f in shrink.comp across.comp down.frag all.vert; do
    build/glslangValidator -V --target-env vulkan1.1 -Os "$D/vulkan/blur/$f" --vn sh_${f%.*} -o "$B/$f.h" >/dev/null
done
build/glslangValidator -V --target-env vulkan1.1 bridge/pattern.comp --vn pattern -o "$B/pattern.h"
flags=(-target aarch64-linux-musl -dynamic -O2 -Wno-deprecated-volatile -fno-threadsafe-statics -fno-exceptions -fno-rtti -fno-sanitize=all -nostdinc++ -std=c++20 -DSYSTEM_NEW -I"$B" -Ibridge -I"$D" -I"$D/vulkan" -I"$UPSTREAM/protocol" -Iupstream/Vulkan-Headers/include)
for source in "$B"/composer.cc bridge/buffers.cpp bridge/render.cpp bridge/server.cpp; do
    file=$(basename "$source")
    "$ZIG" cc "${flags[@]}" -c "$source" -o "$B/${file%.*}.o"
done
crt=$(find build/zig-global -name crt1.o | head -1)
if [ -z "$crt" ]; then
    "$ZIG" cc -target aarch64-linux-musl -static -O2 guest/init.c -o build/tool-init
    crt=$(find build/zig-global -name crt1.o | head -1)
fi
"$ZIG" ld.lld -dynamic-linker /lib/ld-musl-aarch64.so.1 "$crt" "$B"/{composer,buffers,render,server}.o \
    -Lbuild/root/lib -l:libc.musl-aarch64.so.1 -o build/root/display-test
