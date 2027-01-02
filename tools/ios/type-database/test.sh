#!/usr/bin/env bash
set -euo pipefail
source_dir=$(cd "$(dirname "$0")" && pwd)
player_dir=$(cd "$source_dir/../../../core/recompiler/player" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"${CXX:-clang++-18}" -std=c++20 -O1 -Wall -Wextra -Werror -pthread -I"$player_dir/type-database" -I"$player_dir" -o "$work/test" "$source_dir/TypeDatabaseTest.cpp"
"$work/test"
"$source_dir/build.sh" "$work/ios"
if [ -n "$("${NM:-llvm-nm-18}" -gU "$work/ios/RecompileX-TypeDatabase.dylib")" ]; then
    echo "failed: the tweak exports a symbol, which could shadow one of the game's"
    exit 1
fi
echo "ok tweak"
