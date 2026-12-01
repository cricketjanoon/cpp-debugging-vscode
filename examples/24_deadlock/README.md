# 24 - Deadlock: diagnosing a program that has stopped

**Goal:** turn "it hangs" into a named pair of mutexes and a named pair of
threads, in under two minutes.

---

## Why deadlocks are good news

Compared with a data race, a deadlock is a gift:

- It is **deterministic once it happens** - the program stays frozen, so you
  can take all the time you want.
- Every participating thread is **parked at a specific line**.
- The diagnosis is mechanical.

The hard part is *noticing*: no crash, no error, 0% CPU, process alive.

---

## Exercise - diagnose a real deadlock

### 1. Make it hang

Edit `.vscode/launch.json` for this example, or use the prompt config:

```json
"args": ["--deadlock"]
```

Press `F5`. The program prints its banner and stops.

### 2. Pause it

Click the **pause button** (❚❚) in the debug toolbar. VS Code freezes every
thread and shows you the CALL STACK panel with all of them.

(From a terminal instead: `gdb -p $(pgrep 24_deadlock)`, then `Ctrl+C`.)

### 3. The one command that matters

```
-exec thread apply all bt
```

```
Thread 3 (Thread 0x7f544b1b4700 (LWP 8960)):          <-- "bob->alice"
#0  __lll_lock_wait () from /lib64/libpthread.so.0
#1  pthread_mutex_lock () from /lib64/libpthread.so.0
#2  __gthread_mutex_lock (__mutex=0x6131e0 <g_alice+32>) at gthr-default.h:748
#3  std::mutex::lock (this=0x6131e0 <g_alice+32>) at bits/std_mutex.h:103
#4  std::lock_guard<std::mutex>::lock_guard (...) at bits/std_mutex.h:162
#5  transfer_deadlocking (from=..., to=..., amount=100) at main.cpp:82

Thread 2 (Thread 0x7f544b9b5700 (LWP 8959)):          <-- "alice->bob"
#0  __lll_lock_wait () from /lib64/libpthread.so.0
#1  pthread_mutex_lock () from /lib64/libpthread.so.0
#2  __gthread_mutex_lock (__mutex=0x613240 <g_bob+32>) at gthr-default.h:748
#3  std::mutex::lock (this=0x613240 <g_bob+32>) at bits/std_mutex.h:103
#5  transfer_deadlocking (from=..., to=..., amount=100) at main.cpp:82

Thread 1 (LWP 8947) "24_deadlock":
#0  __pthread_timedjoin_ex () from /lib64/libpthread.so.0
#1  std::thread::join () from /lib64/libstdc++.so.6
#2  main (argc=2, argv=...) at main.cpp:291
```

### 4. Read it

Three facts jump out:

1. **Threads 2 and 3 are both in `__lll_lock_wait`.** That is glibc's "waiting
   for a mutex". Any thread parked there is a deadlock participant.
2. **They are both at `main.cpp:82`** - the *second* `lock_guard` in
   `transfer_deadlocking`.
3. **GDB prints the mutex right in the frame**: thread 3 wants
   `0x6131e0 <g_alice+32>`, thread 2 wants `0x613240 <g_bob+32>`. GDB has
   resolved the addresses to symbol names for you, so you do not even need
   step 5 - but do it anyway the first time, because in real code the mutex is
   often a member of a heap object with no symbol.

### 5. Identify the mutexes by name

```
-exec p &g_alice.m
$1 = (std::mutex *) 0x6131e0 <g_alice+32>
-exec p &g_bob.m
$2 = (std::mutex *) 0x613240 <g_bob+32>
```

So:
- Thread "alice->bob" **holds** alice's mutex and **wants** bob's.
- Thread "bob->alice" **holds** bob's mutex and **wants** alice's.

**A cycle. That is the deadlock, fully named.**

### 6. Confirm with the owner field

glibc's `pthread_mutex_t` records the owning thread's TID:

**Cast to `pthread_mutex_t*` rather than calling `native_handle()`.** The
method is inlined, so GDB answers `Cannot evaluate function -- may be inlined`.
The cast needs no function call and always works:

```
-exec p ((pthread_mutex_t*)&g_alice.m)->__data.__owner
$3 = 8999
-exec p ((pthread_mutex_t*)&g_bob.m)->__data.__owner
$4 = 9000
-exec p ((pthread_mutex_t*)&g_alice.m)->__data.__lock
$5 = 2

-exec info threads
  Id   Target Id                                      Frame
* 1    Thread ... (LWP 8947) "24_deadlock"  __pthread_timedjoin_ex ...
  2    Thread ... (LWP 8999) "alice->bob"   __lll_lock_wait ...
  3    Thread ... (LWP 9000) "bob->alice"   __lll_lock_wait ...
```

LWP 8999 (thread 2, **"alice->bob"**) owns **alice's** mutex and is waiting for
bob's. LWP 9000 (thread 3, **"bob->alice"**) owns **bob's** and is waiting for
alice's. **The cycle is proven, not inferred.**

The fields of a glibc `pthread_mutex_t`:

```
__data.__lock     0 = free, >0 = held/contended
__data.__owner    TID of the owning thread (0 if free)
__data.__count    recursion depth, for recursive mutexes
__data.__kind     mutex type (normal / recursive / errorcheck)
```

> **This is why naming your threads matters so much.** `"alice->bob"` versus
> `"bob->alice"` made the diagnosis obvious at a glance. With thirty threads
> called `Thread 17 (LWP 9981)` you would be counting stack frames instead.

---

## Attaching to a hung process in production

The same recipe works on a running service you did not start under a debugger:

```bash
# 1. who is stuck?
top -H -p <pid>                       # per-thread CPU; deadlock = 0%

# 2. the quickest possible answer, no interaction needed
gdb -p <pid> -batch -ex "thread apply all bt" > stacks.txt

# 3. or, without gdb at all:
cat /proc/<pid>/task/*/stack          # kernel stacks (needs root)
eu-stack -p <pid>                     # elfutils, lighter than gdb
```

`gdb -p <pid> -batch -ex "thread apply all bt"` is worth committing to
memory. It takes a snapshot of every thread's stack and detaches, with
minimal disruption to the process.

> **Safety note:** attaching stops the process for the duration. On a live
> service, take the dump quickly and detach. `gcore <pid>` takes a core dump
> and lets the process continue (example 27), which is often the better
> production move.

---

## ThreadSanitizer detects deadlocks too

```bash
cmake --build build --target 24_deadlock_san
TSAN_OPTIONS="second_deadlock_stack=1" ./build/bin/24_deadlock_san
```

TSan reports a **lock-order inversion as soon as it sees one**, even if the
deadlock never actually happened:

```
WARNING: ThreadSanitizer: lock-order-inversion (potential deadlock)
  Cycle in lock order graph: M1 (0x4040e8) => M2 (0x404148) => M1

  Mutex M2 acquired here while holding mutex M1 in thread T1:
    #0 pthread_mutex_lock
    #1 transfer_deadlocking(...) main.cpp:72

  Mutex M1 previously acquired by the same thread here:
    #1 transfer_deadlocking(...) main.cpp:63

  Mutex M1 acquired here while holding mutex M2 in thread T2:
    ...
```

This is enormously valuable: it finds latent deadlocks in CI that would
otherwise only manifest under production load at 3am. Run your test suite
under TSan.

Valgrind's `--tool=helgrind` also reports lock-order violations and needs no
rebuild.

---

## The four shapes of deadlock, and their fixes

### 1. AB-BA (lock order inversion)

Two threads taking two locks in opposite orders.

```cpp
// FIX 1 (best): take both at once. std::scoped_lock uses a
// deadlock-avoidance algorithm internally.
std::scoped_lock lock(from.m, to.m);          // C++17

// pre-C++17:
std::lock(from.m, to.m);
std::lock_guard<std::mutex> l1(from.m, std::adopt_lock);
std::lock_guard<std::mutex> l2(to.m,   std::adopt_lock);

// FIX 2: impose a global order when you cannot take them together.
// Any total order works; address order is the standard trick.
if (&from.m > &to.m) std::swap(first, second);
```

> **Document the lock hierarchy.** Write, in a header comment: "locks are
> always taken in the order: config -> registry -> connection -> buffer".
> Then a reviewer can check any new code against it.

### 2. Self-deadlock (recursive lock on a non-recursive mutex)

```cpp
void put(...) {
    std::lock_guard lock(m_);
    evict_if_needed();        // also locks m_ -> hangs
}
```

Public methods that lock calling other public methods that lock. Very common
in class design.

**Fix: the `_locked` convention.**

```cpp
void put(...) { std::lock_guard lock(m_); evict_if_needed_locked(); }
void evict_if_needed() { std::lock_guard lock(m_); evict_if_needed_locked(); }
private:
void evict_if_needed_locked();   // PRECONDITION: m_ is held. Never locks.
```

A suffix in the name encodes the precondition. Everyone on the team learns it
once.

`std::recursive_mutex` also "fixes" it, and is almost always the wrong
answer: it hides a confused design, and it does nothing for the lock-order
problem. Reach for it only when wrapping legacy code you cannot restructure.

The debugger signature of self-deadlock: **one** thread in `__lll_lock_wait`,
with that same mutex's `__owner` equal to its own TID.

### 3. Lock held across a callback

```cpp
void publish_broken() {
    std::lock_guard lock(m_);
    for (auto& h : handlers_) h();    // user code, holding our lock
}
```

You do not know what the handler does. It may lock something else (unknown
order), or call back into you (self-deadlock).

**Fix: copy under the lock, call outside it.**

```cpp
std::vector<Handler> snapshot;
{ std::lock_guard lock(m_); snapshot = handlers_; }
for (auto& h : snapshot) h();
```

> **The rule: never call unknown code while holding a lock.** This includes
> callbacks, virtual functions, operator overloads on user types, and anything
> that might allocate with a custom allocator.

### 4. Lock held across blocking I/O

```cpp
std::lock_guard lock(m_);
socket.read(buffer);          // may block for 30 seconds
```

Not strictly a deadlock, but indistinguishable from one in production: every
other thread queues behind a lock held by a thread waiting on the network.

**Fix: shrink the critical section.** Read into a local, then lock only to
publish the result.

---

## Diagnosis quick reference

| Symptom | Command | What you look for |
|---|---|---|
| Hang, 0% CPU | `thread apply all bt` | threads in `__lll_lock_wait`, `futex_wait`, `pthread_cond_wait` |
| Which mutex? | `p &some_object.m` and compare addresses | match the `mutex=0x...` in the stack |
| Who holds it? | `p m.native_handle()->__data.__owner` | a TID; match with `info threads` |
| Hang, 100% CPU | `thread apply all bt` several times | a spin loop, or a livelock |
| Potential, not yet hit | TSan / helgrind | `lock-order-inversion` |

---

## Checklist

- [ ] Multiple locks are taken with `std::scoped_lock`, or in a documented
      global order
- [ ] No public locking method calls another public locking method
      (use the `_locked` convention)
- [ ] No callbacks, virtual calls or I/O while holding a lock
- [ ] Every thread has a name
- [ ] The lock hierarchy is written down in a header
- [ ] CI runs the test suite under TSan or helgrind
- [ ] For production: you know how to run
      `gdb -p <pid> -batch -ex "thread apply all bt"`
