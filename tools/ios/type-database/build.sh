#!/usr/bin/env bash
set -euo pipefail
source_dir=$(cd "$(dirname "$0")" && pwd)
reader_dir=$(cd "$source_dir/../../../core/recompiler/player/type-database" && pwd)
output=${1:?usage: build.sh <output folder>}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$output"
symbols="'dyld_stub_binder', '_dlsym', '_malloc', '_free', '_usleep', '_time', '_pthread_create', '_write', '_getenv', '_mach_task_self_', '_vm_read_overwrite', '_vm_write', '_memset', '_memcpy', '_bzero'"
printf -- "--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-ios ]\ninstall-name: '/usr/lib/libSystem.B.dylib'\ncurrent-version: 0\ncompatibility-version: 0\nexports:\n  - targets: [ arm64-ios ]\n    symbols: [ %s ]\n...\n" "$symbols" > "$work/libSystem.tbd"
"${CXX:-clang++-18}" --target=arm64-apple-ios18.0 -std=c++20 -O2 -Wall -Wextra -Werror -ffreestanding -fvisibility=hidden -fno-stack-protector -fno-exceptions -fno-rtti -fno-threadsafe-statics -nostdinc++ -I"$reader_dir" -c "$source_dir/TypeDatabaseTweak.cpp" -o "$work/tweak.o"
"${LD:-ld64.lld-18}" -dylib -arch arm64 -platform_version ios 18.0 18.0 -install_name @rpath/RecompileX-TypeDatabase.dylib -o "$output/RecompileX-TypeDatabase.dylib" "$work/tweak.o" "$work/libSystem.tbd"
