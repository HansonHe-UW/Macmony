#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
img=$(mktemp "$PWD/build/root.XXXXXX")
mke2fs -t ext4 -F -q -I 256 -b 4096 -L HR_ROOT -d build/root "$img" "${ROOT_MB:-320}M"
mv "$img" build/root.img
if ! test -e build/seed.img; then
    seed=$(mktemp "$PWD/build/seed.XXXXXX")
    mke2fs -t ext4 -F -q -I 256 -b 4096 -L HR_TEST "$seed" 96M
    mv "$seed" build/seed.img
fi
