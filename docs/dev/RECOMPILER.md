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

A call or jump to a PLT stub (`jmp [rip + slot]`, with or without `endbr64`) becomes a dispatch through the GOT slot the stub reads, so imported functions are reached the way the loader bound them.

A jump to another function's start becomes a tail call. A jump or call to an address that is not known when converting goes through `rx_lookup`, a sorted table of every translated function. Inside a function with an indirect jump (a `switch` compiled to a jump table) every instruction gets a label and the jump becomes a C++ `switch` on the target.

### Memory

Guest addresses are host addresses: the game's data is mapped at its load address in the app, and recompiled code reads and writes it directly. Addresses relative to `rip` become `rx_module_base + <offset>`. Pointers can therefore pass between the game and the native libraries unchanged, as they do on PC.

### Calls into native libraries

The game's imports are bound to native functions: on iOS, AnyPS5's libraries compiled for ARM64. A guest call to such an address cannot simply jump there, because the game passes arguments by the x86-64 System V convention (`rdi`, `rsi`, `rdx`, `rcx`, `r8`, `r9`, `xmm0`–`xmm7`, then the stack) and the library expects ARM64's AAPCS64. `rx::Dispatch` first looks the target up among the translated functions, then in a table of host functions (`rx::RegisterHost`), and calls the bridge it finds there.

A bridge is generated at compile time from the library function's own declaration: `rx::RegisterBridge<&sceAudioOutOpen>()` instantiates `rx::Bridge<&sceAudioOutOpen>` (`include/rx/Bridge.hpp`), which deduces the parameter types and reads each argument from the guest context the way System V places it:

- integers, enums, pointers and `bool` from the next integer register, then 8-byte stack slots above the return address;
- `float` and `double` from the next `xmm` register, then the stack;
- `long double` (80-bit x87 on the PS5) from a 16-byte stack slot, converted to the host's `long double` (which is `double` on Apple ARM64, the agreed precision for now);
- trivially copyable structs and unions up to 16 bytes from one or two registers by the System V class of each eightbyte. If the registers run out the whole struct goes on the stack, as System V requires;
- larger trivially copyable structs from the stack, and a large struct result through the hidden pointer in `rdi`;
- classes that are not trivial for calls (a user-defined copy constructor or destructor) by invisible reference, as the Itanium C++ ABI passes them: a pointer in the next integer register. Such a result is constructed directly in the guest's result buffer, so a class that cannot be copied or moved can still be returned;
- references as pointers.

The class of each eightbyte of a small struct comes from `rx::GuestAggregate<T>` when the code specializes it, and otherwise from a table keyed by the type's `typeid` name that the generated bridges register (`rx::RegisterAggregateClasses`). A bridge looks its types up the first time it runs. A struct that is in neither stops the program with its name instead of reading the wrong registers.

It then calls the function as an ordinary C++ call, so the ARM64 compiler applies AAPCS64 itself, writes the result to `rax`/`rdx` or `xmm0`/`xmm1`, and pops the return address like a guest `ret`. Nothing in a bridge depends on the host architecture.

A parameter of function-pointer type is a callback: the library will call it later as a native function, for example a thread entry or a sort comparator. When the value is a guest function, the bridge replaces it with a thunk from `rx::CallbackPool<Signature>`, a pool of 64 functions per signature compiled ahead of time (iOS allows no generated code). The thunk places its arguments by System V on the guest stack and registers of the calling thread's guest context (`rx::CallGuest`), runs the translated function and returns its result. A guest that later calls the thunk's address reaches its own function directly. A host function pointer passed by the guest stays as it is, and a host function pointer returned to the guest is called through its bridge. Callbacks stored inside structs are not converted automatically; the library converts them with `rx::GuestCallable<T>`. A thread the library creates gets a guest context and a 1 MiB guest stack the first time it calls into the game.

