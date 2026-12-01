# 12 - Memory leaks: finding what was never freed

**Goal:** detect all three shapes of leak, read a leak report, and understand
why the most dangerous one is the one no tool will flag.

---

## Why a debugger alone cannot find a leak

A leak is the **absence** of an event. There is no faulting instruction to
stop on, no bad value to watch. Breakpoints do not help. You need either:

- a tool that remembers every allocation and checks at exit
  (**LeakSanitizer**, **Valgrind**), or
- a measurement over time (**RSS**), for the leaks that are technically not
  leaks at all.

---

## Run it

```bash
./build/bin/12_memory_leak
```

Watch the `RSS` numbers climb. RSS = *Resident Set Size*, the physical memory
your process occupies, read straight from `/proc/self/status`.

Note the contrast:

```
RSS at start:               1912 KB
RSS after shape 1:          3576 KB     <- 400 KB leaked
RSS after shape 2:          8240 KB     <- ~5 MB leaked on the error paths
RSS after the SAFE version: 8240 KB     <- same workload, ZERO growth
```

Same work, same number of records, same failure rate. The only difference is
`std::make_unique` instead of `new`.

---

## Tool 1 - LeakSanitizer

```bash
cmake --build build --target 12_memory_leak_san
./build/bin/12_memory_leak_san
```

(LeakSanitizer is included in `-fsanitize=address` and runs at exit.)

```
==4242==ERROR: LeakSanitizer: detected memory leaks

Direct leak of 464288 byte(s) in 1769 object(s) allocated from:
    #0 0x... in operator new(unsigned long)
    #1 0x401c8a in process_record_leaky(int, std::string&) main.cpp:103
    #2 0x401f12 in main main.cpp:178

Direct leak of 409600 byte(s) in 100 object(s) allocated from:
    #0 0x... in operator new[](unsigned long)
    #1 0x401a44 in leak_forgotten_delete() main.cpp:84
    #2 0x401ed0 in main main.cpp:170

SUMMARY: AddressSanitizer: 873888 byte(s) leaked in 1869 allocation(s).
```

**What you get: the allocation stack, the byte count, and the object count.**
Note what you do *not* get: where it *should* have been freed. That part is
still your job - but knowing the allocation site is 90% of it.

Useful knobs:

```bash
# leak checking without the rest of ASan (faster)
g++ -fsanitize=leak -g main.cpp

# more stack frames in the report
ASAN_OPTIONS=malloc_context_size=30 ./build/bin/12_memory_leak_san

# turn leak checking off temporarily
ASAN_OPTIONS=detect_leaks=0 ./build/bin/12_memory_leak_san

# suppress known third-party leaks
LSAN_OPTIONS=suppressions=lsan.supp ./build/bin/12_memory_leak_san
```

A suppressions file is just:
```
leak:libsomevendor.so
leak:SomeNoisyFunction
```

---

## Tool 2 - Valgrind (no rebuild needed)

```bash
valgrind --leak-check=full --show-leak-kinds=all --track-origins=yes \
         ./build/bin/12_memory_leak
```

Or in VS Code: *Terminal -> Run Task -> `valgrind: memcheck current example`*.

```
==4242== HEAP SUMMARY:
==4242==     in use at exit: 6,123,456 bytes in 12,345 blocks
==4242==   total heap usage: 20,123 allocs, 7,778 frees, 9,876,543 bytes allocated
==4242==
==4242== 409,600 bytes in 100 blocks are definitely lost in loss record 3 of 5
==4242==    at 0x...: operator new[](unsigned long)
==4242==    by 0x...: leak_forgotten_delete() (main.cpp:84)
==4242==    by 0x...: main (main.cpp:170)
==4242==
==4242== 5,242,880 bytes in 10,000 blocks are still reachable in loss record 5 of 5
==4242==    by 0x...: SessionCache::put(...) (main.cpp:141)
==4242==
==4242== LEAK SUMMARY:
==4242==    definitely lost: 873,888 bytes in 1,869 blocks
==4242==    indirectly lost: 0 bytes in 0 blocks
==4242==      possibly lost: 0 bytes in 0 blocks
==4242==    still reachable: 5,242,880 bytes in 10,000 blocks
```

### Read the categories

| Category | Meaning | Action |
|---|---|---|
| **definitely lost** | no pointer to it exists | **fix it** |
| **indirectly lost** | only reachable from a lost block | fix the parent |
| **possibly lost** | a pointer into the middle of it exists | investigate |
| **still reachable** | a pointer exists at exit | *usually* fine at exit, **but see shape 3** |

---

## Exercise - catch the early-return leak in the debugger

A leak tool tells you the allocation line. To see *why* it leaks, use a
conditional breakpoint.

1. Breakpoint on `if (id % 7 == 0) {` in `process_record_leaky`.
2. Give it the condition `id % 7 == 0`.
3. `F5`. Note `r` in VARIABLES - a live allocation.
4. `F10`, `F10` - you `return false` and `r` goes out of scope **without
   `delete`**. The address is now unreachable: a leak, created in front of you.

Now do the same in `process_record_safe`. Step out and watch
`~unique_ptr` run on the way. **Every** exit path runs it, including a
`throw`. That is RAII, and it is the entire answer to this bug class.

---

## Shape 3: the leak that is not a leak

`SessionCache` never forgets an entry. At exit, every byte is still reachable,
so:

- LeakSanitizer reports **nothing**.
- Valgrind reports it as **still reachable**, which most people skim past.

But the process grows forever and gets OOM-killed on day three.

**This is the leak shape that actually takes down services**, and no memory
tool will tell you about it. You find it by:

1. **Watching RSS over time** - exactly what this example prints. In
   production: `ps -o rss= -p <pid>`, or the `container_memory_working_set`
   metric, graphed.
2. **Heap profiling** - `valgrind --tool=massif ./prog` then
   `ms_print massif.out.*` shows you which call sites hold the most memory
   *over time*, not just what leaked at exit. This is the right tool for
   "memory grows but nothing is lost".
3. **Bounding every cache at design time.** A cache without an eviction
   policy is a memory leak with better PR.

```bash
valgrind --tool=massif ./build/bin/12_memory_leak
ms_print massif.out.* | head -60
```

---

## Debugging a leak when you cannot reproduce it

Techniques from real incidents, in order of how often they work:

1. **Compare `total allocs` vs `total frees`** in the Valgrind summary. A
   growing gap across runs of different lengths localises the loop.
2. **`gdb -p <pid>` on the running process**, then `info proc mappings` to see
   how large the heap is, and `p g_cache.size()` to check your suspect
   containers directly. This works on production processes.
3. **Add a counter next to every allocation site** in a suspicious subsystem
   and expose it in a `/metrics` endpoint. Crude, effective, shippable.
4. **`malloc_stats()`** (glibc) called from a signal handler or from GDB:
   `-exec call malloc_stats()` prints arena statistics live.

---

## Prevention

1. **Never write a bare `new`.** `std::make_unique`, `std::make_shared`,
   `std::vector`, `std::string`. If your codebase has no `new`, it has no
   leaks of shape 1 or 2.
2. **RAII for every resource**, not just memory: files, sockets, locks,
   handles. Write a tiny wrapper class rather than remembering to call
   `close()` on every path.
3. **Every cache gets a bound** - a maximum size, a TTL, or both. Decide it
   when you write the cache, not during the incident.
4. **Run the test suite under LeakSanitizer in CI.** It costs minutes and
   catches shapes 1 and 2 permanently.
5. **Graph RSS in production.** It is the only detector for shape 3.
