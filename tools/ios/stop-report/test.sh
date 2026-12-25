#!/usr/bin/env bash
set -euo pipefail
source_dir=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cxx=${CXX:-clang++-18}
"$cxx" -std=c++20 -O2 -Wall -Wextra -Werror -fno-omit-frame-pointer -shared -fPIC -Wl,-z,lazy -o "$work/libstopreport.so" "$source_dir/StopReport.cpp"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Werror -fno-omit-frame-pointer -rdynamic -pthread -o "$work/host" "$source_dir/StopReportTest.cpp" -ldl
"$work/host" "$work/libstopreport.so"
"$cxx" -std=c++20 -O1 -Wall -Wextra -Werror -I "$source_dir/../../../3rdparty/Vulkan-Headers/include" -o "$work/half" "$source_dir/HalfMathTest.cpp"
"$work/half"
"$cxx" -std=c++20 -O1 -Wall -Wextra -Werror -o "$work/streams" "$source_dir/AudioStreamsTest.cpp"
"$work/streams"
"$cxx" -std=c++20 -O1 -Wall -Wextra -Werror -o "$work/time" "$source_dir/TimeProfileTest.cpp"
"$work/time"
"$cxx" -std=c++20 -O1 -Wall -Wextra -Werror -o "$work/map" "$source_dir/MemoryMapTest.cpp"
"$work/map"
"$cxx" -std=c++20 -O1 -Wall -Wextra -Werror -o "$work/empty" "$source_dir/EmptyMemoryTest.cpp"
"$work/empty"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Werror -pthread -o "$work/heap" "$source_dir/HeapPlacesTest.cpp"
"$work/heap"
"$cxx" -std=c++20 -O1 -Wall -Wextra -Werror -pthread -o "$work/calls" "$source_dir/DriverCallsTest.cpp"
"$work/calls"
"$cxx" -std=c++20 -O1 -Wall -Wextra -Werror -o "$work/video" "$source_dir/VideoPlayerTest.cpp"
"$work/video"
"$cxx" -std=c++20 -O1 -Wall -Wextra -Werror -o "$work/mixer" "$source_dir/MixerWatchTest.cpp"
"$work/mixer"
"$cxx" -std=c++20 -O1 -Wall -Wextra -Werror -o "$work/shaders" "$source_dir/ShaderCompileTest.cpp"
"$work/shaders"
printf 'fragment float4 main0() { return 1.0; }\n' > "$work/one.metal"
python3 "$source_dir/shader_trials.py" "$work/trials" "use+before:first=$work/one.metal" "during+fresh:second=$work/one.metal"
python3 -c 'import struct, sys, zlib
data = open(sys.argv[1], "rb").read()
name, size, flags = struct.unpack_from("<III", data, 8)
assert struct.unpack_from("<II", data) == (0x32585253, 2) and flags == 3 and data[20:20 + name] == b"first\0"
assert zlib.decompress(data[20 + name:20 + name + size], -15) == open(sys.argv[2], "rb").read()
print("ok trials file")' "$work/trials" "$work/one.metal"
STOP_REPORT_TRIALS=$work/trials "$source_dir/build.sh" "$work/trying"
STOP_REPORT_SETTINGS='FIRST_SETTING=1 SECOND_SETTING=two' "$source_dir/build.sh" "$work/set"
strings -a "$work/set/RecompileX-StopReport.dylib" > "$work/set/texts"
for text in FIRST_SETTING=1 SECOND_SETTING=two; do grep -qx "${text%%=*}" "$work/set/texts"; done
echo "ok settings in the tweak"
python3 -c 'import sys
library, trials = (open(path, "rb").read() for path in sys.argv[1:])
assert trials in library
print("ok trials in the tweak")' "$work/trying/RecompileX-StopReport.dylib" "$work/trials"
printf -- '-----BEGIN CERTIFICATE-----\nTEST\n-----END CERTIFICATE-----\n' > "$work/roots.pem"
STOP_REPORT_CERTIFICATES=$work/roots.pem "$source_dir/build.sh" "$work/certified"
strings -a "$work/certified/RecompileX-StopReport.dylib" > "$work/certified/texts"
grep -qx TEST "$work/certified/texts" && grep -qx SSL_CERT_FILE "$work/certified/texts"
echo "ok certificates in the tweak"
"$cxx" -std=c++20 -O1 -Wall -Wextra -Werror -o "$work/rebind" "$source_dir/RebindTest.cpp"
"$source_dir/build.sh" "$work/ios"
library=$work/ios/RecompileX-StopReport.dylib
found=$("$work/rebind" "$library" _raise _mach_task_self_ _absent)
objdump=${OBJDUMP:-llvm-objdump-18}
lazy=$("$objdump" --macho --lazy-bind "$library" | awk '$NF == "_raise" { print tolower($3) }')
bound=$("$objdump" --macho --bind "$library" | awk '$NF == "_mach_task_self_" { print tolower($3) }')
wide() { printf '0x%016x' "$1"; }
expected=$(printf '_raise %s\n_mach_task_self_ %s\n_absent' "$(wide "$lazy")" "$(wide "$bound")")
if [ "$found" != "$expected" ]; then
    printf 'failed rebind\nexpected:\n%s\nfound:\n%s\n' "$expected" "$found"
    exit 1
