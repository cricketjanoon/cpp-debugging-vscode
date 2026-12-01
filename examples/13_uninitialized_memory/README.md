# 13 - Uninitialised memory: the bug that changes when you look at it

**Goal:** recognise the symptom ("it works sometimes"), find the origin with
Valgrind, and learn the initialisation rules well enough that you stop writing
these.

---

## The symptom

Run it three times:

```bash
for i in 1 2 3; do ./build/bin/13_uninitialized_memory | grep sum_scores; done
```

```
  sum_scores = 195938916   (expected 100)
  sum_scores = 100          (expected 100)      <- sometimes "correct"!
  sum_scores = -1217380     (expected 100)
```

**A test that passes sometimes is worse than one that always fails.** This is
the defining signature of uninitialised memory. If you ever see
"it works on my machine" / "it only fails in CI" / "adding a log line fixed
it", suspect this first.

---

## Tool 1 - Valgrind with `--track-origins=yes`

This is the right tool, and it needs no rebuild.

```bash
valgrind --track-origins=yes ./build/bin/13_uninitialized_memory
```

In VS Code: *Terminal -> Run Task -> `valgrind: memcheck current example`*
(the task already passes `--track-origins=yes`).

```
==4242== Conditional jump or move depends on uninitialised value(s)
==4242==    at 0x...: sum_scores(std::vector<int> const&) (main.cpp:118)
==4242==    by 0x...: main (main.cpp:205)
==4242==  Uninitialised value was created by a stack allocation
==4242==    at 0x...: sum_scores(std::vector<int> const&) (main.cpp:116)
```

Two parts, and the second is the gold:

- **where it was used** (line 118)
- **"Uninitialised value was created by a stack allocation at line 116"** -
  the declaration itself.

