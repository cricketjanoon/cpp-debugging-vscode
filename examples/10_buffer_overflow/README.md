# 10 - Buffer overflow, and meeting AddressSanitizer

**Goal:** understand why overflow bugs crash in the wrong place, and learn the
tool that puts the report back at the real line.

---

## First: watch it be confusing

```bash
./build/bin/10_buffer_overflow
```

Typical output (yours will differ - that is part of the point):

```
=== CASE 1: stack buffer overflow ===
  key='Host' value='example.com' canary=0xABCD (intact)
  key='X-Very-Long-Header-Nvalue' value='value' canary=0x4E2D7265 *** CLOBBERED ***

=== CASE 2: heap buffer overflow (off by one) ===
  a='hello'
  b='a somewhat longer string'

=== CASE 3: reading past the end ===
  sum_window(data,4,4) = 100   (correct: 100)
  sum_window(data,4,8) = 13549060   (reads 4 ints of junk)

=== CASE 4: global array overflow ===
  sentinel before = 0x5a5a5a5a
  sentinel after  = 0x40  *** CLOBBERED ***
```

Read that carefully:

- The canary became `0x4E2D7265`. Break it into bytes: `4E 2D 72 65` =
  ASCII `N`, `-`, `r`, `e`. **A string wrote over an integer.** The corrupted
  *value itself* tells you what kind of overflow it was. Learn this reflex: an
  integer field holding bytes in the `0x20`-`0x7e` range was hit by text.
- `key` prints as `X-Very-Long-Header-Nvalue` - the 23-byte key spilled past
  its 16 bytes, through the canary, and into `value`.
- Case 3 produced a plausible-looking wrong number with **no crash and no
  warning**.
- Case 2 wrote one byte past a heap allocation and the program carried on
  normally. On some runs, with some allocator states, that same byte makes a
  later `delete[]` abort with `free(): invalid next size (fast)` - a crash
  whose stack points at `delete`, not at the overflow.

That last point is the whole problem: **the symptom is far away from the
cause, in space and in time, and it is not even reliable.**

> **A note on stack layout.** You may notice this example puts the buffer and
> its canary inside a `struct`. That is deliberate: the compiler may place
> *stack variables* in any order, and GCC's `-fstack-protector-strong` (on by
> default on RHEL) specifically moves arrays **above** scalars so overflows hit
> its own canary instead of your data. Struct member order, by contrast, is
> guaranteed by the language. The same applies to the two globals in case 4.
> This is worth knowing in itself: *you cannot predict where a stack overrun
> lands*, which is another reason to use a tool instead of reasoning about it.

---

## Exercise A - catch case 1 with the debugger

1. Breakpoint on `std::memcpy(f.key, input, key_len);` in `parse_header_line`.
2. WATCH:
   ```
   key_len
   sizeof f.key
   key_len < sizeof f.key
   f.canary,x
   input
   f
   ```
3. `F5` once - `Host:example.com`: `key_len` = 4, invariant **true**,
   canary intact.
4. `F5` again - the long header: `key_len` = 23, `sizeof f.key` = 16,
   invariant **false**.
5. `F10` over the `memcpy`. Look at `f.canary` again - it has changed.

You just watched a 23-byte write into a 16-byte buffer destroy the variable
next to it, with your own eyes.

### What else is next to that buffer

```
-exec p &f.key
-exec p &f.canary
-exec p &f.value
-exec ptype /o HeaderFrame
-exec x/56xb &f
-exec info frame
```

`ptype /o` prints the struct with byte offsets, so you can see exactly that
`canary` sits at offset 16 - immediately after a 16-byte array.

`info frame` prints, among other things, "saved rip at 0x7ffd...". That is the
**return address**. A large enough overflow reaches it, and when the function
returns the CPU jumps to whatever you wrote. This is the mechanism behind
decades of security exploits, and you can see the address here.

(Modern GCC inserts a stack protector - `-fstack-protector-strong` is on by
default on RHEL - which is why you may get
`*** stack smashing detected ***` instead of a wild jump. That is a canary,
exactly like the one in this code, inserted automatically.)

---

## Exercise B - AddressSanitizer

Build and run the sanitized copy:

```bash
cmake --build build --target 10_buffer_overflow_san
./build/bin/10_buffer_overflow_san
```

> Missing? Install the runtimes and re-configure:
> `sudo dnf install -y libasan libubsan libtsan liblsan && cmake -S . -B build`

The report:

```
==4242==ERROR: AddressSanitizer: stack-buffer-overflow on address 0x7ffd...
WRITE of size 23 at 0x7ffd... thread T0
    #0 memcpy
    #1 parse_header_line(char const*) main.cpp:78
    #2 main main.cpp:140

Address 0x7ffd... is located in stack of thread T0 at offset 48 in frame
    #0 parse_header_line(char const*) main.cpp:62

  This frame has 1 object(s):
    [32, 88) 'f' (line 64)          <== Memory access at offset 48 overflows
```

Everything you need, named: the **variable**, its extent, the **access size**
(23), the **line**, and the **call stack**.

Compare the effort: five minutes of careful stepping vs. one run.

### Debug it live

Use the launch configuration **"C++: Debug current example (sanitized build)"**.
It sets `ASAN_OPTIONS=abort_on_error=1`, so instead of printing and exiting,
the process traps and VS Code stops you right there with the full stack and
all variables alive.

---

## Exercise C - the heap off-by-one

Case 2 allocates `new char[len]` and then writes `copy[len]`. One byte.

Plain build: it probably "works", then `delete[]` aborts with
`free(): invalid next size`.

ASan build:

```
ERROR: AddressSanitizer: heap-buffer-overflow on address 0x60200000eff5
WRITE of size 1 at 0x60200000eff5 thread T0
    #0 duplicate_string_bad(char const*) main.cpp:97
0x60200000eff5 is located 0 bytes to the right of 5-byte region [0x...f0,0x...f5)
allocated by thread T0 here:
    #0 operator new[]
    #1 duplicate_string_bad(char const*) main.cpp:94
```

"**0 bytes to the right of a 5-byte region**" is ASan's way of saying *off by
exactly one*. Learn to read that phrase; you will see it a lot.

**Fix:** `new char[len + 1]`. Better: use `std::string` and stop counting
bytes by hand.

---

## Exercise D - the out-of-bounds read (case 3)

`sum_window(data, 4, 8)` reads 4 ints past the array. No crash, no warning,
just a wrong answer that changes between runs.

ASan reports it as `stack-buffer-overflow` with `READ of size 4`.

**This is why "it did not crash" proves nothing.** A clean run under a normal
build tells you nothing about memory safety.

---

## Exercise E - global overflow (case 4)

`g_block.table[8]` written with 9 elements clobbers `g_block.sentinel`:

```
sentinel before = 0x5a5a5a5a
sentinel after  = 0x40        *** CLOBBERED ***
```

`0x40` is 64, which is `8 * 8` - the ninth element, `i * i` with `i == 8`.
The corrupted value names the culprit exactly.

> By default ASan does **not** detect overflows between members of the same
> struct (it would break too much legitimate code). Separate globals are
> detected and reported as `global-buffer-overflow` with both names. This is a
> real limitation worth knowing: *intra-object* overflows need
> `-fsanitize-address-use-after-scope` plus care, or a watchpoint
> (example 09).

---

## No sanitizer? Use Valgrind

Valgrind needs **no rebuild**:

```bash
valgrind --leak-check=full --track-origins=yes ./build/bin/10_buffer_overflow
```

It catches heap overflows (`Invalid write of size 1`) well. It does **not**
catch stack or global overflows - that is ASan's advantage. Valgrind's
advantage is that it works on any binary, including ones from a vendor.

In VS Code: *Terminal -> Run Task -> `valgrind: memcheck current example`*.

---

## The practical rules

1. **`std::string`, `std::vector`, `std::array`.** Almost every overflow in
   this file is impossible with them.
2. If you must use raw buffers, pass the size with the pointer, always, and
   check it at the top of the function.
3. `strcpy`, `strcat`, `sprintf`, `gets` have no bounds. Use `snprintf` with
   `sizeof dest`, and prefer `std::string`.
4. Remember the `+1` for the NUL terminator.
5. **Run your test suite under ASan in CI.** Roughly 2x slower, and it finds
   this entire category before your users do.
