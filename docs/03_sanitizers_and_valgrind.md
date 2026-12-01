# Sanitizers and Valgrind: which tool finds which bug

A debugger shows you state at a moment you choose. These tools **find the
moment for you**. For whole categories of C++ bug they are not an alternative
to the debugger - they are the only practical approach.

---

## The decision table

| Symptom | Tool | Flag / command |
|---|---|---|
| Segfault at a plausible address | **ASan** | `-fsanitize=address` |
| Crash inside `malloc`/`free`/`delete` | **ASan** | heap corruption from elsewhere |
| Buffer overrun (stack, heap, global) | **ASan** | |
| Use-after-free, double free | **ASan** | |
| Memory grows without bound | **LSan** / massif | `-fsanitize=address` (includes LSan) |
| "Works sometimes", changes when you add a print | **Valgrind memcheck** | `--track-origins=yes` |
| Wrong arithmetic, suspicious huge/negative numbers | **UBSan** | `-fsanitize=undefined` |
| Only breaks at `-O2` | **UBSan** first, then ASan | |
| Different answer each run, multithreaded | **TSan** | `-fsanitize=thread` |
| Hang with 0% CPU | **gdb** `thread apply all bt`, then **TSan** | |
| Iterator/container misuse | **`-D_GLIBCXX_DEBUG`** | |
| Cannot rebuild the binary at all | **Valgrind** | works on any binary |

---

## AddressSanitizer (ASan)

```bash
g++ -fsanitize=address -fno-omit-frame-pointer -g -O1 prog.cpp -o prog
./prog
```

**Finds:** heap/stack/global buffer overflow (read and write), use-after-free,
use-after-return, use-after-scope, double free, invalid free,
`new`/`delete[]` mismatch, memory leaks (LeakSanitizer is included).

**Does not find:** data races, integer overflow, uninitialised reads, logic
errors.

**Cost:** ~2x slower, ~3x memory. Cheap enough to run your entire test suite
under it, which is exactly what you should do.

### Reading a report

```
==4242==ERROR: AddressSanitizer: heap-use-after-free on address 0x603000000040
WRITE of size 8 at 0x603000000040 thread T0
    #0 ... in case_use_after_free() main.cpp:98          <-- (1) the access
0x603000000040 is located 24 bytes inside of 48-byte region [...]
freed by thread T0 here:
    #1 ... in case_use_after_free() main.cpp:90          <-- (2) the free
previously allocated by thread T0 here:
    #1 ... in case_use_after_free() main.cpp:80          <-- (3) the allocation
```

Read them in the order **(3) allocated -> (2) freed -> (1) accessed**. The bug
is almost always in the relationship between (3) and (2): *the lifetime was
shorter than the use*. Beginners read only (1) and try to fix the accessor.

Phrases worth recognising:

| Phrase | Meaning |
|---|---|
| `0 bytes to the right of a N-byte region` | off by exactly one |
| `is located in stack of thread T0 at offset N in frame` | stack overflow; the frame listing names the variable |
| `is located 0 bytes to the right of global variable 'x'` | global array overrun |
| `new-delete-type-mismatch` | deleted through a base pointer with a non-virtual destructor |
| `alloc-dealloc-mismatch` | `new[]`/`delete` or `malloc`/`delete` |
| `attempting double-free` | usually a shallow copy sharing a pointer |
| `SEGV on unknown address 0x000000000000` | plain null dereference; ASan confirms it is not corruption |

### Useful options

```bash
# stop at the first error so the debugger catches it with the stack alive
ASAN_OPTIONS=abort_on_error=1 ./prog

# catch dangling pointers to returned stack frames (off by default)
ASAN_OPTIONS=detect_stack_use_after_return=1 ./prog

# more frames in the allocation/free stacks
ASAN_OPTIONS=malloc_context_size=30 ./prog

# leak checking off / on
ASAN_OPTIONS=detect_leaks=0 ./prog

# everything at once, which is what this tutorial's launch config uses
ASAN_OPTIONS=abort_on_error=1:detect_stack_use_after_return=1:detect_leaks=1 ./prog
```

### Debugging an ASan error in VS Code

