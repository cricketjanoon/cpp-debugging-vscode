# 11 - Use-after-free, double-free, and ownership confusion

**Goal:** understand why these bugs crash in the wrong place, learn to read an
AddressSanitizer report fluently, and see that the real fix is ownership, not
vigilance.

---

## Running it

Two of the four cases **kill the process**, so they are selected by an
argument and only one can run per execution:

```bash
./build/bin/11_use_after_free             # cases 1 and 3 only - survivable
./build/bin/11_use_after_free shallow     # + the double free   (SIGABRT)
./build/bin/11_use_after_free registry    # + the dangling container (SIGSEGV)
```

In `launch.json`, set `"args": ["shallow"]` or `"args": ["registry"]`.

Start with the default run:

```
--- CASE 1: use after free ---
  live: 0x6bdeb0 fd=42 peer=10.0.0.7
  freed, pointer still = 0x6bdeb0
  read back after free: bytes_sent=99999      <-- it "worked"
```

**The use-after-free in case 1 produced no error at all.** It wrote through a
freed pointer, read the value back, and printed it. Nothing complained.

Now the fatal one:

```bash
./build/bin/11_use_after_free shallow
```

```
    ~Buffer freeing 0x2366f40
  writing through original after copy died...
  (original is about to be destroyed -> double free)
    ~Buffer freeing 0x2366f40          <-- the SAME address, twice
free(): double free detected in tcache 2
Aborted (core dumped)
```

The crash is inside `free()`, in the C library, with a stack that mentions
none of your buggy lines. If this were all you had, you would start debugging
the wrong thing.

> **Note:** the program calls `setvbuf(stdout, nullptr, _IONBF, 0)` at
> startup. Without it, `std::cout` is block-buffered when writing to a pipe
> and the last few lines are **lost in the crash**, making the failure look
> like it happened earlier than it did. That trap is example 29, and this is
> a real example of guarding against it.

---

## Exercise A - watch freed memory stay readable

1. Breakpoints on both marked lines in `case_use_after_free`.
2. `F5` to the first. Expand `*c`: `fd = 42, peer = "10.0.0.7"`.
   Note the address.
3. `F5` to the second (after `delete c`).
4. In VARIABLES, `c` holds **exactly the same address**. Expand `*c`.

Depending on your allocator you will see either the original values or
partially overwritten ones (glibc's tcache writes a next-pointer and a key
into the first 16 bytes of a freed block, so the first fields often go
strange while later ones survive).

```
-exec p *c
-exec x/32xb c
```

**The takeaway:** "I printed it and it looked fine" is not evidence that a
pointer is valid.

---

## Exercise B - read an ASan report properly

```bash
cmake --build build --target 11_use_after_free_san
./build/bin/11_use_after_free_san
```

```
==4242==ERROR: AddressSanitizer: heap-use-after-free on address 0x603000000040
WRITE of size 8 at 0x603000000040 thread T0
    #0 0x401b2c in case_use_after_free() main.cpp:98        <-- (1)
    #1 0x401f88 in main main.cpp:201

0x603000000040 is located 24 bytes inside of 48-byte region [0x...28,0x...58)
freed by thread T0 here:                                     <-- (2)
    #0 0x7f...  in operator delete(void*)
    #1 0x401ab0 in case_use_after_free() main.cpp:90

previously allocated by thread T0 here:                      <-- (3)
    #0 0x7f...  in operator new(unsigned long)
    #1 0x401a12 in case_use_after_free() main.cpp:80
```

Three stacks, and you read them in this order:

1. **(3) allocated here** - where the object was born.
2. **(2) freed here** - who killed it. *This is usually the bug.*
3. **(1) accessed here** - who tripped over the corpse.

Plus `24 bytes inside of 48-byte region`: the offset tells you *which field*.
Run `ptype /o Connection` to map offset 24 to a member name.

Most beginners read only stack (1) and try to fix the accessor. The defect is
almost always in the relationship between (2) and (3): *the lifetime was
shorter than the use*.

---

## Exercise C - the shallow copy (the actual root cause)

`Buffer` allocates in its constructor and frees in its destructor, but
declares **no copy constructor**. The compiler writes one that copies the
members - including the raw pointer.

