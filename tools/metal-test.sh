#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
work=$(mktemp -d /private/tmp/hr-metal.XXXXXX)
trap 'rm -f "$work/Test.swift"; rmdir "$work"' EXIT
cat macos/MetalDesktop.swift tests/MetalLayers.swift > "$work/Test.swift"
swiftc -swift-version 5 -parse-as-library -target arm64-apple-macos14 -framework Virtualization \
    macos/Machine.swift macos/DesktopAudio.swift macos/VulkanEffects.swift "$work/Test.swift" -o build/metal-layers
./build/metal-layers