Use the **"C++: Debug current example (sanitized build)"** configuration. It
sets `abort_on_error=1`, so the process traps and VS Code stops you at the
faulting line with every variable intact - the sanitizer finds the moment, the
debugger lets you look around in it.

---

## UndefinedBehaviorSanitizer (UBSan)

```bash
g++ -fsanitize=undefined -fno-sanitize-recover=all -g prog.cpp -o prog
```

**Finds:** signed integer overflow, shifts out of range, integer division by
zero, null pointer dereference and misaligned access, array bounds (with
constant sizes), invalid enum and bool values, bad casts
(`-fsanitize=vptr`), reaching the end of a value-returning function,
`__builtin_unreachable` being reached.

**Cost:** ~20%. There is no excuse not to run your tests with it.

```
main.cpp:88:14: runtime error: signed integer overflow:
                2147483647 + 2 cannot be represented in type 'int'
main.cpp:166:31: runtime error: left shift of 1 by 32 places cannot be
                represented in type 'unsigned int'
```

File, line, operation and the **actual operand values**.

```bash
# individual checks
-fsanitize=signed-integer-overflow,shift,integer-divide-by-zero,bounds,null

# abort instead of printing and continuing (so the debugger catches it)
-fno-sanitize-recover=all

# production mode: trap with SIGILL, no runtime library, almost no size cost
-fsanitize=undefined -fsanitize-trap=undefined
```

That last form is worth knowing: many projects ship with it in anything that
parses untrusted input. Crashing beats silently computing nonsense.

---

## ThreadSanitizer (TSan)

```bash
g++ -fsanitize=thread -g prog.cpp -o prog
```

**Finds:** data races, lock-order inversions (potential deadlocks), destroying
a locked mutex, destroying a condition variable with waiters, misuse of
`pthread` APIs.

**Does not find:** race *conditions* that are not data races (check-then-act
across two lock acquisitions is a logic bug with no memory-model violation),
deadlocks that have not yet had their lock order observed.

**Cost:** 5-15x slower, 5-10x memory. **Cannot be combined with ASan.**

### Why it beats any amount of stepping

TSan tracks the **happens-before** relation, not timing. It reports a race
even when the bad interleaving did not occur on this run. That is why it finds
races in CI that would otherwise surface once a month under production load.

A breakpoint, by contrast, serialises your threads and makes the race stop
happening.

```
WARNING: ThreadSanitizer: data race (pid=4242)
  Write of size 8 at 0x55a8... by thread T2:
    #0 race_increment(int) main.cpp:72
  Previous write of size 8 at 0x55a8... by thread T1:
    #0 race_increment(int) main.cpp:72
  Location is global 'g_racy_counter' of size 8
  Thread T2 created by main thread at: ...
```

```bash
TSAN_OPTIONS="halt_on_error=1:history_size=7:second_deadlock_stack=1" ./prog
```

- `history_size=7` (max) keeps more access history, so the "previous access"
  stack is more likely to be complete
- `second_deadlock_stack=1` gives both sides of a lock-order inversion

---

## LeakSanitizer

Included in ASan, or standalone:

```bash
g++ -fsanitize=leak -g prog.cpp -o prog
```

Runs at exit and reports allocations with no remaining pointer to them, with
the **allocation stack**.

```bash
LSAN_OPTIONS=suppressions=lsan.supp ./prog
```

```
# lsan.supp
leak:libsomevendor.so
leak:SomeNoisyFunction
```

**It will not report a leak that is still reachable** - an unbounded cache, a
growing global container. That shape of leak is found by watching RSS over
time, or with massif. See example 12.

---

## Valgrind

```bash
valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes \
         --num-callers=30 ./prog
```

**The advantage: no rebuild required.** It works on any binary, including
vendor-supplied ones and production builds you cannot recompile.

**The disadvantage: 10-50x slower** than native, and it does not catch stack
or global overflows (ASan does).

### Tools

| Tool | Finds |
|---|---|
| `memcheck` (default) | invalid reads/writes, uninitialised values, leaks, bad frees |
| `--tool=helgrind` | data races and lock-order violations |
| `--tool=drd` | data races, with different trade-offs from helgrind |
| `--tool=massif` | **heap profiling over time** - the right tool for "memory grows but nothing is lost" |
| `--tool=callgrind` | call counts and instruction costs, for profiling |