fi
if [ -n "$("${NM:-llvm-nm-18}" -gU "$library")" ]; then
    echo "failed: the tweak exports a symbol, which could shadow one of the game's"
    exit 1
fi
echo "ok rebind"
"$cxx" -std=c++20 -O1 -Wall -Wextra -Werror -o "$work/inventory" "$source_dir/InventoryTest.cpp"
printf 'extern "C" void Missing(const char*); extern "C" int Other(); int local = 3; int Run() { Missing("crc32 eax, r8b"); Missing("lock bts [rdi], r8"); return Other() + local; }\n' > "$work/listed.cpp"
"$cxx" --target=arm64-apple-ios18.0 -O1 -ffreestanding -c "$work/listed.cpp" -o "$work/listed.o"
for name in First Second; do
    symbol=_Missing
    [ "$name" = First ] || symbol=_Other
    printf -- "--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-ios ]\ninstall-name: '@rpath/%s.prx'\nexports:\n  - targets: [ arm64-ios ]\n    symbols: [ %s ]\n...\n" "$name" "$symbol" > "$work/$name.tbd"
done
"${LD:-ld64.lld-18}" -dylib -arch arm64 -platform_version ios 18.0 18.0 -fixup_chains -install_name @rpath/listed.dylib -o "$work/listed.dylib" "$work/listed.o" "$work/First.tbd" "$work/Second.tbd"
found=$("$work/inventory" "$work/listed.dylib")
expected=$(printf 'library 1 @rpath/First.prx\nlibrary 2 @rpath/Second.prx\nimport 1 _Missing\nimport 2 _Other\ntext crc32 eax, r8b\ntext lock bts [rdi], r8')
if [ "$found" != "$expected" ]; then
    printf 'failed inventory\nexpected:\n%s\nfound:\n%s\n' "$expected" "$found"
    exit 1
fi
echo "ok inventory"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Werror -o "$work/signature" "$source_dir/SignatureTest.cpp" "$source_dir/../probe/GamePackage.cpp" "$source_dir/../probe/IpaArchive.cpp" -lz
printf 'int counters[100000] = {1}; int Next(int at) { return ++counters[at]; }\n' > "$work/signed.cpp"
"$cxx" --target=arm64-apple-macos15.0 -O1 -ffreestanding -c "$work/signed.cpp" -o "$work/signed.o"
printf -- "--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-macos ]\ninstall-name: '/usr/lib/libSystem.B.dylib'\nexports:\n  - targets: [ arm64-macos ]\n    symbols: [ dyld_stub_binder ]\n...\n" > "$work/libSystem.tbd"
for signing in adhoc_codesign no_adhoc_codesign; do
    "${LD:-ld64.lld-18}" -dylib -arch arm64 -platform_version macos 15.0 15.0 "-$signing" -install_name @rpath/signed.dylib -o "$work/$signing.dylib" "$work/signed.o" "$work/libSystem.tbd"
done
"$work/signature" "$work/adhoc_codesign.dylib" "$work/no_adhoc_codesign.dylib"
