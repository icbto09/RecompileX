# The static recompiler (rx)

`rx` turns x86-64 machine code into C++ that any C++ compiler can build for ARM64. It runs on the build machine before the game is installed; nothing is translated on the phone, so the iPhone needs no JIT. The code is in `core/recompiler`.

## How it works

```
x86-64 image ──► decode (Zydis) ──► one C++ function per guest function ──► clang for arm64 ──► part of the iOS app
```

1. **Find the functions.** For now `rx` reads them from the ELF symbol table. Relinked PS5 games will add the `.eh_frame` function table and the call targets found while decoding.
2. **Decode** every instruction with [Zydis](https://github.com/zyantific/zydis) (`3rdparty/zydis`, v4.1.1).
3. **Emit C++.** Each guest function becomes `static void F_<address>(rx::GuestContext* ctx)`. Each instruction becomes a few lines of C++ that do exactly what the instruction does.
4. **Compile** the C++ with clang `-O2`. The optimizer does most of the work that makes the result fast.

### The guest context

`include/rx/GuestContext.hpp` holds the guest CPU's state per thread: the 16 general registers, `rip`, `rflags`, the `fs` and `gs` bases (thread-local storage), MXCSR, the x87 state and the 16 vector registers (32 bytes each, for AVX). The recompiled code and, later, the system libraries share this one definition, so a library can read a thread's registers or set its `fs` base without knowing how the code was produced.

### Registers live in local variables

A recompiled function copies the registers it touches from the context into local variables (`r0` for `rax` … `r15`, `v0` … `v15` for the vector registers) and writes back only the ones it changed, when it returns or calls out. Inside the function clang keeps them in ARM64 registers. The x86 flags are local `bool`s in `rx::Flags`; the helpers in `include/rx/Arithmetic.hpp` (`Add`, `Sub`, `Shl` …) set all of them, and clang deletes every flag computation nothing reads. Code without calls runs at native speed this way.

### Calls and returns

A guest `call` pushes the real return address on the guest stack, as the CPU would, then calls the target's C++ function; the guest `ret` adds 8 to `rsp` and returns from it. The guest stack therefore looks exactly as it would on the console, which matters for code that walks it.

Around a call, `rx` relies on the System V calling convention: it writes back every register the caller changed, and afterwards reloads only the registers a callee may change (`rax`, `rcx`, `rdx`, `rsi`, `rdi`, `r8`–`r11`, `rsp`, `xmm0`, `xmm1`). Code that breaks the convention needs a full reload; there is no switch for that yet.

A jump to another function's start becomes a tail call. A jump or call to an address that is not known when converting goes through `rx_lookup`, a sorted table of every translated function. Inside a function with an indirect jump (a `switch` compiled to a jump table) every instruction gets a label and the jump becomes a C++ `switch` on the target.

### Memory

Guest addresses are host addresses: the game's data is mapped at its load address in the app, and recompiled code reads and writes it directly (`rx::Load<T>`, `rx::Store<T>`, through `memcpy` because x86 allows unaligned access). Addresses relative to `rip` become `rx_module_base + <offset>`. Pointers can therefore pass between the game and the native libraries unchanged, as they do on PC.

### What is translated so far

Integer moves (`mov`, `movzx`, `movsx`, `movsxd`, `lea`, `xchg`, `bswap`, `cbw` … `cqo`), arithmetic and logic with their flags (`add`, `adc`, `sub`, `sbb`, `cmp`, `and`, `or`, `xor`, `test`, `not`, `neg`, `inc`, `dec`), shifts and rotates, all multiplies and divides (a divide by zero raises the guest's divide error instead of returning ARM's 0), `push`, `pop`, `leave`, `call`, `ret`, `jmp`, every `jcc`, `setcc` and `cmovcc`, `bt`, `bsf`, `bsr`, `tzcnt`, `lzcnt`, `popcnt`, and the SSE moves and bitwise operations (`movaps` … `movdqu`, `movd`, `movq`, `pxor`, `pand`, `por`, `pandn` and their float forms). Anything else becomes a call to `rx::Unimplemented`, which stops with the instruction's text, and `rx --report` counts them by mnemonic.

## Testing

`tests/Functions.c` holds C functions covering the translated instructions: arithmetic in every width, loops, signed and unsigned division, 128-bit products and sums, shifts, a `switch` compiled to a jump table, recursion, calls, comparisons, bit scans, arrays, structs, strings and a linked list. The test builds them as an x86-64 shared library, recompiles that library with `rx`, then runs each function both natively and recompiled with the same 400 inputs (random values and edge cases such as 0, -1 and the smallest signed values) and compares the results, the memory each one changed, `rsp` and the callee-saved registers. It needs an x86-64 Linux machine, where the native run is possible:

```
cmake -S core/recompiler -B build-rx -G Ninja
cmake --build build-rx
ctest --test-dir build-rx
```

All 18 functions match in all 7,200 runs with the test library built at each of `-O0`, `-O1`, `-O2`, `-O3` and `-Os`. Measured on x86-64, a loop with no calls runs at about native speed (1.0–1.1× native time), and a recursive function takes about 5× native time, because of the register writes and reloads at every call.

## Next

1. **Floating point and SIMD**: scalar and packed SSE arithmetic, conversions, compares (`ucomiss`, `cmpps`), shuffles, then AVX and AVX2 (with their 256-bit registers), which PS5 games use heavily.
2. **Atomics**: `lock`-prefixed instructions, `xadd`, `cmpxchg`, `cmpxchg16b`, with the barriers x86's memory ordering needs on ARM.
3. **Calls into the system libraries**: a bridge per library export that reads its arguments from the guest context (System V x86-64) and calls the native ARM64 function (AAPCS64), and the reverse for callbacks.
4. **Faster calls**: pass the argument and return registers in host registers instead of through the context.
5. **Relinked PS5 executables as input**: the relinker's output in place of a test ELF, functions from `.eh_frame`, and a report of what Dreaming Sarah needs.
