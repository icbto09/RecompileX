#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
cd "$root"

if [ "$(uname -s)" != Darwin ] || [ "$(uname -m)" != arm64 ]; then
    echo "The player builds on an Apple Silicon Mac with Xcode" >&2
    exit 1
fi

missing=()
for tool in cmake ninja ccache pkg-config; do
    command -v "$tool" >/dev/null 2>&1 || missing+=("$tool")
done
if [ "${#missing[@]}" -ne 0 ]; then
    echo "Missing tools: ${missing[*]}. Install them with: brew install cmake ninja ccache pkg-config" >&2
    exit 1
fi

revision=$(git rev-parse HEAD)
cache=${RECOMPILEX_PLAYER_CACHE:-"$HOME/Library/Caches/recompilex/player"}
artifacts=${RECOMPILEX_ARTIFACTS_ROOT:-"$HOME/RecompileX-Artifacts"}/player/$revision
build="$cache/build"
logs="$artifacts/logs"
cores=$(sysctl -n hw.ncpu)
memory_jobs=$(($(sysctl -n hw.memsize) / 2147483648))
jobs=${IOS_BUILD_JOBS:-$((memory_jobs < cores ? memory_jobs : cores))}
[ "$jobs" -ge 1 ] || jobs=1
mkdir -p "$cache" "$logs"
unset CC CXX CPP LD SDKROOT

export CCACHE_DIR="$cache/ccache"
export CCACHE_MAXSIZE=${RECOMPILEX_PLAYER_CCACHE_MAXSIZE:-6G}
export CCACHE_COMPILERCHECK=content
export IOS_TARGET_ARCH=arm64
export IOS_DEPLOYMENT_TARGET=18.0
export IOS_BUILD_JOBS="$jobs"
export IOS_SDK_PATH=$(xcrun --sdk iphoneos --show-sdk-path)
export IOS_SDK_VERSION=$(xcrun --sdk iphoneos --show-sdk-version)
export IOS_TARGET_TRIPLE="arm64-apple-ios$IOS_DEPLOYMENT_TARGET"

started=$SECONDS
stage() {
    printf '\n[%d of 7] %s (%d min so far)\n' "$1" "$2" "$(((SECONDS - started) / 60))"
}

logged() {
    local log="$logs/$1.log"
    shift
    if ! "$@" > "$log" 2>&1; then
        grep -nE "error:|FAILED:|Undefined symbols|ld: " "$log" | head -40 >&2 || true
        tail -25 "$log" >&2
        printf '\nThis step failed. Its full log is %s\n' "$log" >&2
        exit 1
    fi
}

identity() {
    { xcodebuild -version; xcrun --find clang; printf '%s\n' "$IOS_SDK_PATH" "$IOS_SDK_VERSION" "$IOS_TARGET_TRIPLE"; "$@"; } | shasum -a 256 | awk '{ print $1 }'
}

host_tool_inputs() {
    git ls-tree HEAD core/libs/nid 3rdparty/sqlite 3rdparty/glslang tools/ios/build-host-tools.sh
}

ffmpeg_inputs() {
    git ls-tree HEAD 3rdparty/ffmpeg-core tools/ios/build-ffmpeg.sh tools/ios/triplets/arm64-ios-release.cmake
}

stage 1 "Checking the source and the SDK"
logged sdk bash tools/ios/verify-ios-sdk.sh
for leftover in _package artifacts; do rm -rf "3rdparty/ffmpeg-core/$leftover"; done
logged submodules git submodule update --init --recursive
logged provenance python3 tools/ios/verify-ios-build-provenance.py

stage 2 "Preparing the tools that run on this Mac"
host_tools="$cache/host-tools"
host_key=$(identity host_tool_inputs)
if [ ! -f "$host_tools/tools.key" ] || [ "$(cat "$host_tools/tools.key")" != "$host_key" ]; then
    rm -rf "$host_tools"
    logged host-tools bash tools/ios/build-host-tools.sh "$host_tools"
    printf '%s\n' "$host_key" > "$host_tools/tools.key"
fi

stage 3 "Preparing FFmpeg"
ffmpeg="$cache/ffmpeg-ios"
ffmpeg_key=$(identity ffmpeg_inputs)
if [ ! -f "$ffmpeg/ffmpeg.key" ] || [ "$(cat "$ffmpeg/ffmpeg.key")" != "$ffmpeg_key" ] || [ ! -f "$ffmpeg/lib/libavcodec.a" ]; then
    rm -rf "$ffmpeg"
    logged ffmpeg bash tools/ios/build-ffmpeg.sh "$ffmpeg" "$cache/ffmpeg-work"
    printf '%s\n' "$ffmpeg_key" > "$ffmpeg/ffmpeg.key"
fi

stage 4 "Building MoltenVK with mesh shaders"
logged moltenvk bash tools/ios/build-moltenvk.sh "$cache/moltenvk" "$cache/moltenvk-work"
moltenvk="$cache/moltenvk/libMoltenVK.dylib"

stage 5 "Building the libraries and the player; the first time this takes by far the longest"
logged configure cmake -S . -B "$build" -G Ninja \
    -DCMAKE_SYSTEM_NAME=iOS \
    -DCMAKE_OSX_SYSROOT="$IOS_SDK_PATH" \
    -DCMAKE_OSX_ARCHITECTURES=arm64 \
    -DCMAKE_OSX_DEPLOYMENT_TARGET="$IOS_DEPLOYMENT_TARGET" \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=OFF \
    -DCMAKE_C_COMPILER_LAUNCHER=ccache \
    -DCMAKE_CXX_COMPILER_LAUNCHER=ccache \
    -DANYPS5_HOST_TOOLS_DIR="$host_tools" \
    -DANYPS5_SKIP_FFMPEG=OFF \
    -DFFMPEG_PREBUILT_DIR="$ffmpeg"
logged build cmake --build "$build" --target libs rx_player rx_runtime --parallel "$jobs" -- -k 0
python3 tools/ios/summarize_build.py "$logs/build.log" --built "$build/core/libs/libs" --root "$root" > "$artifacts/build-summary.md"

stage 6 "Writing the build record"
logged manifest python3 tools/ios/write-ios-library-manifest.py --mode all --build "$build" --output "$root/ios-build-manifest.json"
cp "$root/ios-build-manifest.json" "$artifacts/build-manifest.json"

stage 7 "Packaging"
player="$artifacts/RxPlayer-$revision-unsigned.ipa"
logged package bash tools/ios/package-player.sh "$build" "$moltenvk" "$player"
shasum -a 256 "$player" | awk '{ print $1 }' > "$artifacts/sha256.txt"

printf '\nThe player is ready after %d min:\n%s\nSHA-256 %s\n' "$(((SECONDS - started) / 60))" "$player" "$(cat "$artifacts/sha256.txt")"
[ -n "${RECOMPILEX_NO_REVEAL:-}" ] || open -R "$player" >/dev/null 2>&1 || true
