# 14 - Integer overflow, signed/unsigned, and UBSan

**Goal:** learn the integer rules that actually bite, and meet
UndefinedBehaviorSanitizer - the cheapest high-value tool in C++.

---

## The seven rules

1. **Signed overflow is undefined behaviour.** Not "wraps". *Undefined.*
   The compiler may assume it never happens.
2. **Unsigned overflow is defined** - wraps modulo 2^N. Well-defined and
   almost always still a bug.
3. **Integer promotion:** anything narrower than `int` becomes `int` before
   arithmetic. `sizeof(uint8_t + uint8_t)` is `4`.
4. **Mixed signed/unsigned comparison converts the signed side to unsigned.**
   `-1 < 1u` is **false**.
5. **Shifting by >= the type's width is UB.** On x86 the CPU masks the count,
   so you get a wrong answer rather than a crash.
6. **`INT_MIN / -1` traps** (SIGFPE) - the result does not fit.
7. **Integer division by zero traps** (SIGFPE). Floating-point division by
   zero does not (example 15).

---

## Run it

```bash
./build/bin/14_integer_overflow
```

Read each case against the rule above it.

---

## Tool: UndefinedBehaviorSanitizer

```bash
cmake --build build --target 14_integer_overflow_san
./build/bin/14_integer_overflow_san
```

The CMake setup uses `-fsanitize=undefined -fno-sanitize-recover=all`, so the
first violation **aborts**. Reports look like:

```
main.cpp:166:31: runtime error: left shift of 1 by 32 places cannot be
                 represented in type 'unsigned int'
main.cpp:88:14: runtime error: signed integer overflow:
                 2147483647 + 2 cannot be represented in type 'int'
main.cpp:201:20: runtime error: division by zero
```

File, line, operation, **and the actual operand values**. Nothing else gives
you that for 20% runtime cost.

### Debug it live

Launch config **"C++: Debug current example (sanitized build)"**. It sets
`UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1`, so VS Code stops you at
the faulting line with every variable visible.

### Useful UBSan subsets

```bash
# only integer overflow, nothing else
g++ -fsanitize=signed-integer-overflow,shift,integer-divide-by-zero

# unsigned wraparound is DEFINED, so it is opt-in and off by default.
# Turn it on when you believe your code should never wrap:
g++ -fsanitize=unsigned-integer-overflow      # (Clang; GCC support varies)

# the full menu
g++ -fsanitize=undefined
```

Production use: many projects ship with `-fsanitize=undefined
-fsanitize-trap=undefined`, which turns every violation into an immediate
`SIGILL` with almost no size cost and no runtime library. Crashing beats
silently computing nonsense in anything that handles untrusted input.

---

## Exercise A - the allocation overflow (case 1)

1. Breakpoint on the `std::printf("  count=%zu esize=%zu..."` line.
2. WATCH:
   ```
   count
   esize
   count * esize
   SIZE_MAX / esize
   count > SIZE_MAX / esize
   ```

`count * esize` is **0**. `malloc(0)` returns a valid, tiny pointer. The
caller then writes 2^61 elements through it.

This is a real, recurring CVE pattern (`calloc` exists precisely because of
it - `calloc(n, size)` checks the multiplication for you).

**The correct check, memorise it:**

```cpp
if (element_size != 0 && count > SIZE_MAX / element_size) { /* refuse */ }
```

Divide, do not multiply. Or use `__builtin_mul_overflow(a, b, &result)`.

---

## Exercise B - signed/unsigned comparison (case 2)

In WATCH, at the breakpoint in case 2:

```
neg                  ->  -1
v.size()             ->  3
neg < v.size()       ->  false        <-- !!
neg < (int)v.size()  ->  true
(size_t)neg          ->  18446744073709551615
```

`neg < v.size()` compares `int` with `size_t`. The `int` is converted to
`size_t`, turning `-1` into a colossal number.

GCC warns, and the warning is on in this build:

```
warning: comparison of integer expressions of different signedness [-Wsign-compare]
```

**Treat `-Wsign-compare` as an error.** Every suppression is a future bug.

### The practical conventions

- Use `std::size_t` for sizes and indices into containers.
- Use `int`/`int64_t` for things that can legitimately be negative.
- Never mix them in one comparison without an explicit cast - and when you
  write that cast, pause and check it is the right direction.