Variadic functions take a System V `va_list` (`rx::GuestVaList`, 24 bytes, read with `rx::GuestVaReader`). `rx::RegisterVariadicBridge<&vfunction>(address of function)` binds a variadic export such as `printf` to its `va_list` counterpart: the bridge reads the fixed arguments, saves the six integer and eight vector argument registers and starts the list after the fixed ones, exactly as `va_start` in the guest would. A `va_list` the guest builds and passes itself (`vprintf`) arrives as a pointer to that same structure.

A variadic function with no `va_list` counterpart is forwarded with `rx::RegisterVariadicForward`: its fixed arguments and up to eight further integer arguments, which is exact for `open`, `fcntl`, `execl` or `curl_easy_setopt`. When the guest passed floating-point arguments (System V reports their count in `al`), the order of integer and floating-point arguments cannot be rebuilt without the format, so the bridge stops with the function's address.

### Bridges for AnyPS5's libraries

`tools/rx_bridges.py` writes the registrations for one library. It reads the library's headers (comments and string literals removed, `#if` conditions evaluated for iOS, unknown conditions kept), collects the `APS5_VABI` declarations inside `extern "C"` blocks with their namespaces, skips class bodies, and keeps the names the library's own sources define. A header that defines a type the exports take by value but the public headers only declare is included too. It then writes one source file that includes those headers and calls `rx::RegisterBridge` for each export from a static initializer, so a library registers its bridges when it loads.

A variadic export is paired with the export whose name has a `v` inserted and whose parameters are the fixed ones followed by a `VaList*`: `printf` with `vprintf`, `snprintf` with `vsnprintf`, `curl_mprintf` with `curl_mvprintf`. A short table covers the names that do not follow the pattern (`libc_printf` uses `vprintf`).

The System V class of each small struct passed by value comes from the compiler itself. The generator writes a probe that instantiates `rx_probe::Probe<T>`, a function taking and returning `T`, for every such type in the library's exports, compiles it for x86-64 to LLVM IR with the library's own include directories and definitions, and reads the classes from the IR signature: `{ double, double }` is SSE and SSE, `{ i64, float }` is INTEGER and SSE, `<2 x float>` is one SSE eightbyte. Each function also refers to its type's `typeinfo`, whose symbol gives the name the table is keyed by, so nothing has to be demangled. Clang applies the same rules it uses for real x86-64 code, so classes with private members, unions and mixed eightbytes come out right without anyone writing them down.

`cmake/RxBridges.cmake` runs the generator for every library when `ANYPS5_RX_BRIDGES` is on, which is the default for the iOS build only. It writes the probe's response file from the library target's include directories and definitions, compiles the probe with the build's compiler for `x86_64-apple-macos` against the macOS SDK (or `x86_64-unknown-linux-gnu` elsewhere), adds the generated `Bridges.cpp` to the library and links it with `rx_runtime`, built as a shared library so all libraries register into one table. The generated files live in the build directory under `rx_bridges/<library>/`, with a `report.json` that counts the bridges and lists the exports that are defined but declared in no header.

Across all 414 libraries this gives 38,686 typed bridges, 42 variadic exports paired with their `va_list` counterparts, 47 forwarded variadic exports and 97 struct types classified by the probe. Every generated file compiles against the library headers. About 1,500 exports are defined only in source files, mostly placeholders for functions not yet implemented; they get no bridge yet, and a call to one stops with its address.

### Memory ordering and atomics

x86 promises that other threads see a thread's loads and stores in program order (except that a later load may pass an earlier store). ARM does not, and code written for x86 relies on the difference: a spinlock is released with a plain `mov` store, and a flag written after some data is trusted to arrive after it. `rx` therefore emits:

- `rx::LoadShared` and `rx::StoreShared` for integer loads and stores to memory: an acquire load and a release store when the address is aligned, which ARM's `ldapr` and `stlr` provide with exactly x86's ordering, and a plain access with a fence when it is not;
- plain `rx::Load` and `rx::Store` for accesses relative to `rsp`, because a thread's stack is its own, and for vector and floating-point accesses. Those never synchronise threads by themselves, and the acquire and release accesses around them keep them in order;
- a real atomic operation for every `lock`-prefixed instruction, `xchg` with memory, `xadd`, `cmpxchg`, `cmpxchg8b` and `cmpxchg16b` (`include/rx/Atomic.hpp`), sequentially consistent like the CPU's, with the flags computed from the value the operation saw. `lock add`, `sub`, `and`, `or`, `xor`, `inc`, `dec`, `bts`, `btr` and `btc` become single fetch-and-operate instructions; `neg`, `not`, `adc` and `sbb` use a compare-and-swap loop;
- `mfence` as a full fence, `lfence` as an acquire fence and `sfence` as a release fence.

ARM's atomic instructions need aligned addresses. x86 allows a locked access that crosses a cache line (a "split lock"); `rx` performs those under one global lock instead, which is atomic against other split locks but not against an aligned atomic on overlapping memory. Games almost never do this, because split locks are very slow on x86 too.

Built with `-mcpu=apple-a12` or newer, the iOS target for iOS 18, clang turns all of this into single instructions: `ldapr`, `stlr`, `casal`, `ldaddal`, `ldsetal`, `swpal`, and `caspal` for `cmpxchg16b`. Without it the compiler falls back to exclusive-load and store loops. Defining `RX_RELAXED_MEMORY` makes shared loads and stores plain, which is faster but only safe for code that synchronises with locked instructions alone. It exists to measure the cost of ordering, not for shipping.

### What is translated so far

Integer moves (`mov`, `movzx`, `movsx`, `movsxd`, `lea`, `xchg`, `bswap`, `cbw` … `cqo`), arithmetic and logic with their flags (`add`, `adc`, `sub`, `sbb`, `cmp`, `and`, `or`, `xor`, `test`, `not`, `neg`, `inc`, `dec`), shifts and rotates, all multiplies and divides (a divide by zero raises the guest's divide error instead of returning ARM's 0), `shld`, `shrd`, `clc`, `stc`, `cmc`, the string instructions (`movs`, `stos`, `lods`, `cmps`, `scas` in every width, with `rep`, `repe` and `repne`; an overlapping forward copy is done element by element as on the CPU, any other copy with `memmove`), `push`, `pop`, `leave`, `call`, `ret`, `jmp`, every `jcc`, `setcc` and `cmovcc`, `bt`, `bts`, `btr`, `btc`, `bsf`, `bsr`, `tzcnt`, `lzcnt` and `popcnt`.

SSE through SSE4.2 in its legacy (non-VEX) encoding, with the helpers in `include/rx/Vector.hpp`:

- scalar and packed float and double arithmetic (`addss` … `divpd`, `sqrt*`, `min*`, `max*`, `hadd*`), compares (`cmp*` with all eight predicates, `ucomis*`, `comis*`), rounding (`round*`) and every conversion between integers, floats and doubles;
- the moves between lanes and memory (`movss`, `movsd`, `movhps` … `movlpd`, `movlhps`, `movhlps`, `movddup`, `movsldup`, `movshdup`, `lddqu`, the non-temporal stores);
- shuffles, unpacks, blends, `insertps`, `extractps`, `pinsr*`, `pextr*`, `pshufb`, `palignr`;
- integer SIMD: add and subtract (plain and saturating), compares, multiplies (`pmullw`, `pmulld`, `pmulhw`, `pmulhuw`, `pmuludq`, `pmaddwd`), `pmin*`, `pmax*`, `pavg*`, `pabs*`, `phadd*`, `psadbw`, shifts by immediate or register, byte shifts, packs with saturation, `pmovzx*`, `pmovsx*`, `pmovmskb`, `movmskps`, `movmskpd` and `ptest`.

