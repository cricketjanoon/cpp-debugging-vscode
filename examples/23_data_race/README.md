# 23 - Data races: multithreaded debugging and ThreadSanitizer

**Goal:** understand why you cannot debug a race with breakpoints, and learn
the tool that finds races which have never even happened.

---

## Run it several times

```bash
for i in 1 2 3; do ./build/bin/23_data_race | grep "got"; done
```

```
  got      : 523417   <-- expected 800000
  got      : 611289
  got      : 800000   <-- sometimes "correct"
```

A different answer every run. That is a data race.

---

## Why `++counter` is not atomic

```asm
mov  eax, DWORD PTR counter[rip]     ; load      <- another thread can run here
add  eax, 1                          ; increment <- and here
mov  DWORD PTR counter[rip], eax     ; store     <- and here
```

See it for yourself in the debugger:

```
-exec disassemble /s race_increment
```

Two threads that both execute the `load` before either executes the `store`
produce one increment instead of two. That is the lost update.

---

## Why the debugger alone cannot help

**Setting a breakpoint serialises the threads.** When the debugger stops the
process, the interleaving that caused the bug does not occur. You will watch
the counter increment correctly, forever, and conclude the code is fine.

This is the classic **heisenbug**: observing it changes it. The same applies
to `printf` debugging, which adds a lock and a syscall and completely changes
the timing.

Races need a tool that reasons about *ordering*, not one that observes
*timing*.

---

## The tool: ThreadSanitizer

```bash
cmake --build build --target 23_data_race_san
./build/bin/23_data_race_san
```

> Missing? `sudo dnf install -y libtsan` and re-run `cmake -S . -B build`.

```
==================
WARNING: ThreadSanitizer: data race (pid=4242)
  Write of size 8 at 0x55a8f0e0a038 by thread T2:
    #0 race_increment(int) main.cpp:72 (23_data_race_san+0x401c3a)
    #1 operator() main.cpp:218
    #2 std::thread::_State_impl<...>::_M_run() ...

  Previous write of size 8 at 0x55a8f0e0a038 by thread T1:
    #0 race_increment(int) main.cpp:72 (23_data_race_san+0x401c3a)
    #1 operator() main.cpp:218

  Location is global 'g_racy_counter' of size 8 at 0x55a8f0e0a038

  Thread T2 (tid=4245, running) created by main thread at:
    #0 pthread_create
    #1 main main.cpp:217

  Thread T1 (tid=4244, running) created by main thread at:
    ...
SUMMARY: ThreadSanitizer: data race main.cpp:72 in race_increment(int)
==================
```

### How to read it

1. **The two conflicting accesses** - what kind (read/write), what size, which
   source line, and in which thread.
2. **"Location is global 'g_racy_counter'"** - the variable, by name. For heap
   data it instead gives you the allocation stack.
3. **Where each thread was created** - so you can find the spawning code.

Everything you need, named. And crucially: **TSan reports races that did not
actually interleave badly on this run.** It tracks the happens-before relation,
so if two accesses *could* have raced, it says so.

### Running it in the debugger

Use **"C++: Debug current example (sanitized build)"**. It sets
`TSAN_OPTIONS=halt_on_error=1`, so the process stops at the first race and VS
Code catches it with all threads still alive.

Other useful options:

```bash
TSAN_OPTIONS="halt_on_error=1:history_size=7:second_deadlock_stack=1" ./prog
```

- `history_size=7` (max) keeps more memory-access history, so the "previous
  access" stack is more likely to be complete.
- `halt_on_error=1` stops at the first race instead of continuing.

### Valgrind alternative (no rebuild)

```bash
valgrind --tool=helgrind ./build/bin/23_data_race
valgrind --tool=drd      ./build/bin/23_data_race
```

In VS Code: *Terminal -> Run Task -> `valgrind: helgrind current example`*.

Helgrind finds races and lock-order problems and needs no recompilation, but
it is slower than TSan and produces more false positives on lock-free code.
TSan is the better tool when you can rebuild.

---

## Navigating threads in VS Code

While stopped at any breakpoint:

- The **CALL STACK** panel lists every thread, each expandable to its own
  stack. Click a thread to make it current; VARIABLES and WATCH follow.
- Names come from `pthread_setname_np`, which this example calls. **Name every
  thread in every real program** - `Thread 4 "db-writer"` beats
  `Thread 4 (LWP 12345)` enormously when you have thirty of them.

Console commands:

```
-exec info threads                 # list all, * marks current
-exec thread 3                     # switch to thread 3
-exec thread apply all bt          # EVERY thread's stack at once
-exec thread apply all bt 5        # top 5 frames of each - the usual choice
-exec thread name my-thread        # name the current one
-exec thread find db-writer        # find by name
```

