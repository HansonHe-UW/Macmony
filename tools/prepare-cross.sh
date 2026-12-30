#!/bin/bash
# Local development dependency for the Apple Silicon macOS 27 test build.
set -euo pipefail
cd "$(dirname "$0")/.."
name=spirv-cross--1.4.363.0.arm64_golden_gate.bottle.tar.gz
expected=a62dcfc77bfc53b7c3801a3360591ce39cca2f8f417fe4a5f60f6bca698a455e
if [ "$#" -eq 1 ]; then
    archive=$1
else
    HOMEBREW_NO_AUTO_UPDATE=1 brew fetch --bottle-tag=arm64_golden_gate spirv-cross
    archive=$(find "$(brew --cache)/downloads" -name "*--$name" -print -quit)
fi
if [ ! -f "$archive" ] || [ "$(shasum -a 256 "$archive" | cut -d ' ' -f 1)" != "$expected" ]; then
    echo "Missing or incorrect pinned SPIRV-Cross bottle. Supply the verified $name path." >&2
    exit 1
fi
mkdir -p build/toolchain
tar -xzf "$archive" -C build/toolchain spirv-cross/1.4.363.0
test -s build/toolchain/spirv-cross/1.4.363.0/lib/libspirv-cross-msl.a
