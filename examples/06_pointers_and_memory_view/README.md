# 06 - Pointers, addresses, and the Memory Inspector

**Goal:** stop treating pointers as magic. See that an address is a number,
that memory is a flat array of bytes, and that your types are just an
interpretation layered on top.

---

## Run it first

```bash
./build/bin/06_pointers_and_memory_view
```

You get a table of real addresses from your machine. Something like:

```
code (main)            0x401ba6            <- .text, low
.rodata (literal)      0x40a01e
.data  (g_init)        0x40e010
.bss   (g_zero)        0x40e3d8
heap   (new int)       0x41eeb0            <- heap, above the globals
heap   (new int[])     0x41eed0
stack  (local_int)     0x7ffd3c2a9b4c      <- stack, way up high
```

Three things to notice, and they are the whole mental model:

1. **Stack addresses start with `0x7ff...`; heap addresses are much lower.**
   That alone lets you glance at a pointer in the VARIABLES panel and know
   where it came from.
2. **Successive heap allocations are close together but not adjacent** - the
   allocator keeps bookkeeping between them.
3. **Run it twice.** The stack and heap addresses change every run. That is
   ASLR (Address Space Layout Randomisation), a security feature. GDB disables
   it by default inside a debug session so your runs are reproducible - which
   is why addresses look *more* stable under the debugger than outside it.

---

## Exercise A - the Memory Inspector

1. Breakpoint on the `std::cout << "\nstop here and inspect memory` line.
2. `F5`.
3. In VARIABLES, find `pkt`. Hover it. Click the small **binary/chip icon**
   ("Show in Memory Inspector" / "View Binary Data").

A hex view opens:

```
  00 07 40 01  BE BA FE CA   ..@.....
  5D 4C 3B 2A  6E 01 00 00   ]L;*n...
  50 4B 54 2D  54 41 47 00   PKT-TAG.
```

Read it against the struct:

| Bytes | Field | Value |
|---|---|---|
| `00` | `version` | 1? **No - `01`.** Look again at your own output |
| `07` | `type` | 7 |
| `40 01` | `length` | `0x0140` = 320, stored **little-endian** |
| `BE BA FE CA` | `sequence` | `0xCAFEBABE` byte-reversed |
| `5D 4C 3B 2A 6E 01 00 00` | `timestamp` | 8 bytes, little-endian |
| `50 4B 54 2D ...` | `tag` | the ASCII of `PKT-TAG` |

**Little-endian** means the least significant byte comes first. This is the
single most confusing thing about reading raw memory for the first time, and
seeing `CAFEBABE` show up as `BE BA FE CA` fixes it permanently.

---

## Exercise B - the `x` command

Everything above, from the DEBUG CONSOLE (works in every GDB, in every
environment, forever):

```
-exec x/24xb &pkt          # 24 bytes in hex
-exec x/6xw &pkt           # the same bytes as 6 32-bit words
-exec x/3xg &pkt           # as 3 64-bit giant words
-exec x/s pkt.tag          # as a C string
-exec x/8dw heap_array     # the int array, in decimal
-exec x/16xb local_buf     # the stack buffer
-exec x/s g_literal        # the string literal in .rodata
```

Now try to **write** to .rodata and watch it fail - this is how you learn that
memory has permissions:

```
-exec set var g_literal[0] = 'H'
```

GDB reports `Cannot access memory at address ...` or the program takes a
`SIGSEGV`. String literals live in a read-only page. This is why
`char* s = "hi"; s[0] = 'H';` crashes while `char s[] = "hi"; s[0] = 'H';`
does not - the first points into read-only memory, the second is a copy on
your stack.

Check the permissions yourself while stopped:

```
-exec info proc mappings
```

You get the real kernel view: every mapped region, its size, and its `r-xp` /
`rw-p` permission bits.

---

## Exercise C - pointer arithmetic is typed

In WATCH:

```
p0
p3
p3 - p0            ->  3        (3 ints)
(char*)p3 - (char*)p0  -> 12    (12 bytes)
c3 - c0            ->  3        (3 bytes)
*p3                ->  400
*(int*)c3          ->  garbage - unaligned reinterpretation
sizeof(*p0)        ->  4
```

`p + 1` moves by `sizeof(*p)`. That is why `char*` and `int*` arithmetic
differ, and why casting a pointer and then indexing it gives different results
without any runtime "conversion" happening at all.

---

## Exercise D - struct padding, measured

Your output says `sizeof(Packet) = 24` while the fields add up to 24 too -
but look at the offsets:

```
-exec p &pkt.version      # +0
-exec p &pkt.type         # +1
-exec p &pkt.length       # +2
-exec p &pkt.sequence     # +4
-exec p &pkt.timestamp    # +8
-exec p &pkt.tag          # +16
```

`sequence` is at +4, not +3: a 4-byte value must sit on a 4-byte boundary, so
the compiler inserted nothing here but would have if the order were different.
Prove it - reorder the struct in your head:

```
-exec ptype /o Packet      # GDB prints the full layout with offsets and holes
```

`ptype /o` is one of the best-kept secrets in GDB. It prints every field's
offset, size, and every byte of padding. Use it any time a struct's size
surprises you or you are writing it to a file or socket.

---

## Exercise E - small string optimisation, seen directly

In the output, compare the address of `small.data()` with `&local_int` and
with `big.data()`.

- `small` ("short") has its character data **inside the std::string object
  itself**, on the stack - a stack-ish `0x7ff...` address.
- `big` has a heap address.

That is SSO: libstdc++ keeps strings up to 15 characters inline to avoid an
allocation. You just observed an optimisation that is normally invisible.

---

## What you learned

- An address is a number; the stack is high, the heap is low, code is lower.
- Memory is bytes; types are interpretation.
- Little-endian puts the small byte first.
- `x/` and `ptype /o` answer layout questions definitively, in seconds.

Next: what happens when a pointer does **not** point at what you think.
