#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
work=$(mktemp -d /private/tmp/hr-build.XXXXXX)
app="$work/HarmonyRunner.app"
dest="$app/Contents"
mkdir -p "$dest/MacOS" "$dest/Resources"
source tools/draw-host.sh
swiftc -swift-version 5 -parse-as-library -target "$hr_target" -framework Virtualization ${hr_spirv[@]+"${hr_spirv[@]}"} \
    macos/Machine.swift macos/DesktopAudio.swift macos/VulkanEffects.swift macos/MetalDesktop.swift macos/FrameTrial.swift macos/DesktopStore.swift macos/LabApp.swift macos/Preview.swift -o "$dest/MacOS/HarmonyRunner"
cp -c build/root.img build/seed.img "$dest/Resources/"
if [[ $hr_target == arm64-apple-macos27 ]]; then
    cp "$cross/LICENSE" "$dest/Resources/SPIRV-Cross-LICENSE.txt"
fi
if [ -f build/runtime.img ]; then
    cp -c build/runtime.img "$dest/Resources/"
    cp build/decoder/COPYING.LGPLv2.1 "$dest/Resources/FFmpeg-LGPL-2.1.txt"
fi
cat > "$dest/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>HarmonyRunner</string>
<key>CFBundleIdentifier</key><string>local.hanson.HarmonyRunnerLab</string>
<key>CFBundleName</key><string>HarmonyRunner</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleShortVersionString</key><string>0.7.4</string>
<key>CFBundleVersion</key><string>11</string>
<key>LSMinimumSystemVersion</key><string>14.0</string>
<key>NSHighResolutionCapable</key><true/>
</dict></plist>
PLIST
if [[ $hr_target == arm64-apple-macos27 ]]; then
    plutil -replace LSMinimumSystemVersion -string 27.0 "$dest/Info.plist"
fi
codesign -s - --force --entitlements macos/Runner.entitlements "$app"
codesign --verify --strict "$app"
ditto --noextattr "$app" build/HarmonyRunner.app
codesign --verify build/HarmonyRunner.app
echo "$app" > build/app-path
