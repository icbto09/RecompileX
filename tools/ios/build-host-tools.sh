#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 1 ]; then
    echo "usage: $0 <output-directory>" >&2
    exit 2
fi

root=$(cd "$(dirname "$0")/../.." && pwd)
out=$(mkdir -p "$1" && cd "$1" && pwd)
cc=${HOST_CC:-cc}
cxx=${HOST_CXX:-c++}
jobs=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)

"$cxx" -std=c++20 -O2 -I"$root/core/libs/nid/include" "$root"/core/libs/nid/src/*.cpp -o "$out/nid_patcher"

sqlite="$root/3rdparty/sqlite"
for tool in lemon mkkeywordhash mksourceid; do
    "$cc" -O2 "$sqlite/tool/$tool.c" -o "$out/$tool"
done
"$cc" -O2 -DHAVE_REALPATH "$sqlite/autosetup/jimsh0.c" -o "$out/jimsh"

glslangBuild="$out/glslang-build"
cmake -S "$root/3rdparty/glslang" -B "$glslangBuild" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_COMPILER="$cc" -DCMAKE_CXX_COMPILER="$cxx" \
    -DBUILD_SHARED_LIBS=OFF -DBUILD_EXTERNAL=OFF -DGLSLANG_TESTS=OFF \
    -DGLSLANG_ENABLE_INSTALL=OFF -DENABLE_GLSLANG_BINARIES=ON -DENABLE_SPIRV=ON \
    -DENABLE_SPVREMAPPER=OFF -DENABLE_OPT=OFF -DALLOW_EXTERNAL_SPIRV_TOOLS=OFF
cmake --build "$glslangBuild" --target glslang-standalone -j "$jobs"
glslangBinary=$(find "$glslangBuild" -type f -name glslang -perm -u+x | head -n 1)
if [ -z "$glslangBinary" ]; then
    echo "glslang was built but its executable was not found under $glslangBuild" >&2
    exit 1
fi
cp "$glslangBinary" "$out/glslang"

for tool in nid_patcher lemon mkkeywordhash mksourceid jimsh glslang; do
    test -x "$out/$tool"
done
echo "Host tools are in $out"
