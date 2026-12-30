#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
source tools/draw-host.sh
swiftc -parse-as-library -swift-version 5 -target "$hr_target" -framework Virtualization ${hr_spirv[@]+"${hr_spirv[@]}"} \
    macos/Machine.swift macos/DesktopAudio.swift macos/VulkanEffects.swift macos/MetalDesktop.swift macos/FrameTrial.swift macos/DesktopStore.swift tests/DesktopSession.swift -o build/session-test
codesign -s - --force --entitlements macos/Runner.entitlements build/session-test
