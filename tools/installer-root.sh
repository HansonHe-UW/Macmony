#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
base="$PWD/build/install-root"
dst="$base/opt/hr"
mkdir -p "$base"/{proc,sys,dev,tmp,run,data,input,lib,usr/lib,etc} "$dst"
check() {
    [ "$(shasum -a 256 "$1" | awk '{print $1}')" = "$2" ] || { echo "Digest mismatch: $1"; exit 1; }
}
jre=build/apks/openjdk21-jre-headless-21.0.11_p10-r0.apk
apk=build/droidmony-0.2.0.apk
check "$jre" ac058a82b572309893238fa1780841e7aa03a777e11b62b9110f6d445edac24b
check "$apk" 677ff3cda274d7450d34e5cb1d8da7ee2bf8045ed8021f699888548af74fbdb3
if [ ! -x "$base/usr/lib/jvm/java-21-openjdk/bin/java" ]; then
    tar -xzf "$jre" -C "$base" usr/lib/jvm
fi
cp -RP build/root/lib/* "$base/lib/"
cp -RP build/root/usr/lib/lib{z.so*,gcc_s.so*,stdc++.so*} "$base/usr/lib/"
cp build/root/{msh,probe} "$base/"
echo 'root:x:0:0:root:/tmp:/bin/false' > "$base/etc/passwd"
unzip -p "$apk" assets/msh.bin > "$dst/msh.bin"
unzip -p "$apk" lib/arm64-v8a/libmsh.so > "$dst/runtime"
chmod 755 "$dst/runtime"
[ -x "$dst/image" ] || "$ZIG" c++ -target aarch64-linux-musl -O2 -static -std=c++20 -DMAIN -fno-exceptions -fno-rtti "$UPSTREAM/native/image.cc" -o "$dst/image"
[ -s "$dst/installer.jar" ] || tools/kotlin.sh
"$ZIG" cc -target aarch64-linux-musl -O2 -Wall -Wextra -Werror -static -DHR_INSTALLER guest/init.c -o "$base/init"
img=$(mktemp "$PWD/build/setup.XXXXXX")
mke2fs -t ext4 -I 256 -F -q -b 4096 -L HR_SETUP -d "$base" "$img" 384M
mv "$img" build/setup.img
