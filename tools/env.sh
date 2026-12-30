# Source from the repository root.
export ZIG_LOCAL_CACHE_DIR="$PWD/build/zig-local" ZIG_GLOBAL_CACHE_DIR="$PWD/build/zig-global"
export CLANG_MODULE_CACHE_PATH="$PWD/build/modules"
ZIG="${ZIG:-$PWD/build/toolchain/ziglang/zig}"
UPSTREAM="$PWD/upstream/Droidmony"
export MKE2FS_CONFIG="${MKE2FS_CONFIG:-$(python3 -c 'import shutil,os;print(os.path.join(os.path.dirname(os.path.realpath(shutil.which("mke2fs"))),"mke2fs.conf"))')}"
[ -f "$MKE2FS_CONFIG" ] || unset MKE2FS_CONFIG
