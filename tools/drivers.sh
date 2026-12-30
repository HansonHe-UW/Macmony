#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
B="$PWD/build/adapted"
dir="$PWD/build/bridge"
mkdir -p "$dir"
crt=$(find build/zig-global -name crt1.o | head -1)
V="upstream/Vulkan-Headers/include"
python3 tools/adapt.py
icd="$B/icd.cc"
if [[ ${HR_VK_STATS:-0} == 1 ]]; then
    python3 -B tools/vk_stats.py
    icd="$B/stats.cc"
fi
if [[ ${HR_VK_EFFECTS:-1} == 1 ]]; then
    python3 -B tools/vk_effects.py "$icd"
    icd="$B/effects.cc"
    if [[ ${HR_DRAW:-1} == 1 ]]; then
        python3 -B tools/vk_draw.py "$icd"
        icd="$B/draw.cc"
    fi
fi
D="$UPSTREAM/drivers"
C=(-DHR_GUEST -target aarch64-linux-musl -O2 -fPIC -fno-sanitize=all -fno-stack-protector -mno-outline-atomics -I"$V")
if [[ ${HR_VK_DIAG:-0} == 1 ]]; then C+=(-DHR_VK_DIAG);fi
if [[ ${HR_VK_STATS:-0} == 1 ]]; then C+=(-DHR_VK_STATS);fi
pace_flags=()
if [[ ${HR_PACE_TEST:-0} == 1 ]]; then pace_flags+=(-DHR_PACE_TEST); fi
probe_flags=()
if [[ ${HR_NET_TEST:-0} == 1 ]]; then
    mkdir -p build/test-include
    ln -sfn "$(xcrun --show-sdk-path)/usr/include/curl" build/test-include/curl
    probe_flags=(-DHR_NET_TEST -Ibuild/test-include)
fi
if [[ ${HR_AUDIO_TEST:-0} == 1 ]]; then probe_flags+=(-DHR_AUDIO_TEST); fi
"$ZIG" cc "${C[@]}" ${probe_flags[@]+"${probe_flags[@]}"} -c guest/runtime/probe.c -o "$dir/probe.o"
"$ZIG" ld.lld -pie -dynamic-linker /system/lib/ld-musl-aarch64.so.1 "$crt" "$dir/probe.o" \
    -Lbuild/root/lib -l:libc.musl-aarch64.so.1 -o "$dir/hr-probe"
"$ZIG" cc "${C[@]}" -c guest/runtime/thread_compat.c -o "$dir/compat.o"
"$ZIG" ld.lld -shared -soname libhr-lavapipe.so -rpath /usr/lib "$dir/compat.o" --no-as-needed \
    -Lbuild/root/usr/lib -l:libvulkan_lvp.so -o "$dir/libhr-lavapipe.so"
"$ZIG" cc "${C[@]}" -std=c++20 -fno-threadsafe-statics -Wno-deprecated-volatile -fno-exceptions -fno-rtti -nostdinc++ \
    -fvisibility=hidden -I"$B" -Ibridge -I"$D" -I"$D/vulkan" -I"$UPSTREAM/protocol" -c "$icd" -o "$dir/icd.o"
"$ZIG" cc "${C[@]}" -fno-exceptions -c guest/runtime/log.cpp -o "$dir/log.o"
"$ZIG" ld.lld -shared --no-undefined -Bsymbolic -soname vulkan.msh.so "$dir"/{icd,log}.o \
    -Lbuild/root/lib -l:libc.musl-aarch64.so.1 -o "$dir/vulkan.msh.so"
# Separate OHOS driver binaries. In the session a commit is synchronous:
# return no release fd only after the display service has copied the frame.
python3 - <<'PY'
from pathlib import Path
p=Path('build/adapted/composer.cc')
s=p.read_text().replace("static int hand(u64 seq){return seq_fd(seq);}",'''static int hand(u64 seq){
    int fd=seq_fd(seq);
    if(fd>=0){ pollfd evt={fd,POLLIN,0};int n=poll(&evt,1,2500);close(fd);
        if(n<=0)fprintf(stderr,"HR: frame acknowledgement timeout\\n"); }
    return -1;
}''')
s=s.replace("fence=hand(f.seq); pthread_mutex_unlock(&M);","pthread_mutex_unlock(&M); fence=hand(f.seq);")
Path("build/adapted/guest-composer.cc").write_text(s)
PY
for spec in "$B/guest-composer.cc:libdisplay_composer_vdi_impl.z.so" "$B/gralloc.cc:libdisplay_buffer_vdi_impl.z.so"; do
    file=${spec%:*}; lib=${spec##*:}
    "$ZIG" cc "${C[@]}" -std=c++20 -fno-threadsafe-statics -Wno-deprecated-volatile -fno-exceptions -fno-rtti -nostdinc++ \
        -fvisibility=hidden -I"$B" -Ibridge -I"$D" -I"$UPSTREAM/protocol" -c "$file" -o "$dir/$lib.o"
    "$ZIG" ld.lld -shared --no-undefined -Bsymbolic -soname "$lib" "$dir/$lib.o" "$dir/log.o" \
        -Lbuild/root/lib -l:libc.musl-aarch64.so.1 -o "$dir/$lib"
done
"$ZIG" cc -target aarch64-linux-musl -std=c++20 -O2 -Wno-deprecated-volatile -fno-exceptions \
    -fno-rtti -nostdinc++ -Ibridge -I"$D" -I"$UPSTREAM/protocol" ${pace_flags[@]+"${pace_flags[@]}"} -c guest/runtime/display.cpp -o "$dir/desktop-display.o"
tools/codec.sh
"$ZIG" cc -target aarch64-linux-musl -std=c++20 -O2 -Wno-deprecated-volatile -fno-exceptions \
    -fno-rtti -nostdinc++ -DSYSTEM_NEW -Ibuild/decoder/include -I"$D" -I"$UPSTREAM/protocol" \
    -c guest/runtime/video.cpp -o "$dir/decoder.o"
"$ZIG" cc -target aarch64-linux-musl -static "$dir/desktop-display.o" "$dir/decoder.o" \
    build/decoder/lib/libavcodec.a build/decoder/lib/libavutil.a -lc -lm -o "$dir/desktop-display"
