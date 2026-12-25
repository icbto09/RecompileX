#!/bin/bash
set -euo pipefail

script_dir=$(cd "$(dirname "$0")" && pwd)
build="$1"
moltenvk="$2"
mkdir -p "$(dirname "$3")"
output="$(cd "$(dirname "$3")" && pwd)/$(basename "$3")"

app="$build/core/recompiler/RxPlayer.app"
[ -x "$app/RxPlayer" ] || { echo "missing $app/RxPlayer" >&2; exit 1; }
[ -f "$build/core/recompiler/librx_runtime.dylib" ] || { echo "missing librx_runtime.dylib" >&2; exit 1; }
[ -f "$moltenvk" ] || { echo "missing $moltenvk" >&2; exit 1; }
display_name=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleDisplayName' "$app/Info.plist")
bundle_executable=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleExecutable' "$app/Info.plist")
[ "$display_name" = "RecompileX" ] || { echo "unexpected app display name in $app/Info.plist" >&2; exit 1; }
[ "$bundle_executable" = "RxPlayer" ] || { echo "unexpected app executable in $app/Info.plist" >&2; exit 1; }
icon_names=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIcons:CFBundlePrimaryIcon:CFBundleIconFiles' "$app/Info.plist")
printf '%s\n' "$icon_names" | grep -Fq 'RecompileXIcon-60@3x' || { echo "missing RecompileX icon metadata in $app/Info.plist" >&2; exit 1; }
for icon in "$script_dir/../../core/recompiler/player/AppIcons"/*.png; do
    [ -f "$app/$(basename "$icon")" ] || { echo "missing app icon $(basename "$icon")" >&2; exit 1; }
done
[ -f "$app/RecompileXLibrary.json" ] || { echo "missing the game library marker in $app" >&2; exit 1; }
prx_count=$(find "$build/core/libs/libs" -type f -name '*.prx' -print | wc -l | tr -d ' ')
[ "$prx_count" -gt 0 ] || { echo "no iOS PRX libraries were built" >&2; exit 1; }

work="$(mktemp -d)"
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/Payload"
cp -R "$app" "$work/Payload/"
python3 "$script_dir/set_linked_sdk.py" "$work/Payload/RxPlayer.app/RxPlayer"
frameworks="$work/Payload/RxPlayer.app/Frameworks"
mkdir -p "$frameworks"
cp "$build"/core/libs/libs/*.prx "$frameworks/"
cp "$build/core/recompiler/librx_runtime.dylib" "$frameworks/"
cp "$moltenvk" "$frameworks/libMoltenVK.dylib"
install_name_tool -id @rpath/libMoltenVK.dylib "$frameworks/libMoltenVK.dylib"
roots=${RECOMPILEX_TRUSTED_ROOTS:-/etc/ssl/cert.pem}
if grep -q -- '-----BEGIN CERTIFICATE-----' "$roots" 2>/dev/null; then
    cp "$roots" "$work/Payload/RxPlayer.app/TrustedRoots.pem"
    chmod 644 "$work/Payload/RxPlayer.app/TrustedRoots.pem"
else
    echo "warning: no certificates in $roots, so games cannot open secure connections" >&2
fi
manifest="$script_dir/../../ios-build-manifest.json"
if [ -f "$manifest" ]; then
    cp "$manifest" "$work/Payload/$(basename "$app")/RecompileXBuildManifest.json"
fi

rm -f "$output"
(cd "$work" && zip -qry "$output" Payload)
bash "$(dirname "$0")/package-unsigned-ipa.sh" "$output"
echo "packaged $prx_count PRX libraries and runtime into $output"
