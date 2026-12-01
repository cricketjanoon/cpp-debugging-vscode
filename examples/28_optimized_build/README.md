# 28 - Debugging an optimised build

**Goal:** be able to debug `-O2` code, and understand why some bugs appear
*only* in release builds.

---

## The experiment

Build and debug **both** versions of the same source:

```bash
cmake --build build --target 28_optimized_build        # -O0
cmake --build build --target 28_optimized_build_opt    # -O2
```

Launch configurations:
- **C++: Debug current example** -> the `-O0` binary
- **C++: Debug OPTIMIZED build (example 28)** -> the `-O2` binary

Do each exercise in both and compare.

---

## Exercise A - inlining destroys the call stack

Breakpoint inside `square()`.

**At `-O0`:**
```
square(int)       main.cpp:72
add(int, int)     ...
combine(int, int) main.cpp:74
main()            main.cpp:160
```

**At `-O2`:** the breakpoint may not bind at all, or you stop directly in
`main` with `square` and `add` nowhere to be seen. They were inlined; there is
no call, no frame, no return address.

GDB can often reconstruct them from the debug info:

```
-exec bt
#0  square (x=3) at main.cpp:72
#1  combine (a=3, b=4) at main.cpp:74       <-- note:
#2  main () at main.cpp:160
```

Look for the word `(inlined)` or `inlined frame`. These are **virtual
frames** - they exist in the debug info, not on the stack.

```
-exec info frame            # says "inlined into frame #N"
-exec set print inline-frames on    # default on; off shows the raw truth
-exec info line square
```

**The practical answer:** `-fno-inline` for a debug-friendly optimised build,
or `-Og`, which inlines much less aggressively.

---

## Exercise B - `<optimized out>`

Breakpoint on the `return mean + max;` line in `pipeline()`.

**At `-O0`:**
```
sum    = 2080
count  = 64
max    = 64
mean   = 32
```

**At `-O2`:**
```
sum    = <optimized out>
count  = <optimized out>
max    = 64
mean   = <optimized out>
```

### What `<optimized out>` actually means

It is **not** an error and **not** a missing-debug-info problem. It means the
variable has no storage at this point in the program:

- it lives in a register that has since been reused for something else
- it was constant-folded (the compiler computed it at compile time)
- it was never materialised at all (`count` is just the loop trip count)
- the location is valid at *other* addresses but not this one

### What to do about it

```
# 1. Is it available slightly earlier or later?
-exec info locals
-exec step
-exec info locals

# 2. Where does the debug info say it lives?
-exec info address sum
Symbol "sum" is a variable in register $ebx.
-exec p $ebx

# 3. Read the registers directly
-exec info registers
-exec p $rax
-exec p/d $ebx

# 4. Look at the machine code to see where the value went
-exec disassemble /s pipeline
```

`info address <var>` is the key command. GCC's debug info records a *location
list* - the variable may be in `$ebx` over one instruction range and on the
stack over another. GDB tells you which.

---

## Exercise C - loops that vanish

Breakpoint on `total += i;` in `sum_to`.

**At `-O0`:** you stop 1000 times.

**At `-O2`:** you may not stop at all. GCC recognises `sum 1..n` and emits
`n*(n+1)/2` - a handful of instructions with no loop.

See it:

```
-exec disassemble /s sum_to
```

```asm
sum_to(int):
    test    edi, edi
    jle     .L4
    lea     eax, [rdi-1]
    ...
    imul    rax, rdx            ; the closed form, no loop at all
    ret
```

This is why "the breakpoint never fires" in a release build is usually
correct behaviour, not a broken debugger.

---

## Exercise D - why UB only shows up at -O2

This is the important part of this example.

### The deleted null check

```cpp
int ub_null_check(int* p) {
    int value = *p;          // dereference
    if (p == nullptr)        // check AFTER
        return -1;
    return value;
}
```

The compiler's reasoning:

1. `*p` executed, therefore `p` was dereferenceable.
2. Dereferencing `nullptr` is undefined behaviour.
3. In a program without UB, `p` is therefore not null.
4. So `p == nullptr` is always false.
5. **Delete the branch.**

At `-O0` the check runs and returns `-1`. At `-O2` it is gone and you get a
segfault at the dereference. Same source, different behaviour. **The compiler
is correct; the code is wrong.**

Verify:

```bash
g++ -O0 -S -o - examples/28_optimized_build/main.cpp | grep -A20 ub_null_check
g++ -O2 -S -o - examples/28_optimized_build/main.cpp | grep -A20 ub_null_check
```

**The rule it teaches:** check the pointer *before* dereferencing it. Checking
afterwards is not defensive programming; it is an instruction to the compiler
that the pointer is valid.

### The deleted overflow check

```cpp
return (x + 1 > x) ? 1 : 0;      // at -O2: return 1;
```

Signed overflow is UB, so `x + 1 > x` is "always true". Same as example 14.

### Strict aliasing