Without `--track-origins=yes` you only get the first half and have to hunt.
Always pass it. (It roughly halves Valgrind's speed; worth it every time.)

### What Valgrind actually tracks

Memcheck keeps one "defined/undefined" bit per bit of your memory. Copying
undefined bytes around is fine and silent; it only complains when an undefined
value **affects behaviour** - a branch, a system call argument, or an address.

That is why you may see the error reported at a `printf` or an `if` far from
the declaration, and why `--track-origins` matters so much.

---

## Exercise A - see the stack leftovers directly

1. Breakpoint on the `std::printf("  bad : retries=...` line in `main`.
2. `F5`. Expand `bad` in VARIABLES.

```
bad.max_retries  3           <- set
bad.timeout_ms   5000        <- set
bad.verbose      205         <- garbage (and note: a bool holding 205!)
bad.dry_run      13          <- garbage
bad.label        "\r\360\255\v..."   <- garbage
```

Now look where the garbage came from:

```
-exec x/16xw &bad
```

You will often spot `0x0badf00d` - the exact pattern `dirty_the_stack()` wrote
moments earlier. **The previous function's locals are your new locals'
initial contents.** That is the whole mechanism, demonstrated.

> A `bool` containing `205` is itself undefined behaviour: a `bool` must be 0
> or 1. `if (bad.verbose)` and `if (bad.verbose == true)` can give *different
> answers* on the same value. This is not a hypothetical.

---

## Exercise B - heap memory is not zeroed either

1. Breakpoint on the `std::printf("  new int[64]   -> ...` line in `case_heap`.
2. DEBUG CONSOLE:
   ```
   -exec p/x *a@16
   -exec p/x *b@16
   ```

```
$1 = {0xbadf00d, 0xbadf00d, 0xbadf00d, ...}    <- new int[64]   (recycled block)
$2 = {0x0, 0x0, 0x0, ...}                       <- new int[64]()
```

The allocator handed back the block you just freed, contents intact.

---

## The initialisation table - learn this

| Declaration | Initial value |
|---|---|
| `int x;` (local) | **indeterminate** |
| `int x{};` / `int x = 0;` | 0 |
| `static int x;` / global `int g;` | 0 |
| `int a[10];` | **indeterminate** |
| `int a[10] = {};` | all 0 |
| `int a[10] = {1};` | `a[0]=1`, **rest 0** |
| `new int;` / `new int[10];` | **indeterminate** |
| `new int();` / `new int[10]();` | 0 |
| `malloc(n)` | **indeterminate** |
| `calloc(n, s)` | 0 |
| `S s;` (struct with no ctor) | **indeterminate** |
| `S s{};` | zero-initialised |
| `std::vector<int> v(10);` | all 0 |
| `std::string s;` | always valid, empty |

**The practical rule:** write `{}` after everything. `Options o{};`,
`int count{};`, `char buf[64]{};`. It costs two characters and removes an
entire bug class.

---

## Compiler warnings catch the easy half - for free

```bash
g++ -O2 -Wall -Wextra -c main.cpp
```

```
warning: 'category' may be used uninitialized in this function [-Wmaybe-uninitialized]
warning: 'total' is used uninitialized in this function [-Wuninitialized]
```

Note `-O2`: these warnings depend on the optimiser's dataflow analysis, so a
Debug build often misses them. **Build with `-O2 -Wall -Wextra` in CI even if
you ship `-O0`**, purely for the warnings.

Then make them fatal:

```
-Werror=uninitialized -Werror=maybe-uninitialized
```

---

## Case 3 and the optimiser - why this is worse than "random"

```cpp
int classify(int value, bool& ok) {
    int category;
    if (value < 0) category = -1;
    else if (value < 100) category = 0;
    else if (value < 1000) category = 1;
    // no else!
    return category;
}
```

At `-O0` you get junk. At `-O2`, because reading an indeterminate value is
*undefined behaviour*, the compiler may assume the final branch is
unreachable and generate code that does something you did not write at all -
including returning a register that happens to hold something else entirely.

**Undefined behaviour is not "unspecified result". It is "the compiler may
assume this never happens and optimise accordingly."** That is why UB bugs
change character between Debug and Release, and why "it works at -O0" is not
a defence.

---

## Defensive technique: poison instead of hoping

```cpp
template <typename T> void poison(T& obj) {
#ifndef NDEBUG
    std::memset(&obj, 0xCD, sizeof obj);
#endif
}
```

Why `0xCD` and friends:

| Pattern | Convention |
|---|---|
| `0xCD` | freshly allocated, never written (MSVC debug heap) |
| `0xDD` | freed memory |
| `0xFD` | guard bytes around an allocation |
| `0xCC` | uninitialised stack |
| `0xDEADBEEF`, `0xBADF00D` | human-readable "this is wrong" |

A good poison pattern is: obviously not valid data, an invalid address if
dereferenced (`0xCDCDCDCDCDCDCDCD` faults), and recognisable in a hex dump.
Poisoning converts *random* behaviour into *deterministic wrong* behaviour -
which is enormously easier to debug.

---

## Why attaching a debugger can "fix" the bug

This confuses everyone the first time. The debugger changes:

- the environment block size, which shifts the whole stack
- whether ASLR is on (GDB disables it)
- the order and timing of allocations

All of which changes *what garbage you inherit*. If a bug vanishes under the
debugger, that is not a dead end - it is **strong evidence of uninitialised
memory or a data race**. Switch tools: Valgrind for the former, ThreadSanitizer
(example 23) for the latter.

---

## Prevention

1. **`{}` on every declaration.** `int n{}; Options o{}; char buf[64]{};`
2. **Declare at the point of initialisation**, never at the top of the
   function. `const auto x = compute();` cannot be uninitialised.
3. **Every `if/else if` chain that assigns needs a final `else`** - or use a
   function with a `switch` and a `default` that throws.
4. **Give structs default member initialisers:**
   ```cpp
   struct Options {
       int  max_retries = 3;
       int  timeout_ms  = 5000;
       bool verbose     = false;
   };
   ```
   Now `Options o;` is safe no matter who writes it.
5. **`-Wall -Wextra -Werror` at `-O2` in CI.**
6. **Valgrind in CI** for at least the core test suite.
