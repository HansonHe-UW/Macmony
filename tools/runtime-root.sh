#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
tools/drivers.sh
python3 tools/runtime.py
# Stage a new filesystem outside any cloud-synced build tree.
base=$(mktemp -d /private/tmp/hr-root.XXXXXX)
trap 'python3 -c "import shutil,sys; shutil.rmtree(sys.argv[1])" "$base"' EXIT
if find build/root/usr/lib build/root/lib -name '* [0-9]*' | grep -q .; then
    echo "Duplicate files in Alpine tree. Restore pinned inputs first." >&2
    exit 1
fi
mkdir -p "$base"/{dev,proc,sys,run,tmp,data,system,opt/hr,usr/lib}
cp -c build/root/{probe,msh} "$base/"
cp -c build/bridge/libhr-lavapipe.so "$base/usr/lib/"
cp -c build/bridge/{hr-probe,vulkan.msh.so,libdisplay_buffer_vdi_impl.z.so,libdisplay_composer_vdi_impl.z.so,desktop-display} "$base/opt/hr/"
cp build/host-runtime/build/msh "$base/opt/hr/runtime"
python3 -B tools/pointer.py "$base/opt/hr/pointer.json"
# Sideloading (guest/runtime/sign.h): upstream's signer and the Java runtime it needs, both as in the installer image.
jar=build/install-root/opt/hr/installer.jar
if [ ! -s "$jar" ] || [ installer/Sign.kt -nt "$jar" ] || ! unzip -l "$jar" | grep -q 'hr/SignKt.class'; then tools/kotlin.sh; fi
[ -x build/install-root/usr/lib/jvm/java-21-openjdk/bin/java ] || { echo "Java runtime missing: run tools/installer-root.sh first" >&2; exit 1; }
cp -c "$jar" build/install-root/opt/hr/kotlin-stdlib.jar "$base/opt/hr/"
cp -cRP build/root/lib "$base/"
cp -cRP build/root/usr/lib "$base/usr/"
cp -cRP build/install-root/usr/lib/jvm "$base/usr/lib/"
extra=()
if [[ ${HR_PACE_TEST:-0} == 1 ]]; then extra+=(-DHR_PACE_TEST); fi
if [[ ${HR_HUD_TEST:-0} == 1 ]]; then extra+=(-DHR_HUD_TEST); fi
if [[ ${HR_VK_EFFECTS:-1} == 1 ]]; then extra+=(-DHR_VK_EFFECTS); fi
if [[ ${HR_VK_STATS:-0} == 1 ]]; then extra+=(-DHR_VK_STATS); fi
if [[ ${HR_AUDIO_TEST:-0} == 1 ]]; then extra+=(-DHR_AUDIO_TEST); fi
if [[ ${HR_NET_TEST:-0} == 1 ]]; then extra+=(-DHR_NET_TEST); fi
if [[ ${HR_INPUT_TEST:-0} == 1 ]]; then extra+=(-DHR_INPUT_TEST); fi
if [[ ${HR_PRELOAD_TEST:-0} == 1 ]]; then extra+=(-DHR_PRELOAD_TEST); fi
"$ZIG" cc -target aarch64-linux-musl -O2 -Wall -Wextra -Werror -static -DHR_RUNTIME ${extra[@]+"${extra[@]}"} guest/init.c -o "$base/init"
img=$(mktemp "$PWD/build/runtime.XXXXXX")
mke2fs -t ext4 -I 256 -F -q -b 4096 -L HR_RUNTIME -d "$base" "$img" 640M
mv "$img" build/runtime.img
tools/installer-host.sh