```cpp
float* f = reinterpret_cast<float*>(&local_uint32);
return *f;                                    // UB
```

`-O2` enables `-fstrict-aliasing`: the compiler assumes a `float*` and a
`uint32_t*` never point at the same memory, and may reorder or eliminate
loads and stores accordingly. The result can be a stale value, or nothing at
all.

**The correct way, and it is free:**

```cpp
float out;
std::memcpy(&out, &bits, sizeof out);   // compiles to a single mov at -O2
```

(C++20 has `std::bit_cast`, which is the same thing with nicer syntax.)

`-fno-strict-aliasing` disables the assumption, and is what the Linux kernel
and many older codebases build with. It is a workaround, not a fix.

### The checklist for "it only breaks in release"

Suspect undefined behaviour, in this order:

1. Run the `-O0` build under **UBSan** (`-fsanitize=undefined`) - example 14
2. Run it under **ASan** - examples 10, 11
3. Run it under **Valgrind** `--track-origins=yes` for uninitialised reads -
   example 13
4. Build `-O2 -Wall -Wextra` and read **every** warning - the optimiser's
   analysis enables warnings that `-O0` cannot produce
5. Try `-fno-strict-aliasing` and `-fwrapv`. **If either "fixes" it, you have
   confirmed UB** - do not ship the flag as the fix, find the code.
6. If it is multithreaded: **TSan** - example 23

> **"It works at `-O0`" is a symptom, not a defence.**

---

## `-Og`: the flag you should be using

```bash
g++ -Og -g    # optimise, but not at the expense of debugging
```

`-Og` enables the optimisations that do not interfere with debugging:
no aggressive inlining, variables keep their storage, the statement order
survives.

In practice:

| Build | Speed | Debuggability |
|---|---|---|
| `-O0 -g` | 1x | perfect |
| `-Og -g` | ~4-6x | very good |
| `-O2 -g` | ~6-8x | poor |

**Use `-Og` for your day-to-day development builds.** `-O0` is sometimes so
slow that test suites become unbearable, and `-O2` is unnecessary pain.

Try it:

```bash
g++ -Og -g -o /tmp/og examples/28_optimized_build/main.cpp
gdb /tmp/og
```

---

## Always ship with `-g`

```bash
g++ -O2 -g       # same speed as -O2, with debug info
```

**Debug information does not slow your program down.** It is not loaded at
runtime; it only makes the file bigger. There is no performance reason to omit
it, ever.

Strip it into a separate file for distribution (example 27):

```bash
objcopy --only-keep-debug myprog myprog.debug
objcopy --strip-debug myprog
objcopy --add-gnu-debuglink=myprog.debug myprog
```

Now you ship a small binary and keep full post-mortem capability.

Other flags worth knowing:

```bash
-g3                        # includes macro definitions - you can `p MY_MACRO`
-gsplit-dwarf              # debug info in separate .dwo files; faster links
-fno-omit-frame-pointer    # ~1% cost; makes profilers and unwinders work
-fasynchronous-unwind-tables  # correct stacks even mid-prologue (default on x86-64)
```

**`-fno-omit-frame-pointer` is worth it.** Fedora and Ubuntu now enable it
distribution-wide precisely because the profiling and debugging benefit
outweighs the ~1% cost.

---

## Reading disassembly: the last resort that always works

When the source view lies, the machine code does not.

### In VS Code

Right-click in the editor -> **Open Disassembly View**. You get the assembly
interleaved with source, and you can step **instruction by instruction** (the
step buttons switch to instruction granularity).

### In GDB

```
-exec disassemble                 # the current function
-exec disassemble /s              # interleaved with source  <- use this one
-exec disassemble /r              # with raw bytes
-exec disassemble sum_to
-exec x/20i $pc                   # next 20 instructions
-exec info registers
-exec p $rip
-exec stepi                       # one instruction
-exec nexti                       # one instruction, over calls
-exec set disassembly-flavor intel   # if AT&T syntax bothers you
```

### The minimum x86-64 you need

| Register | Conventional use |
|---|---|
| `rdi, rsi, rdx, rcx, r8, r9` | integer/pointer arguments 1-6 |
| `rax` | return value |
| `rsp` | stack pointer |
| `rbp` | frame pointer (if not omitted) |
| `rip` | instruction pointer - the line you are on |
| `xmm0-7` | floating-point arguments and return |

So at the entry to a function, `p $rdi` shows the first argument even when the
debug info says `<optimized out>`. That single trick has saved many
afternoons.

---

## Checklist

- [ ] Development builds use `-Og -g`, not `-O0`
- [ ] Release builds use `-O2 -g` (never drop `-g`)
- [ ] `-fno-omit-frame-pointer` is on
- [ ] Debug symbols are stripped to a separate file and archived
- [ ] "Only breaks in release" triggers the UB checklist, not a flag workaround
- [ ] You know `info address <var>` and `disassemble /s`
