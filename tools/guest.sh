#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
[ "$(git -C "$UPSTREAM" rev-parse HEAD)" = 0cf79837cbbf22e7ff7d093abc5422316e1a81e4 ]
[ -s "$UPSTREAM/build/msh" ] || sh "$UPSTREAM/runtime/build.sh"
mkdir -p build/root/{dev,proc,sys,run,tmp,data,system}
cp "$UPSTREAM/build/msh" build/root/msh
"$ZIG" cc -target aarch64-linux-musl -nostdlib -static guest/probe.S -o build/root/probe
"$ZIG" cc -target aarch64-linux-musl -O2 -Wall -Wextra -Werror -static guest/init.c -o build/root/init
tools/image.sh
