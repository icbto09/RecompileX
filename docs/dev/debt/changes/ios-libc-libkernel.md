# libc

## add Functional

- [Guest long double on Apple ARM64](../../../core/libs/prx/libc/include/GuestLongDouble.hpp) (libc) - on hosts whose `long double` is `double` (Apple ARM64), a guest 80-bit value is rounded to the nearest `double` when it is loaded and widened exactly when it is stored, so `long double` arithmetic, `strtold`, `_LLog` and the `*l` math functions have double precision there. A result that underflows to a subnormal `double` can round twice. The x87 and IEEE quad hosts keep their full precision.
- [Host va_list on non-System V hosts](../../../core/libs/prx/libc/include/HostVaList.hpp) (libc) - the variadic printf, scanf, syslog, err and warn exports reinterpret their own `va_list` as the guest's System V `VaList`, which is only valid on x86-64 and with Windows' System V lists. Elsewhere a native call to one of them that needs guest formatting stops with `NotImplemented`; guest calls reach the `VaList` counterparts through the recompiler's variadic bridges and are not affected. The host formatting path (`PrintHost`, `vsprintf`) still serves native calls that need no guest formatting.
- [setjmp and longjmp off x86-64](../../../core/libs/prx/libc/src/JumpBuffer.cpp) (libc) - `setjmp`, `longjmp`, `_setjmp` and `_longjmp` are x86-64 assembly that saves and restores the guest's registers. On other hosts they stop with `NotImplemented`: a non-local jump through recompiled code needs the recompiler to keep the frame that called `setjmp`.
- [lrint and llrint off x86-64](../../../core/libs/prx/libc/src/MathExact.cpp) (libc) - round with the rounding mode of the calling thread's guest MXCSR and return the integer indefinite value on NaN or overflow, as `cvtsd2si` does.

# libkernel

## add Functional

- [getcontext, setcontext and swapcontext off x86-64](../../../core/libs/prx/libkernel/System/src/UserContext.cpp) (libkernel) - stop with `NotImplemented` on hosts other than x86-64, as on WebAssembly: switching guest contexts under the recompiler needs a host stack per context.
- [sigsetjmp and siglongjmp off x86-64](../../../core/libs/prx/libkernel/System/src/SignalSets.cpp) (libkernel) - stop with `NotImplemented` on hosts other than x86-64, for the same reason as `setjmp`.
- [Exception context off x86-64](../../../core/libs/prx/libkernel/System/src/Exception.cpp) (libkernel) - a guest exception handler sees the calling thread's guest context as it was when the recompiled code last called out, not the registers at the faulting instruction, and the FXSAVE image carries the x87 control and status words, MXCSR, the x87 registers and the low halves of the vector registers only.
- [Misaligned address waits off x86-64](../../../core/libs/prx/libkernel/SyncOnAddress/src/SyncOnAddress.cpp) (libkernel) - a misaligned value is read with `memcpy`, which is not a single-copy atomic load as the x86 `mov` is.
- [Guest thread stacks off x86-64](../../../core/libs/prx/libkernel/Pthread/src/Thread.cpp) (libkernel) - a guest thread started by the library runs its translated code on the recompiler's per-thread guest stack of 1 MiB, not on a stack of the size the guest asked for.

# libSceFiber

## add Functional

- [Fiber switching off x86-64](../../../core/libs/prx/libSceFiber/Export.cpp) (libSceFiber) - the stack switch is x86-64 assembly; on other hosts starting or switching a fiber stops with `NotImplemented` until the recompiler switches host and guest stacks together.

# libSceAudioPropagation

## add Functional

- [sceAudioPropagationReportApi](../../../core/libs/prx/libSceAudioPropagation/Export.cpp) (libSceAudioPropagation) - on hosts other than x86-64 and Windows, guest calls reach `AudioPropagationReportApiV_nid_no_patch` with the guest's `VaList`, and a native call to the variadic export stops with `NotImplemented`.
