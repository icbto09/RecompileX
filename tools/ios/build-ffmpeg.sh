#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo "usage: $0 <output-directory> [<work-directory>]" >&2
    exit 2
fi

root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mkdir -p "$1" && cd "$1" && pwd)
work=$(mkdir -p "${2:-$out-work}" && cd "${2:-$out-work}" && pwd)
core="$root/3rdparty/ffmpeg-core"
triplet=arm64-ios-release
name=ios-arm64

if [ ! -f "$core/ffmpeg.patch" ]; then
    echo "$core/ffmpeg.patch is missing; run git submodule update --init 3rdparty/ffmpeg-core" >&2
    exit 1
fi

blob=$(sed -n 's/^index \([0-9a-f]*\)\.\..*/\1/p' "$core/ffmpeg.patch" | head -n 1)
vcpkg="$work/vcpkg"
if [ ! -d "$vcpkg/.git" ]; then
    git clone --filter=blob:none https://github.com/microsoft/vcpkg "$vcpkg"
fi

commit=$(git -C "$vcpkg" log --format='commit %H' --raw --abbrev=40 --no-renames -- ports/ffmpeg/portfile.cmake |
    awk -v blob="$blob" '/^commit /{current=$2} /^:/ && found == "" && index($4, blob) == 1 {found=current} END {print found}')
if [ -z "$commit" ]; then
    echo "No vcpkg commit has the FFmpeg portfile ($blob) that ffmpeg.patch was made for" >&2
    exit 1
fi
echo "Using vcpkg $commit, where ports/ffmpeg/portfile.cmake is $blob"
git -C "$vcpkg" checkout --force --detach "$commit"
git -C "$vcpkg" clean -fdq ports/ffmpeg
git -C "$vcpkg" apply "$core/ffmpeg.patch"

"$vcpkg/bootstrap-vcpkg.sh" -disableMetrics
cd "$work"
"$vcpkg/vcpkg" install "ffmpeg[core,avcodec,avformat,avfilter,swresample,swscale]:$triplet" \
    --overlay-triplets="$root/tools/ios/triplets"

rm -rf "$core/_package" "$core/artifacts"
VCPKG_ROOT="$vcpkg" python3 "$core/scripts/package.py" --triplet "$triplet" --name "$name"
rm -rf "$out"
mkdir -p "$out"
(cd "$out" && unzip -q "$core/artifacts/ffmpeg-$name.zip")
mkdir -p "$work/artifacts"
mv "$core/artifacts/"* "$work/artifacts/"
rm -rf "$core/_package" "$core/artifacts"

test -f "$out/include/libavcodec/avcodec.h"
test -f "$out/lib/libavcodec.a"
echo "FFmpeg for iOS is in $out"
