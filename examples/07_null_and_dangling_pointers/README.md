# 07 - Null, wild and dangling pointers: reading a crash

**Goal:** turn "it crashed" into a precise statement about which pointer was
bad, how it got bad, and where. Plus: meet AddressSanitizer.

---

## First, let it crash

```bash
./build/bin/07_null_and_dangling_pointers
```

The shell reports `Segmentation fault (core dumped)` and you learn nothing.

Now press `F5` in VS Code instead.

Execution **stops at the faulting line**. A notification appears:

```
Exception has occurred.
Segmentation fault (signal SIGSEGV)
```

And everything is still there: CALL STACK, VARIABLES, the heap. This is the
difference between a crash report and a crash *investigation*.

---

## The four-question crash checklist

Whenever you land on a SIGSEGV, answer these in order. It takes about 30
seconds and solves most crashes outright.

**1. What is the faulting address?**

```
-exec p $_siginfo._sifields._sigfault.si_addr
```

or just look at the pointer in VARIABLES.

| Address | Almost certainly |
|---|---|
| `0x0` | plain null dereference |
| `0x8`, `0x10`, `0x1000` (small) | null pointer + member offset |
| `0x7ffd...` | a stack address - dangling local, or stack overflow |
| heap-looking | use-after-free, or an overrun |
| `0xbebebebe`, `0xdddddddd` | a debug fill pattern (freed/uninitialised) |
| huge/odd like `0x1122334455667788` | wild uninitialised pointer |

**2. Which pointer was it?** Look at the faulting line. Every `->`, `*` and
`[]` on it is a candidate. Check each in VARIABLES.

**3. Where did it come from?** Walk up the CALL STACK. Click each frame and
look for the assignment.

**4. Was it ever valid?** If the value is plausible (a real heap/stack
address), it probably *was* valid once - that means dangling, not null. Go to
example 11.

---

## Exercise A - case 1, the honest null

1. Breakpoint on `std::cout << "about to dereference s = "...`.
2. `F5`. VARIABLES shows `s : 0x0`.
3. Click up to `main` in CALL STACK - you can see `sessions` has ids 1, 2, 3
   and the lookup asked for 4242.
4. `F10` twice. You hit the SIGSEGV on `s->touch();`.

**The lesson:** `find_session` returns `nullptr` as a documented outcome and
the caller did not check. The debugger told you in two steps. Fix:

```cpp
Session* s = find_session(sessions, 4242);
if (!s) { /* handle it */ return; }
```

---

## Exercise B - case 2, the wild pointer

1. Breakpoint on `std::cout << "wild s = "...`.
2. `F5`. Look at `s`.

It is **not** `0x0`. It holds leftover bytes from the `decoy` array that
occupied the same stack slot moments earlier. Something like
`0x1122334455667788`.

This is why `Session* s;` with no initialiser is a defect even when it appears
to work: the value is whatever the previous function left behind, so the bug
changes behaviour when *unrelated* code changes.

GCC already warned you (`-Wall` is on):
`warning: 's' may be used uninitialized`. Treat that warning as an error.

**Fix:** `Session* s = nullptr;` - at minimum you convert a silent corruption
into a deterministic crash. Better: do not declare it until you can
initialise it.

---

## Exercise C - case 3, the dangling pointer (the real villain)

1. Breakpoints on all three marked lines in `case_dangling_heap`.
2. `F5` to the first: note `s`'s address, say `0x41eeb0`. Expand `*s`:
   `id = 7, user = "alice"`.
3. `F5` to the second (after `delete s`). **`s` holds the same address.**
   Expand it - you may *still* see `id = 7`. The memory was returned to the
   allocator, not to the OS, and nothing overwrote it yet.
4. `F5` to the third, after 64 new allocations. Now `s->id` reads something
   like `1003`. **Your pointer is aliasing a different, live object.**

Writing through `s` at this point corrupts an object owned by completely
unrelated code. That bug surfaces hours later, in a different module, and
every instinct you have will send you to debug the innocent party.

**This is why use-after-free is the bug class that eats weeks.** It needs a
tool, not cleverness.

---

## Exercise D - AddressSanitizer turns it into a one-liner

If the `_san` targets built (check the CMake output; if not, run
`sudo dnf install -y libasan libubsan libtsan liblsan` and re-configure):

```bash
./build/bin/07_null_and_dangling_pointers_san
```

ASan prints:

```
==12345==ERROR: AddressSanitizer: heap-use-after-free on address 0x60300000eff0
READ of size 4 at 0x60300000eff0 thread T0
    #0 case_dangling_heap() main.cpp:134
  0x60300000eff0 is located 0 bytes inside of 48-byte region
  freed by thread T0 here:
    #0 operator delete
    #1 case_dangling_heap() main.cpp:122
  previously allocated by thread T0 here:
    #0 operator new
    #1 case_dangling_heap() main.cpp:111
```

Three stacks: **where you used it, where it was freed, where it was
allocated.** That is the entire investigation, printed for you.

To stop *in the debugger* at that moment, use the launch config
**"C++: Debug current example (sanitized build)"** - it sets
`ASAN_OPTIONS=abort_on_error=1`, so the process traps and VS Code catches it
with the stack intact.

> **No sanitizer available?** Valgrind needs no rebuild:
> ```bash
> valgrind --leak-check=full ./build/bin/07_null_and_dangling_pointers
> ```
> It reports `Invalid read of size 4 ... Address 0x... is 0 bytes inside a
> block of size 48 free'd`, with both stacks. Slower (10-50x) but it works on
> any binary, including ones you cannot rebuild.

---

## Exercise E - reading a fault address

Uncomment the line in `case_null_offset` and rebuild. The crash is at address
`0x1000`, not `0x0`, because `important` sits 4096 bytes into `Big`.

In production crash reports you will see things like "SIGSEGV at 0x28". Do
not shrug at it. `0x28` = 40 decimal = a null pointer plus a member at offset
40. Run `ptype /o YourStruct` in GDB, find the member at offset 40, and you
have named the exact field - without reproducing anything.

---

## Habits that prevent all of this

1. `delete p; p = nullptr;` - turns a silent corruption into a loud crash.
2. Better: **do not call `new`/`delete` at all.** Use `std::unique_ptr`,
   `std::shared_ptr`, `std::vector`, `std::string`. See example 20.
3. Initialise every pointer at declaration.
4. Return `std::optional<T>` or a reference, not a raw pointer that might be
   null, when you can.
5. Run your test suite under ASan in CI. It costs ~2x runtime and finds bugs
   that code review never will.