- Prefer range-based `for` so the question does not arise.
- `std::ssize(v)` (C++20) returns a *signed* size, for exactly this reason.

---

## Exercise C - the check the compiler deletes (case 3)

```cpp
bool add_would_overflow_broken(int a, int b) {
    return (a + b) < a;     // relies on signed overflow
}
```

The reasoning the compiler is entitled to make:

1. Signed overflow is UB.
2. Therefore `a + b` never overflows (in any program I must support).
3. Therefore `(a + b) < a` is equivalent to `b < 0`.
4. ...so I will compile it as `b < 0`, or remove it entirely.

Prove it to yourself:

```bash
g++ -O0 -o /tmp/ovf0 examples/14_integer_overflow/main.cpp && /tmp/ovf0 | grep check
g++ -O2 -o /tmp/ovf2 examples/14_integer_overflow/main.cpp && /tmp/ovf2 | grep check
```

And look at the generated code:

```bash
g++ -O2 -S -o - examples/14_integer_overflow/main.cpp | grep -A12 add_would_overflow_broken
```

**The correct way:**

```cpp
int result;
if (__builtin_add_overflow(a, b, &result)) { /* overflowed */ }
// also: __builtin_sub_overflow, __builtin_mul_overflow
// C++20: <numeric> std::in_range, and in C++26 std::add_sat etc.
```

These compile to a single instruction plus a jump on the overflow flag. They
are faster *and* correct.

If you need wrapping behaviour deliberately, **use unsigned types** - wrapping
is defined there - or compile with `-fwrapv`, which makes signed overflow
defined as two's-complement wrap for your whole program.

---

## Exercise D - promotion (case 4)

```
a + b             -> 300     (computed in int!)
(uint8_t)(a + b)  -> 44      (truncated)
sizeof(a)         -> 1
sizeof(a + b)     -> 4
```

This matters when you write checksums, hashes, or protocol code with narrow
types. The arithmetic silently happens at `int` width and only truncates on
assignment.

And the `char` trap:

```cpp
char c = -1;
(unsigned)c            // 4294967295 - sign-extended first!
(unsigned)(unsigned char)c   // 255 - what you meant
```

Whether plain `char` is signed is **implementation-defined** (signed on x86
Linux, unsigned on ARM Linux). This is a classic source of "works on x86,
breaks on the Raspberry Pi". Use `std::uint8_t` for bytes, always.

---

## Exercise E - shifts (case 5)

```
1u << 31      ->  0x80000000    fine
1u << 32      ->  0x00000001    UB; x86 masked the count to 5 bits
1ULL << 32    ->  0x100000000   correct
```

**Rule:** the type of the *left* operand determines the result width. `1` is
an `int`. To build a 64-bit mask you need `1ULL << n` or
`std::uint64_t{1} << n`.

---

## Debugging integer bugs without a sanitizer

When you suspect an overflow but cannot rebuild:

1. **Put the suspicious expression in WATCH in several forms:**
   ```
   count * esize
   (unsigned __int128)count * esize     // the true product, no wrap
   count > SIZE_MAX / esize
   ```
   The 128-bit version shows you what the answer *should* have been.

2. **Conditional breakpoint on the overflow condition:**
   ```
   -exec break main.cpp:88 if a > 0 && b > 0 && a + b < 0
   ```

3. **Watchpoint on a counter that should never decrease** (example 09):
   ```
   -exec watch total
   ```
   and inspect every change.

4. **Print in hex.** `p/x value`. Overflowed values have distinctive bit
   patterns: `0x80000000` (just wrapped negative), `0xFFFFFFFF` (`-1` or
   "wrapped below zero"), `0x7FFFFFFF` (saturated at INT_MAX).

---

## Checklist for review

- [ ] Every `a * b` used as an allocation size has an overflow check
- [ ] No `-Wsign-compare` warnings are suppressed
- [ ] Shifts use a left operand of the right width (`1ULL`, not `1`)
- [ ] No reliance on signed wraparound; `__builtin_*_overflow` instead
- [ ] `std::uint8_t` for bytes, never plain `char`
- [ ] Tests run under `-fsanitize=undefined` in CI