Where x86 and ARM disagree, the helpers do what x86 does: `minps`/`maxps` return the second operand when either is NaN or both are zero, and a float-to-integer conversion that is NaN or out of range gives the x86 "integer indefinite" (the smallest signed value) instead of ARM's saturated result. The recompiled code is built with `-ffp-contract=off`, because a compiler that fuses a multiply and an add into one ARM `fmadd` rounds once instead of twice and gives a different result from the console.

AVX, AVX2, FMA, F16C, BMI1 and BMI2, the VEX-encoded extensions the PS5's Zen 2 CPU has:

- every SSE instruction above in its VEX form, with three operands and on 256-bit `ymm` registers. The two 128-bit halves are computed separately with the same helpers, because almost every 256-bit instruction works on each half on its own;
- the instructions that cross the halves: `vperm2f128`/`vperm2i128`, `vpermq`, `vpermpd`, `vpermd`, `vpermps`, `vinsertf128`/`vinserti128`, `vextractf128`/`vextracti128`, the broadcasts, the widening conversions (`vpmovzx*`, `vpmovsx*`, `vcvtps2pd`, `vcvtdq2pd`) and the narrowing ones (`vcvtpd2ps`, `vcvtpd2dq`, `vcvttpd2dq`);
- `vpermilps`, `vpermilpd`, `vpblendd`, the variable shifts (`vpsllv*`, `vpsrlv*`, `vpsravd`), masked loads and stores (`vmaskmov*`, `vpmaskmov*`, which touch only the selected lanes, as on the CPU), `vptest`, `vtestps`, `vtestpd`, `vzeroupper` and `vzeroall`;
- all FMA forms (`vfmadd`, `vfmsub`, `vfnmadd`, `vfnmsub`, `vfmaddsub`, `vfmsubadd`, with the `132`, `213` and `231` operand orders), computed with `std::fma`, which rounds once like the CPU and compiles to ARM's `fmadd`;
- F16C (`vcvtph2ps`, `vcvtps2ph` with all four rounding modes), done in software so the result is exact on any host;
- BMI1 and BMI2 (`andn`, `bextr`, `blsi`, `blsmsk`, `blsr`, `bzhi`, `mulx`, `pdep`, `pext`, `rorx`, `sarx`, `shlx`, `shrx`) with their flags.

The upper half of each `ymm` register lives in its own local (`h0` … `h15`) next to `v0` … `v15`. A function only gets these locals when it uses VEX instructions; plain SSE code leaves the upper halves alone, exactly as the CPU does. A VEX instruction that writes an `xmm` register clears the upper half, as on the CPU.

Not translated yet: the gathers (`vgather*`, `vpgather*`), whose memory operand indexes with a vector register, `vmpsadbw`, `phminposuw`, the SSE4.2 string instructions (`pcmpestri` and relatives) and `crc32`.

Anything else becomes a call to `rx::Unimplemented`, which stops with the instruction's text, and `rx --report` counts them by mnemonic.

Not modelled yet: the MXCSR rounding mode and its flush-to-zero and denormals-are-zero bits (everything runs round-to-nearest), floating-point exception flags, and the exact results of `rcpps`, `rcpss`, `rsqrtps` and `rsqrtss`. These four are approximations whose last bits differ between CPU models; `rx` returns the exact reciprocal for now. Code that refines them with a Newton step can end one bit away from the console's result.

## Testing

Three sets of C functions cover the translated instructions:

