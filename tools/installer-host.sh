#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
swiftc -parse-as-library -swift-version 5 -target arm64-apple-macos14 -framework Virtualization \
    macos/Machine.swift macos/DesktopAudio.swift macos/VulkanEffects.swift macos/MetalDesktop.swift macos/FrameTrial.swift installer/InstallHost.swift -o build/install-host
codesign -s - --force --entitlements macos/Runner.entitlements build/install-host
