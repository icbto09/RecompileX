# iOS port (RecompileX)

RecompileX is a fork of AnyPS5 that aims to run PS5 games natively on an iPhone. AnyPS5 already turns a PS5 executable into a native program that links against reimplemented system libraries. On a PC or an Intel Mac the game's code stays x86-64 and runs directly on the CPU. An iPhone has an ARM64 CPU and allows no just-in-time translation without a debugger attached, so the port needs three things:

1. **The system libraries built for iOS ARM64.** This is the first stage and needs no game files.
2. **A static recompiler** that turns the game's x86-64 code into ARM64 when it is converted, and small bridges where recompiled code calls a library, since the two follow different calling conventions (System V x86-64 and AAPCS64). How it works and where it stands: [RECOMPILER](RECOMPILER.md).
3. **An iOS app** that holds the recompiled game and the libraries, with the game's data imported on the device.

## Stage 1: the libraries

### Building

The iOS build is a cross build: it runs on a Mac and makes code for the iPhone. Some steps of the build run small programs that generate code (the NID patcher, the glslang shader compiler, the SQLite parser generators). A program built for the iPhone cannot run on the Mac, so those are built for the Mac first:

```
tools/ios/build-host-tools.sh ../host-tools
tools/ios/build-ffmpeg.sh ../ffmpeg-ios
cmake -S . -B build-ios -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
  -DANYPS5_HOST_TOOLS_DIR=../host-tools -DFFMPEG_PREBUILT_DIR=../ffmpeg-ios
cmake --build build-ios --target libs -- -k 0
```

The **iOS libraries** workflow (`.github/workflows/ios-libs.yml`) does the same on GitHub. It only runs when started from the Actions tab. With *keep going* on, it builds everything it can and the run summary lists every library that failed and why, grouped by kind.

FFmpeg comes from the same vcpkg recipe as the desktop packages (`3rdparty/ffmpeg-core/ffmpeg.patch`), at the vcpkg commit that patch was made for, built with the `arm64-ios-release` triplet in `tools/ios/triplets`. The first run builds it (about half an hour); later runs take it from the cache.

### What the iOS configuration changes

| Change | Why |
| --- | --- |
| `CMAKE_SYSTEM_NAME=iOS` skips the x86-64 lock on Apple hosts | The desktop Mac build is x86-64 only, because the game code it runs is x86-64 under Rosetta |
| `cmake/HostTools.cmake` imports the generators from `ANYPS5_HOST_TOOLS_DIR` in any cross build | Generators built for the target cannot run on the build machine |
| `nid_patcher`, `glslang` and the SQLite tools come from there | Same reason |
| Mach-O NID patching rounds `__LINKEDIT` to 16 KiB pages for ARM64 images | ARM64 Mach-O segments are 16 KiB aligned; x86-64 ones 4 KiB |
| Libraries are linked with `-no_adhoc_codesign` | The ARM64 linker signs every image, and the NID patcher cannot grow a signed image; the app is signed when it is packaged |
| No mimalloc on iOS | Its macOS mode replaces the system allocator through interposing and a restart with `DYLD_INSERT_LIBRARIES`, neither of which iOS allows |
| No libusb on iOS | It needs IOKit, which iOS apps cannot use; `libSceUsbd` needs another answer |
| The relinker and the library oracle are not built | They are tools that run on the Mac, not on the phone |
| `cmake/IosDarwinHeaders.cmake` copies `mach/mach_vm.h`, `libproc.h`, `sys/proc_info.h`, `net/route.h`, `net/if_media.h`, `netinet/tcp_fsm.h` and `sys/random.h` from the macOS SDK into the build | The iOS SDK leaves these out (or stubs `mach_vm.h` with an error) although the iPhone runs the same XNU kernel and exports what they declare |
| pixman builds its SSE2 and SSSE3 code only on x86-64; libusb builds its null backend on iOS | There is no SSE on ARM64, and no USB access for apps |
| `ANYPS5_RX_BRIDGES` (on by default) generates `rx_bridges/<library>/Bridges.cpp` for every library and links `rx_runtime` as a shared library ([RECOMPILER.md](RECOMPILER.md#bridges-for-anyps5s-libraries)) | Recompiled game code calls the libraries by the x86-64 convention, and each bridge converts one export's arguments and result; the probe that classifies structs compiles the headers for `x86_64-apple-macos`, so the macOS SDK must be installed, as it is with Xcode |

### What to expect from the first build

Most of the code is portable C++ and should build as it is. The failures fall into a few kinds:

- **Host code with x86 instructions or intrinsics** that has a portable or ARM64 equivalent: SIMD string and memory routines (`libc/src/Strings.cpp`, `libSceLibcInternal/VectorAlgorithms.cpp`), time stamps (`rdtsc`), spin-wait hints (`pause`), host CPU queries (`libkernel/System/src/HostCpu.cpp`), the AGC driver's guest memory helpers. These are fixed one by one.
- **Code that works on the guest CPU's state**: x87 and MXCSR control words, guest TLS through `fs`, thread and fiber start trampolines, user contexts, `setjmp`/`longjmp`, exception unwinding through guest frames, and the export forwarders of `libSceLibreSsl3` and `libSceNKWebKit`. Natively the game's code and these libraries share one x86-64 CPU. On the iPhone the game's registers live in the recompiler's context structure, so these places become calls into the recompiler runtime. They are designed together with stage 2.
- **macOS-only APIs** that iOS lacks or restricts: process restart and `execv`, AppKit, parts of the Mach VM interface. Each gets an iOS path.
- **Libraries with no iOS counterpart** (USB): they get a stub that reports the device as absent through `NotImplemented_nid_no_patch`.


### Where the port stands

libc and libkernel no longer depend on running on an x86-64 CPU, and neither do `libSceLibcInternal`, `libSceFiber`, `libSceAudio3d` and `libSceAudioPropagation`:

- The guest's MXCSR, x87 control word and flags are read and written through `GuestCpu.hpp`, which on ARM64 goes to the calling thread's recompiler context.
- `long double` is the host `double` on Apple ARM64 (`GuestLongDouble.hpp` converts the guest's 80-bit values), as decided for the first games.
- The variadic exports receive the guest's System V `va_list` through the recompiler's bridges; `HostVaList.hpp` keeps native callers on x86-64 working as before.
- `PortableSse.hpp` gives `VectorAlgorithms.cpp` the 38 SSE intrinsics it uses with x86 results, checked against the real instructions.
- Guest threads start through `rx::CallGuest` on ARM64.
- `setjmp`/`longjmp`, `sigsetjmp`, user contexts and fiber switching stop with `NotImplemented` on ARM64 until the recompiler handles non-local control flow. Their exact limits are in the debt files of each library.

These were checked by compiling every source file of these libraries for ARM64 on Linux and by comparing each replacement with the x86 instruction it stands for. The Apple-specific paths are checked by the iOS build.

## Decisions

- **`long double`.** The guest's `long double` is the x87 80-bit format; on Apple ARM64 `long double` is the 64-bit `double`. For now the iOS build converts guest 80-bit values to and from `double`, so `long double` arithmetic and conversions lose precision beyond 53 bits. Exact 80-bit arithmetic in software (for example Berkeley SoftFloat's `extF80`) replaces it if a game needs it.

## Game files

Game files never go into the repository, a workflow or an artifact. They stay on the device or the Mac that converts them.
