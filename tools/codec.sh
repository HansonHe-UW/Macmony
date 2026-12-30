#!/bin/bash
# Minimal guest-only video decoder. No network, audio, player or encoder.
set -euo pipefail
cd "$(dirname "$0")/.."
source tools/env.sh
archive=build/ffmpeg-8.1.1.tar.xz
test -e "$archive" || curl -fsSL --proto '=https' --retry 2 "https://ffmpeg.org/releases/ffmpeg-8.1.1.tar.xz" -o "$archive"
digest=b6863adde98898f42602017462871b5f6333e65aec803fdd7a6308639c52edf3
[ "$(shasum -a 256 "$archive" | cut -d ' ' -f1)" = "$digest" ]
dest="$PWD/build/decoder"
if [ -s "$dest/.complete" ] && [ "$(cat "$dest/.complete")" = "$digest" ] && [ -s "$dest/lib/libavcodec.a" ]; then exit 0;fi
mkdir -p "$dest"
work=$(mktemp -d /private/tmp/hr-ffmpeg.XXXXXX)
trap 'python3 -c "import shutil,sys; shutil.rmtree(sys.argv[1])" "$work"' EXIT
tar xf "$archive" -C "$work"
export ZIG_LOCAL_CACHE_DIR="$work/local" ZIG_GLOBAL_CACHE_DIR="$work/global"
cd "$work/ffmpeg-8.1.1"
export PATH="/opt/homebrew/opt/llvm/bin:$PATH"
export ZIG
cat > "$work/cc" <<'WRAPPER'
#!/bin/sh
case "$*" in
    -v|--version|-V|-dumpversion|-dumpmachine) exec /opt/homebrew/opt/llvm/bin/clang --target=aarch64-linux-musl "$@" ;;
esac
exec "$ZIG" cc -target aarch64-linux-musl -O2 -fno-sanitize=all "$@"
WRAPPER
chmod +x "$work/cc"
./configure --enable-cross-compile --arch=aarch64 --target-os=linux \
    --cc="$work/cc" \
    --ar=llvm-ar --nm=llvm-nm --ranlib=llvm-ranlib --host-cc=/usr/bin/clang \
    --disable-debug --disable-doc --disable-programs --disable-shared --enable-static \
    --disable-network --disable-autodetect --disable-all --disable-everything \
    --enable-avcodec --enable-avutil --enable-decoder=h264,hevc --enable-small \
    --disable-runtime-cpudetect --disable-stripping --prefix="$dest" || { tail -28 ffbuild/config.log; exit 1; }
make -j4 install
cp COPYING.LGPLv2.1 "$dest/"
echo "$digest" > "$dest/.complete"