**`thread apply all bt` is the single most important command in
multithreaded debugging.** It is the first thing to run on any hang, deadlock
or mysterious multithreaded crash. Example 24 uses it in anger.

### Stepping one thread at a time

By default, continuing resumes **all** threads, which makes single-stepping
one thread through a critical section impossible.

```
-exec set scheduler-locking on       # only the current thread runs
-exec set scheduler-locking step     # others frozen during step, free on continue
-exec set scheduler-locking off      # default
```

With `on`, you can step thread 2 through a critical section while thread 3
stays frozen exactly where it is - which lets you *construct* an interleaving
by hand and prove a race exists.

> **Careful:** with `scheduler-locking on`, if the thread you are stepping
> blocks on a mutex held by a frozen thread, you deadlock the debug session.
> Set it back to `off` to recover.

### VS Code's stop mode

cpptools stops all threads at a breakpoint by default. You can get
per-thread-aware breakpoints in GDB:

```
-exec break main.cpp:72 thread 3     # only fires for thread 3
```

---

## Race 3 - the stop flag that is not benign

```cpp
static bool g_stop_plain = false;
while (!g_stop_plain) { ++spins; }
```

At `-O0`, this works. At `-O2`, the compiler reasons: *nothing in this loop
modifies `g_stop_plain`, so I can load it once before the loop*. The loop
becomes:

```asm
    mov  al, BYTE PTR g_stop_plain[rip]
    test al, al
    jne  .done
.loop:
    add  rbx, 1
    jmp  .loop                ; infinite
```

**An infinite loop, generated correctly from your incorrect code.**

See it:

```bash
g++ -O2 -S -o - examples/23_data_race/main.cpp | grep -A15 worker_plain
```

The fix is `std::atomic<bool>`, which tells the compiler the value may change
asynchronously. `volatile` is **not** the fix - it prevents the hoist but
provides no memory ordering, so you can still see stale data on other cores.
`volatile` is for memory-mapped hardware registers, not for threads.

---

## Race 4 - check-then-act

```cpp
bool withdraw(int amount) {
    { lock_guard l(m_); ok = balance_ >= amount; }   // check
    if (ok) { lock_guard l(m_); balance_ -= amount; }// act
}
```

Both accesses are locked. There is **no data race** - TSan may not report
anything. And the code is still wrong, because between the two lock
acquisitions another thread can withdraw the same money.

Output shows `BrokenBank` ending with a **negative balance**.

> **This is the critical distinction: a data race is a memory-model
> violation. A race condition is a logic error.** TSan finds the first. Only
> reasoning finds the second.

The rule: **the check and the action that depends on it must be inside the
same critical section.**

```cpp
bool withdraw(int amount) {
    std::lock_guard<std::mutex> lock(m_);
    if (balance_ < amount) return false;
    balance_ -= amount;
    return true;
}
```

The same mistake appears as:

- `if (!map.count(k)) map[k] = v;` across two locks
- `if (ptr) ptr->use();` where another thread may null `ptr`
- `if (!file_exists(p)) create(p);` (TOCTOU - a security bug class)
- `if (q.size() > 0) q.pop();`

---

## Debugging a race without TSan

Sometimes you cannot rebuild. In rough order of usefulness:

1. **Think about it.** List every shared mutable variable. For each, name the
   mutex or atomic that protects it. The one you cannot name is the bug. This
   genuinely works better than any amount of stepping.
2. **Add deliberate delays** to widen the window:
   ```cpp
   std::this_thread::sleep_for(std::chrono::microseconds(1));
   ```
   between the check and the act. If the failure rate jumps, you have found
   the window. Remove them afterwards.
3. **Stress it.** Run with more threads than cores, on a loaded machine, in a
   loop, for hours. Races are a probability game; raise the probability.
4. **`set scheduler-locking on`** to construct the bad interleaving manually
   and prove it.
5. **Assertions on invariants** in debug builds:
   `assert(balance_ >= 0);` turns a silent corruption into a stack trace.
6. **A watchpoint on the shared variable** (example 09) with
   `thread apply all bt` at each stop, to see who touches it.

---

## The rules that prevent all of this

1. **Every shared mutable variable has exactly one owner: a mutex, an atomic,
   or a single thread.** Write it down in a comment next to the declaration.
   ```cpp
   std::mutex m_;
   int balance_;   // guarded by m_
   ```
2. **Never a plain `bool` / `int` as a cross-thread flag.** `std::atomic`.
3. **`std::lock_guard` / `std::scoped_lock`, never manual lock/unlock.**
   Exception safety plus no forgotten unlocks.
4. **Check and act in the same critical section.**
5. **Prefer not sharing at all** - message passing, thread-local state,
   immutable shared data. The fastest synchronisation is none.
6. **Name your threads.** One line, saves hours.
7. **Run the test suite under TSan in CI.**
