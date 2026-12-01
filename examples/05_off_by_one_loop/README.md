# 05 - Off-by-one errors and loop invariants

**Goal:** stop fixing `+1`/`-1` bugs by trial and error. Learn to express the
loop's invariant as a watch expression and let the debugger point at the exact
iteration where it breaks.

---

## Why this matters more in C++ than elsewhere

In Python, `v[len(v)]` raises `IndexError`. In C++, `v[v.size()]` is
**undefined behaviour**: usually it reads whatever byte happens to be there,
returns a plausible-looking number, and your program carries on with a wrong
answer. There is no exception, no message, nothing. The bug surfaces three
modules later as "the report totals are slightly off".

That is why the techniques below matter.

---

## The method

1. **Say the invariant out loud before reading the code.**
   For `for (i = 0; ...; ++i)` over a container it is almost always:
   *"at the top of the body, `i` is a valid index"* -> `i < v.size()`.
2. **Put it in WATCH as a boolean.**
3. **Step.** The first iteration where it reads `false` is the bug.

Booleans in the WATCH panel are far easier to scan than numbers, because you
are looking for one word, not comparing two values in your head.

---

## Exercise A - bug 1, the `<=`

1. Breakpoint on `sum += v[i];` inside `sum_all`.
2. Add to WATCH:
   ```
   i
   v.size()
   i < v.size()
   v[i]
   sum
   ```
3. `F5` through the iterations.

For `i = 0..4` the invariant is `true` and `v[i]` is sensible.
For `i = 5` it reads **false** - and the body still runs. `v[5]` shows some
arbitrary number (often `0`, sometimes garbage), and `sum` picks it up.

> **Tip:** set the breakpoint's condition to `i >= v.size()` and you jump
> straight to the bad iteration without stepping at all.

---

## Exercise B - bug 2, unsigned underflow

1. Breakpoint on `if (v.size() - 1 >= 0)` in `last_element_or_zero`.
2. Add to WATCH:
   ```
   v.size()
   v.size() - 1
   (long)v.size() - 1
   v.empty()
   ```
3. `F5` until you reach the call with the empty vector (or give the breakpoint
   the condition `v.empty()`).

You will see:

```
v.size()           0
v.size() - 1       18446744073709551615
(long)v.size()-1   -1
v.empty()          true
```

`std::size_t` is unsigned 64-bit. `0 - 1` wraps around. The comparison
`>= 0` is **always true** for an unsigned value, so the guard does nothing and
the next line indexes `v[18446744073709551615]`.

GCC would warn about this if you asked (`-Wall -Wextra` are already on here;
try `-Wsign-compare`, it is included). Compiler warnings are debugging too -
the cheapest kind.

---

## Exercise C - bug 3, half-open ranges

`count_in_range(data, 1, 3)` is documented as `[1, 3)` = indices 1 and 2.
It returns 3 because the loop uses `<=`.

Watch `i`, `end`, `i < end`. The last iteration runs with `i == end`.

**The convention to internalise:** everything in the C++ standard library uses
half-open ranges `[first, last)`. `v.begin()`/`v.end()`, `std::sort`,
`std::copy` - all of them. `last` is one-past-the-end and must never be
dereferenced. Match that convention in your own code and most of this bug
class disappears.

---

## Exercise D - bug 4, the NUL terminator, and the canary trick

`char name[8]` holds 8 characters **only if** none of them is the terminator.
A C string of 8 visible characters needs 9 bytes.

1. Breakpoint on the `copy_name(g.name, sizeof g.name, "abcdefgh");` line.
2. Add `g` to WATCH and expand it. `canary` reads `"SAFE!!!"`.
3. Press `F10` once (step over the call).
4. `canary` is now `""` - its first byte was overwritten by the `'\0'`.

**The canary pattern** - putting a known value next to a buffer and watching
whether it survives - is how people found overruns for thirty years before
AddressSanitizer existed. It is still useful when you cannot rebuild with
sanitizers (embedded targets, production builds, third-party binaries).

The modern tool does this automatically: see example 10.

---

## Fixes

```cpp
// bug 1
for (std::size_t i = 0; i < v.size(); ++i)      // or: for (int x : v)

// bug 2
if (!v.empty()) return v.back();

// bug 3
for (std::size_t i = begin; i < end; ++i)

// bug 4
if (n < dest_capacity) { ... }                  // room for n chars + NUL
```

---

## Prevention, ranked by how much it actually helps

1. **Range-based `for`** - `for (const auto& x : v)`. No index, no bug.
2. **`.at()` instead of `[]` in debug builds** - throws `std::out_of_range`
   with a message instead of silently reading garbage.
3. **`-D_GLIBCXX_DEBUG`** - turns on libstdc++'s checked iterators and
   bounds-checked `operator[]`. You will see it in example 17.
4. **AddressSanitizer** - example 10.
5. **Watch-the-invariant** - what you just practised, for when the above are
   not available.