1. Breakpoint on `Buffer copy = original;`.
2. `F10` over it.
3. WATCH:
   ```
   original.data()
   copy.data()
   original.data() == copy.data()
   ```
   The comparison is `true`. **Two owners, one block.**
4. `F5`. `copy` goes out of scope, its destructor frees the block, and
   `original` is now holding a dangling pointer. At the end of the function
   `original`'s destructor frees it again.

ASan on this case:

```
ERROR: AddressSanitizer: attempting double-free on 0x602000000010
freed by thread T0 here:   ~Buffer() main.cpp:60
previously allocated ...
```

### The Rule of Three / Five / Zero

If your class manages a resource, you must handle copying. Your options:

**Rule of Zero (do this):** don't manage raw resources at all.

```cpp
class Buffer {
    std::vector<unsigned char> data_;   // owns, copies, moves, frees. Done.
};
```

**Rule of Five (if you really must):** declare all five, or `= delete` the
ones that make no sense.

```cpp
Buffer(const Buffer&)            = delete;
Buffer& operator=(const Buffer&) = delete;
Buffer(Buffer&&) noexcept;
Buffer& operator=(Buffer&&) noexcept;
~Buffer();
```

Deleting the copy operations turns a runtime double-free into a **compile
error**. That is the best outcome available.

---

## Exercise D - the dangling pointer in a container (case 4)

Run with `registry`:

```bash
./build/bin/11_use_after_free registry
```

```
--- CASE 4: dangling pointer left in a container ---
  report after close:
    fd=10 peer=a.example
    fd=3301 peer=
Segmentation fault (core dumped)
```

Look at that second line: `fd=3301` is garbage, and printing `peer` - a
`std::string` whose internal pointer now points into freed memory - segfaults.

This is the realistic version of the bug. `remove_and_close` deletes the
object but leaves the pointer in the vector. Later, `report()` walks it, and
`close_all()` would delete it again.

Debug it:

1. Breakpoint on `r.report();` (with `"args": ["registry"]`).
2. ```
   -exec p r
   ```
   You see three pointers. One of them is dead; nothing in the data
   distinguishes it. **That is the problem with raw owning pointers in
   containers: validity is invisible.**

The fix is one line:

```cpp
std::vector<std::unique_ptr<Connection>> entries_;
void remove_and_close(std::size_t i) { entries_.erase(entries_.begin() + i); }
```

Now "remove from the container" and "free the object" are the same operation,
and cannot be done separately.

---

## Exercise E - mismatched free

```cpp
int* arr = new int[10];
delete arr;             // should be delete[]
```

ASan:
```
ERROR: AddressSanitizer: alloc-dealloc-mismatch (operator new [] vs operator delete)
```

The pairs are strict:

| Allocated with | Must be freed with |
|---|---|
| `new T` | `delete p` |
| `new T[n]` | `delete[] p` |
| `malloc`/`calloc`/`realloc` | `free` |
| `std::make_unique` | nothing - it is automatic |

Mixing them is undefined behaviour even when it appears to work, because
`new[]` may store the element count in a header *before* the returned address.

---

## Valgrind, if you have no sanitizers

```bash
valgrind --leak-check=full --track-origins=yes ./build/bin/11_use_after_free
```

```
Invalid write of size 8
   at 0x...: case_use_after_free() (main.cpp:98)
 Address 0x4a1b058 is 24 bytes inside a block of size 48 free'd
   at 0x...: operator delete(void*)
   by 0x...: case_use_after_free() (main.cpp:90)
 Block was alloc'd at
   by 0x...: case_use_after_free() (main.cpp:80)
```

Same three stacks, same reading order. Slower (10-50x) but needs no rebuild.

---

## How to never write this bug again

1. **Rule of Zero.** Let `vector`, `string`, `unique_ptr` own things.
2. **One owner.** If you cannot say in one sentence who owns an object and
   when it dies, the design is not finished.
3. **`delete p; p = nullptr;`** if you are stuck with raw pointers - it
   converts silent corruption into an immediate, reproducible crash.
4. **Containers of `unique_ptr`**, never containers of raw owning pointers.
5. **ASan in CI.** This bug class is found by tooling or by customers.
