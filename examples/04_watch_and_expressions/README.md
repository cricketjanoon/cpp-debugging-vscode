# 04 - The WATCH panel, expressions, and value formatting

**Goal:** stop reading variables one at a time, and start asking the debugger
direct questions about your data.

---

## VARIABLES vs WATCH

- **VARIABLES** = everything in scope, chosen by the compiler.
- **WATCH** = expressions chosen by *you*, re-evaluated at every stop.

Add one with the `+` in the WATCH panel header, or select an expression in the
editor, right-click -> **Add to Watch**.

Watch expressions are evaluated **in the frame selected in CALL STACK**. Click
a different frame and your watches re-evaluate there (and some will go red -
"not in scope" - which is information, not an error).

---

## Exercise - work down this list

Set a breakpoint on `std::uint32_t checksum = fnv1a(packet, sizeof packet);`
and press `F5`. Then add each of these to WATCH and read the result.

### Plain inspection

```
flags
hdr
hdr.payload_len
image
image[3]
image[3].g
counters
cursor
*cursor
cursor->r
```

### Number bases - VS Code format suffixes

Append a comma and a letter:

```
flags,x      -> 0xa035      hexadecimal
flags,o      -> 0120065     octal
flags,b      -> 1010000000110101   binary (newer cpptools)
flags,d      -> 41013       force decimal
packet,x     -> the buffer in hex
```

Equivalent GDB syntax, typed in the DEBUG CONSOLE, works everywhere:

```
-exec p/x flags
-exec p/t flags          # /t = binary
-exec p/d flags
-exec p/c packet[0]      # as a character
-exec p/a $rip           # as an address (shows symbol+offset)
```

### Signed vs unsigned - the classic trap

```
signed_v        -> -1
unsigned_v      -> 4294967295
signed_v == (int)unsigned_v     -> true
signed_v < unsigned_v           -> false   (!!)
```

That last one is not a debugger bug. In C++, comparing `int` with `unsigned`
converts the `int` to unsigned, so `-1` becomes `4294967295`. Seeing it happen
in a watch window teaches it better than any article. (Example 14 goes deeper.)

### Artificial arrays - the `@` operator

GDB's most underused feature. When you have a pointer and a length, `@` makes
the debugger treat it as an array:

```
-exec p *packet@16          # first 16 bytes
-exec p/x *packet@32        # all 32, in hex
-exec p *image.data()@8     # the vector contents via its raw pointer
-exec p *cursor@4           # 4 pixels starting at the cursor
```

In the WATCH panel you can type `*packet@16` directly too.

This is how you inspect a `(T* ptr, size_t len)` pair, which is most of the
data in any C or systems codebase.

### Calling functions

```
fnv1a(packet, 8)
counters.size()
image.size()
hdr.payload_len * 2 + 4
```

GDB runs these for real. Now the dangerous one - add it and watch the
program's own output change at the end:

```
bump_counter()
```

The final `side effect counter` line will be non-zero. **Your observation
changed the program.** Remember this the next time you put
`cache.lookup(key)` in a watch window and the cache statistics stop making
sense.

### Sanity checks that update live

The best watch expressions are not variables, they are *assertions*:

```
running >= 0
i < (int)image.size()
hdr.payload_len <= sizeof packet
checksum == 0
cursor >= image.data() && cursor < image.data() + image.size()
```

Put your invariants in WATCH, then step. The moment one flips to `false` you
have found the line that broke it.

---

## Changing values from the debugger

In VARIABLES or WATCH, double-click a value, type a new one, press Enter.
Or in the DEBUG CONSOLE:

```
-exec set var flags = 0xFFFF
-exec set var hdr.payload_len = 0
-exec set var image[0].r = 255
-exec set var cursor = image.data()
```

Why this matters: it lets you test the fix before you write it. "If this field
were 0, would the crash go away?" - set it to 0 and continue. Thirty seconds,
no rebuild.

---

## Loop drill

Breakpoint on `running += image[i].r;`. Add to WATCH:

```
i
image[i].r
running
running / (i + 1)
(double)running / (i + 1)
```

Press `F5` repeatedly. Note that `running / (i + 1)` does integer division and
the cast version does not - a bug category that has shipped in production more
times than anyone wants to admit, and one you can see here in two seconds.

---

## What you learned

The WATCH panel is a REPL over your frozen program. Variables are the boring
case. Invariants, pointer arithmetic, casts, artificial arrays and pure
function calls are where it earns its keep.