- `tests/Functions.c`: arithmetic in every width, loops, signed and unsigned division, 128-bit products and sums, shifts, a `switch` compiled to a jump table, recursion, calls, comparisons, bit scans, arrays, structs, strings and a linked list;
- `tests/Floats.c`: float and double arithmetic, every comparison including NaN, conversions both ways, `min` and `max` with NaN and signed zeros, square roots, polynomials and rounding;
- `tests/Vectors.c`: loops that the compiler vectorizes (`-O3 -ftree-vectorize -msse4.2`) over floats, doubles and 8-, 16- and 32-bit integers, with saturation, averages, conversions, widening sums and reversed copies;
- `tests/Bridges.c`, with the native side in `tests/BridgeHost.cpp`: the guest library calls functions of the test program through its PLT, with eight integer arguments, thirteen mixed integer and floating-point arguments, structs of every System V class by value and as results, a large struct through the hidden pointer, callbacks (an insertion sort calling a guest comparator, a callback with nine arguments, a callback that takes and returns structs), guest-to-host-to-guest-to-host nesting, host function pointers passed and returned, variadic calls with arguments in registers and on the stack, and a `va_list` built by the guest. Swapping two argument registers or dropping the return-address slot in the bridges makes the test fail;
- `tests/Atomics.c`: every atomic builtin in every width, compare-and-swap that succeeds and fails, `cmpxchg16b`, fences, and inline assembly for the locked forms compilers rarely emit (`lock inc`, `neg`, `not`, `adc`, `sbb`, `xadd`, `bts`, `cmpxchg8b`, a split lock). `rx_atomic_threads` runs on four threads at once, natively and then recompiled, incrementing shared counters with locked instructions, compare-and-swap loops and a 128-bit compare-and-swap, and updating plain data under a spinlock released with an ordinary store. The final memory must match. With the atomics replaced by plain read-modify-write, the test fails at the first counter;
- `tests/Avx.c`: the same kinds of loops vectorized for AVX2, plus functions written with intrinsics so that each cross-half permute, broadcast, insert, extract, variable shift, masked load and store, FMA form, F16C conversion and BMI instruction runs at least once.

The test builds each set as an x86-64 shared library, recompiles that library with `rx`, then runs each function both natively and recompiled with the same 400 inputs (random values and edge cases such as 0, -1 and the smallest signed values) and compares the results, the memory each one changed, `rsp` and the callee-saved registers. The harness takes the functions to run on its command line; a `:bytes`, `:floats` or `:pointers` suffix gives the function a buffer filled with random bytes or floats, `:threads` runs it on four threads sharing one zeroed buffer, and `--require=avx2,fma,f16c,bmi2` skips the test (exit code 77, which CTest reports as skipped) on a CPU without those features. It needs an x86-64 Linux machine, where the native run is possible:

```
cmake -S core/recompiler -B build-rx -G Ninja
cmake --build build-rx
ctest --test-dir build-rx
```

All 62 functions match in every run with the test libraries built at each of `-O0`, `-O1`, `-O2`, `-O3` and `-Os`, with `-msse2`, with `-msse4.2`, and with `-mavx2 -mfma -mf16c -mbmi2`. The last makes the compiler use the VEX forms for all the integer, float and SSE tests too, so each instruction is checked in both encodings. The generated C++ also compiles for ARM64 (`clang --target=aarch64`). (With only SSE2, `floor`, `ceil` and `nearbyint` become calls into libm, which needs the library bridges in step 3, so `rx_f_round` runs only with SSE4.1 or later.) Measured on x86-64, a loop with no calls runs at about native speed (1.0–1.1× native time), and a recursive function takes about 5× native time, because of the register writes and reloads at every call.

## Next

1. **Non-local control flow and guest threads**: `setjmp`/`longjmp`, user contexts, fibers and C++ exceptions through recompiled frames, guest TLS through `fsBase`, guest stacks of the size libkernel asks for, and bridges for the exports declared only in source files. libc and libkernel already work on the guest context ([IOS](IOS.md#where-the-port-stands)).
2. **x87**: translate the x87 instructions that `long double` code uses, as `double`.
3. **Faster calls**: pass the argument and return registers in host registers instead of through the context.
4. **Relinked PS5 executables as input**: the relinker's output in place of a test ELF, functions from `.eh_frame`, and a report of what Dreaming Sarah needs.
5. **The remaining vector gaps**, when a game needs them: gathers, MXCSR rounding modes and flush-to-zero, and the SSE4.2 string instructions.
