#!/bin/bash
# Build tools only. This command never requests Huawei firmware or starts a VM.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p upstream build/apks
for tool in git swiftc clang mke2fs curl shasum codesign python3; do
    command -v "$tool" >/dev/null || { echo "Missing $tool"; exit 1; }
done
test -e upstream/Droidmony || git clone --depth 1 --branch v0.2.0 https://github.com/NarYuki/Droidmony.git upstream/Droidmony
test -e upstream/Vulkan-Headers || git clone --depth 1 --branch v1.4.341 https://github.com/KhronosGroup/Vulkan-Headers.git upstream/Vulkan-Headers
source tools/env.sh
[ "$(git -C "$UPSTREAM" rev-parse HEAD)" = 0cf79837cbbf22e7ff7d093abc5422316e1a81e4 ]
[ "$(git -C upstream/Vulkan-Headers rev-parse HEAD)" = b5c8f996196ba4aa6d8f97e52b5d3b6e70f7e4e2 ]
if [ ! -x "$ZIG" ]; then
    python3 -m pip install --disable-pip-version-check --target build/toolchain --only-binary=:all: ziglang==0.14.1
fi
python3 tools/alpine.py
sh "$UPSTREAM/runtime/build.sh"
tools/graphics.sh
tools/guest.sh
tools/host.sh
if [ "${1:-}" = "--installer" ]; then
    jre=openjdk21-jre-headless-21.0.11_p10-r0.apk
    test -f "build/apks/$jre" || curl -fsSL --proto '=https' --retry 2 "https://dl-cdn.alpinelinux.org/alpine/v3.22/community/aarch64/$jre" -o "build/apks/$jre"
    test -f build/droidmony-0.2.0.apk || curl -fsSL --proto '=https' --retry 2 "https://github.com/NarYuki/Droidmony/releases/download/v0.2.0/droidmony-0.2.0.apk" -o build/droidmony-0.2.0.apk
    tools/kotlin.sh
    tools/installer-root.sh
    tools/runtime-root.sh
fi
tools/app.sh
