#!/usr/bin/env bash
set -euo pipefail
source_dir=$(cd "$(dirname "$0")" && pwd)
output=${1:?usage: build.sh <output folder>}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$output"
symbols="'dyld_stub_binder', '_mach_task_self_', '_mach_thread_self', '_thread_suspend', '_thread_resume', '_thread_get_state', '_thread_info', '_task_threads', '_vm_deallocate', '_pthread_set_qos_class_self_np', '_task_info', '_task_set_exception_ports', '_mach_port_allocate', '_mach_port_insert_right', '_mach_port_deallocate', '_mach_msg', '_vm_protect', '_mincore', '_pthread_get_stackaddr_np', '_pthread_get_stacksize_np', '_pthread_attr_setstacksize', '__Exit', '_os_proc_available_memory', '_vm_read_overwrite', '_dlsym', '_dlopen', '_malloc', '_dladdr', '_setenv', '_getenv', '_sigaction', '_sigaltstack', '_raise', '_atexit', '_usleep', '_pthread_self', '_pthread_getname_np', '_pthread_from_mach_thread_np', '_pthread_create', '_write', '_memset', '_bzero', '__exit', '_exit', '___error', '_mprotect', '_open', '_close', '_pread', '_getpid', '_csops', '_clock_gettime_nsec_np', '_CC_SHA256', '__dyld_image_count', '__dyld_get_image_header', '__dyld_get_image_name', '_memcmp', '_memcpy'"
printf -- "--- !tapi-tbd\ntbd-version: 4\ntargets: [ arm64-ios ]\ninstall-name: '/usr/lib/libSystem.B.dylib'\ncurrent-version: 0\ncompatibility-version: 0\nexports:\n  - targets: [ arm64-ios ]\n    symbols: [ %s ]\n...\n" "$symbols" > "$work/libSystem.tbd"
objects=("$work/StopReport.o")
include_file() {
    printf '.section __TEXT,__const\n.private_extern _%s\n.private_extern _%sEnd\n.globl _%s\n.globl _%sEnd\n.p2align 4\n_%s:\n.incbin "%s"\n_%sEnd:\n.byte 0\n' "$1" "$1" "$1" "$1" "$1" "$(realpath "$2")" "$1" > "$work/$1.s"
    "${CXX:-clang++-18}" --target=arm64-apple-ios18.0 -c "$work/$1.s" -o "$work/$1.o"
    objects+=("$work/$1.o")
}
[ -z "${STOP_REPORT_TRIALS:-}" ] || include_file stopReportTrials "$STOP_REPORT_TRIALS"
[ -z "${STOP_REPORT_CERTIFICATES:-}" ] || include_file stopReportCertificates "$STOP_REPORT_CERTIFICATES"
settings=()
if [ -n "${STOP_REPORT_SETTINGS:-}" ]; then
    pairs=
    for setting in $STOP_REPORT_SETTINGS; do pairs+="{\"${setting%%=*}\", \"${setting#*=}\"}, "; done
    settings=("-DSTOP_REPORT_SETTINGS=$pairs")
fi
"${CXX:-clang++-18}" --target=arm64-apple-ios18.0 -std=c++20 -O2 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -funwind-tables -fno-exceptions -fno-rtti -nostdinc++ ${STOP_REPORT_THOROUGH:+-DSTOP_REPORT_THOROUGH} ${STOP_REPORT_TRIALS:+-DSTOP_REPORT_TRIALS} ${STOP_REPORT_CERTIFICATES:+-DSTOP_REPORT_CERTIFICATES} ${settings[@]+"${settings[@]}"} -c "$source_dir/StopReport.cpp" -o "$work/StopReport.o"
"${LD:-ld64.lld-18}" -dylib -arch arm64 -platform_version ios 18.0 18.0 -install_name @rpath/RecompileX-StopReport.dylib -o "$output/RecompileX-StopReport.dylib" "${objects[@]}" "$work/libSystem.tbd"
