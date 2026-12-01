# 09 - Data breakpoints (watchpoints): "who is changing my variable?"

**Goal:** learn the one debugger feature that turns a week-long memory
corruption hunt into a two-minute job.

This is the single most valuable technique in this tutorial. If you read only
one example, read this one.

---

## The situation

A value is correct at point A and wrong at point B. Between them, fifty
functions ran. None of them obviously touches it. A line breakpoint is no help
because you do not know which line to break on - that *is* the question.

A **data breakpoint** (GDB calls it a **watchpoint**) answers it directly:
*stop the program the instant these bytes change, and tell me where I am.*

---

## How to set one

### In the VS Code UI

1. Start a debug session and stop somewhere the variable is in scope.
2. In the **VARIABLES** panel, expand the object.
3. **Right-click the field -> "Break on Value Change"**.
4. It shows up in the BREAKPOINTS panel.
5. Press `F5`.

### In the DEBUG CONSOLE (more control)

```
-exec watch  g_config.max_connections        # stop on write
-exec rwatch g_config.retry_count            # stop on read
-exec awatch g_config.timeout_ms             # stop on read or write
-exec watch -l accounts[1].balance_cents     # watch the ADDRESS, not the expression
-exec watch *(int*)0x41eeb0                  # watch a raw address
-exec watch counter if counter > 1000        # conditional
-exec info watchpoints                       # list them
-exec delete 3                               # remove watchpoint 3
```

---

## Exercise A - find who corrupted `max_connections`

1. Open `main.cpp`, put a **line** breakpoint on
   `std::cout << "\nrunning a sequence of tuning calls...\n";`
2. `F5`. The program stops; `g_config.max_connections` is `256`.
3. DEBUG CONSOLE:
   ```
   -exec watch g_config.max_connections
   ```
   GDB replies:
   ```
   Hardware watchpoint 2: g_config.max_connections
   ```
   Note the word **Hardware** - this costs nothing.
4. `F5`.

You stop with:

```
Hardware watchpoint 2: g_config.max_connections

Old value = 256
New value = 1999467877
0x00007ffff717ba34 in __strcpy_avx2_rtm () from /lib64/libc.so.6
```

5. Look at the **CALL STACK**:
   ```
   #0  __strcpy_avx2_rtm () from /lib64/libc.so.6
   #1  set_name (new_name=0x403680 "staging-cluster-eu-west-1") main.cpp:107
   #2  main ()                                                  main.cpp:158
   ```

**There is your culprit.** `set_name` never mentions `max_connections`. It
`strcpy`s a 25-byte string into a 16-byte `name[16]`, and the overflow lands
exactly on the next field.

6. Confirm it. In the DEBUG CONSOLE:
   ```
   -exec p g_config
   -exec x/32xb &g_config
   -exec p/x g_config.max_connections
   ```
   You get:
   ```
   $1 = {name = "staging-cluster-", max_connections = 1999467877,
         timeout_ms = 762606437, retry_count = 49}
   $2 = 0x772d7565
   ```
   `0x772d7565` is the bytes `65 75 2d 77` little-endian = ASCII
   `e`, `u`, `-`, `w` - the "eu-w" of "staging-cluster-**eu-w**est-1". The
   *value itself* tells you a string overflowed into an integer field.
   Note also that `name` printed as exactly 16 characters, `timeout_ms` is
   junk too, and `retry_count` is 49 = ASCII `'1'`, the last character of the
   string. The whole struct is mapped out for you.

> **Reading a corrupted value as ASCII is a real diagnostic habit.** If an
> integer field suddenly contains something in the range `0x20`-`0x7e` per
> byte, a string wrote over it.

---

## Exercise B - watch one element of a vector

1. Line breakpoint on `std::cout << "applying transactions...\n";`, `F5`.
2. ```
   -exec watch -l accounts[1].balance_cents
   ```
3. `F5` repeatedly. You stop only on transactions affecting index 1, each time
   showing Old value / New value and the `apply_transaction` frame.

**Why `-l`?** Without it, GDB re-evaluates `accounts[1].balance_cents` as an
expression. For a `std::vector` that may involve following pointers that
themselves change, and GDB may decide it cannot use hardware, falling back to
single-stepping (thousands of times slower). With `-l` ("location"), GDB
resolves it to a concrete address once and watches that address in hardware.

**The catch:** if the vector reallocates (example 08), that address stops
belonging to the element. The watchpoint will fire on whatever moves into the
old block, which is itself useful information.

---

## Exercise C - a read watchpoint

```
-exec rwatch g_config.retry_count
-exec continue
```

You stop inside `log_config`, which reads it. Use this to answer "is anything
still using this field?" before you delete it, or "what is reading this flag
so often?" in a performance investigation.

`rwatch` is hardware-only - GDB has no way to emulate reads in software.

---

## Hardware vs software - read GDB's reply, always

| GDB says | Meaning | Cost |
|---|---|---|
| `Hardware watchpoint 2:` | uses DR0-DR3 | free |
| `Watchpoint 2:` | software - single-steps everything | ~1000x slower |

You get **four** hardware watchpoints on x86-64, each covering at most 8
bytes and requiring natural alignment. Ask for a 5th, or watch a whole
200-byte struct, and you silently get the slow kind.

```
-exec show can-use-hw-watchpoints       # 1 = allowed
-exec info watchpoints                  # see what you have, with hit counts
```

If you must watch a large region, watch its **first 8 bytes**, or watch a
canary you place next to it (example 05).

---

## The scope trap

```
Watchpoint 2 deleted because the program has left the block
in which its expression is valid.
```

A watchpoint on a *local* variable dies with its frame. If you want to keep
following the same memory after the function returns, watch the address:

```
-exec watch -l *(int*)&obj.field
-exec p &obj.field           # get the address, then
-exec watch *(int*)0x7ffd3c2a9b4c
```

---

## When to reach for a watchpoint

- A field changes and you cannot find the writer. **Always.**
- A counter goes negative, a size becomes absurd, a pointer becomes
  `0xdeadbeef` - watch it and catch the write.
- A flag that "something" sets. `rwatch` tells you the readers, `watch` the
  writers.
- Heap corruption where the overflow source is unknown: put a watchpoint on
  the first bytes *after* a suspect buffer.

## When a watchpoint will not help

- The corruption is done by another **process** or by the kernel (DMA, shared
  memory). The CPU debug registers only see this process's accesses.
- The write happens in a thread you are not watching - watchpoints are
  per-thread in some configurations. Check `-exec info threads`.
- The bug is an out-of-bounds *read*, not a write. Use ASan (example 10).

---

## Senior-engineer summary

Line breakpoints answer "what is the state *here*?"
Watchpoints answer "*where* did the state become wrong?"

The second question is almost always the one you actually have, and almost
nobody new to C++ knows the feature exists.