### Leak categories - what to act on

| Category | Meaning | Action |
|---|---|---|
| **definitely lost** | no pointer to it exists | **fix** |
| **indirectly lost** | reachable only from a lost block | fix the parent |
| **possibly lost** | an interior pointer exists | investigate |
| **still reachable** | a pointer exists at exit | usually fine *at exit*; a real problem if it grows while running |

### `--track-origins=yes`

For uninitialised values, this is the whole point:

```
Conditional jump or move depends on uninitialised value(s)
   at 0x...: sum_scores(...) (main.cpp:118)
 Uninitialised value was created by a stack allocation
   at 0x...: sum_scores(...) (main.cpp:116)        <-- the declaration
```

Without it you only get the first half. It roughly halves Valgrind's speed and
is worth it every time.

### Massif, for memory that grows

```bash
valgrind --tool=massif ./prog
ms_print massif.out.* | head -60
```

Shows which call sites hold the most memory **over time**, not just what
leaked at exit. This is how you find an unbounded cache.

---

## libstdc++ debug modes

Not sanitizers, but in the same family: checks built into the standard library.

```bash
g++ -D_GLIBCXX_ASSERTIONS   # CHEAP, ABI-COMPATIBLE. Use in release builds.
g++ -D_GLIBCXX_DEBUG        # thorough, slow, ABI-BREAKING. Use in tests.
```

| | `_GLIBCXX_ASSERTIONS` | `_GLIBCXX_DEBUG` |
|---|---|---|
| Bounds-checked `operator[]` | yes | yes |
| Iterator validity | no | **yes** |
| Mixing iterators from different containers | no | **yes** |
| Comparator strict-weak-ordering checks | no | **yes** |
| Performance | negligible | 2-10x slower |
| ABI | **compatible** | **incompatible** - all code must agree |

`-D_GLIBCXX_ASSERTIONS` is enabled distribution-wide by Fedora and others.
**Turn it on in your release builds.** It is close to free and converts silent
undefined behaviour into a clear abort.

Example 17 shows `_GLIBCXX_DEBUG` catching an invalidated iterator with a
plain-English message.

---

## Compiler warnings - the cheapest tool of all

```bash
g++ -O2 -Wall -Wextra -Wpedantic -Werror \
    -Wshadow -Wconversion -Wsign-conversion \
    -Wnon-virtual-dtor -Wold-style-cast -Wcast-align \
    -Wunused -Woverloaded-virtual -Wnull-dereference \
    -Wdouble-promotion -Wformat=2 -Wimplicit-fallthrough
```

Two things people miss:

1. **Build with `-O2` for warnings even if you ship `-O0`.** Many warnings
   (`-Wmaybe-uninitialized`, `-Wnull-dereference`, `-Wstringop-overflow`)
   depend on the optimiser's dataflow analysis and simply do not fire at `-O0`.
2. **`-Werror` in CI.** A warning you do not fix is a warning you stop reading,
   and then you stop reading all of them.

---

## A CI configuration that catches almost everything

```yaml
jobs:
  - name: warnings
    run: cmake -DCMAKE_CXX_FLAGS="-O2 -Wall -Wextra -Werror" && make

  - name: asan+ubsan
    run: |
      cmake -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-sanitize-recover=all -g -O1"
      make && ASAN_OPTIONS=detect_stack_use_after_return=1 ctest

  - name: tsan
    run: |
      cmake -DCMAKE_CXX_FLAGS="-fsanitize=thread -g -O1"
      make && TSAN_OPTIONS=halt_on_error=1 ctest

  - name: valgrind
    run: ctest -T memcheck        # or: valgrind --error-exitcode=1 ./tests
```

ASan and UBSan can be combined in one build. TSan needs its own. Four jobs,
and the whole memory-safety and concurrency bug surface is covered
automatically on every commit.

That is the single highest-leverage thing you can do for a C++ codebase, and
it costs an afternoon to set up.
