#!/bin/bash
# The Mac side of the render pass comparison (tests/PassReplay.cpp). Needs only the Vulkan headers already fetched.
# Run it with a Vulkan loader and an ICD file, for example those beside the Android emulator:
#   V=~/Library/Android/sdk/emulator/lib64/vulkan
#   build/pass-replay hr-pass-1.bin $V/libvulkan.dylib $V/MoltenVK_icd.json out/p1
set -euo pipefail
cd "$(dirname "$0")/.."
clang++ -std=c++17 -O2 -Wall -Wno-missing-field-initializers -Iupstream/Vulkan-Headers/include tests/PassReplay.cpp -o build/pass-replay
