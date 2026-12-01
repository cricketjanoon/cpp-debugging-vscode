# 25 - Condition variables: lost wakeups and spurious wakeups

**Goal:** understand why `cv.wait()` without a predicate is always a bug, and
learn to tell a lost wakeup from a deadlock in a stack trace.

---

## The one fact

> `notify_one()` wakes a thread that is **already waiting**. If nobody is
> waiting at that instant, the notification is **discarded**. There is no
> queue and no memory.

```
producer                          consumer
--------                          --------
queue.push(item)
cv.notify_one()     <-- nobody waiting; dropped on the floor
                                  cv.wait(lock)   <-- waits forever
```

That is a **lost wakeup**. The item is sitting in the queue and the consumer
is asleep waiting to be told about it.

---

## The fix, which is always the same

The condition variable is only an optimisation that saves you from polling.
The real state lives in a variable **you** own, protected by the mutex.

```cpp
std::unique_lock<std::mutex> lock(m_);
cv_.wait(lock, [this] { return !q_.empty() || closed_; });
```

That predicate form is exactly equivalent to:

```cpp
while (!(!q_.empty() || closed_)) cv_.wait(lock);
```

Note what it does:

1. **Checks the predicate before waiting at all.** If the state is already
   satisfied, it never waits - so a notification that arrived earlier cannot
   be "lost", because the *state change* is what matters, not the signal.
2. **Re-checks after every wake**, in a loop.

### Spurious wakeups

`pthread_cond_wait` may return with no notification whatsoever. POSIX permits
it and it genuinely happens. So even with no lost-wakeup risk,
**`if (...) cv.wait(lock);` is broken**. The loop is not optional.

### The three rules

1. Hold the mutex while **changing** the state.
2. Hold the mutex while **checking** the state.
3. Always wait with a **predicate** (or an explicit `while` loop).

---

## Exercise A - the correct queue, under the debugger

1. Breakpoint inside the consumer lambda's `while (q.pop(item))` loop.
2. `F5`, then pause the program while it is running.
3. Look at CALL STACK. Idle consumers show:

```
Thread 4 "consumer-1":
#0  futex_wait (...)
#1  __pthread_cond_wait_common (...)
#2  __pthread_cond_wait (...)
#3  std::condition_variable::wait(std::unique_lock<std::mutex>&)
#4  std::condition_variable::wait<lambda>(...)
#5  CorrectQueue<int>::pop(int&)  main.cpp:112
```

4. Now check the mutex. Cast rather than calling `native_handle()`, which is
   inlined and which GDB therefore refuses to evaluate:
   ```
   -exec p ((pthread_mutex_t*)&q.m_)->__data.__owner
   $1 = 0
   ```
   **Zero - nobody holds it.** `cv.wait()` releases the mutex while parked and
   re-acquires it on wake. That is the atomic release-and-wait that makes
   condition variables work.

> **This is the key diagnostic difference:**
> - A thread in `__lll_lock_wait` is **blocked on a mutex** -> look for a
>   deadlock (example 24).
> - A thread in `pthread_cond_wait` is **waiting to be told something** ->
>   look for a lost wakeup, or a producer that died.

---

## Exercise B - diagnose a lost wakeup

Set `"args": ["--lost-wakeup"]` and press `F5`. The program hangs.

1. Press **pause**.
2. ```
   -exec thread apply all bt
   ```

```
Thread 2 "stuck-consumer":
#0  futex_wait ...
#3  std::condition_variable::wait(std::unique_lock<std::mutex>&)
#4  BrokenQueue<int>::pop()  main.cpp:84
#5  operator()  main.cpp:287

Thread 1 "25_condvar":
#0  __pthread_clockjoin_ex ...
#3  std::thread::join
#4  main  main.cpp:291
```

3. **Nobody is in `__lll_lock_wait`.** No mutex is held. This is not a
   deadlock.
4. Check whether the thing being waited for already exists:
   ```
   -exec frame 4
   -exec p bq.q_
   $1 = std::deque with 0 elements
   -exec p bq.q_.size()
   ```
5. Here the queue is genuinely empty, and no producer thread exists in
   `info threads` - **so nobody will ever notify**. The consumer waits
   forever.

In the more common production version of this bug, step 4 shows a
**non-empty** queue: the data is there, the consumer is asleep, and the
notification was sent before the consumer began waiting. That instantly
identifies it as a lost wakeup rather than a starved producer.

### The diagnosis table

| Stack shows | Check | Conclusion |
|---|---|---|
| `__lll_lock_wait` | `((pthread_mutex_t*)&m)->__data.__owner` | **Deadlock** - find the cycle |
| `pthread_cond_wait`, state satisfied | the predicate's variables | **Lost wakeup** - missing predicate |
| `pthread_cond_wait`, state not satisfied, no producer alive | `info threads` | **Producer died or never started** |
| `pthread_cond_wait`, everything fine | - | normal idle; look elsewhere |

---

## Exercise C - `notify_one` with two different predicates

`BoundedBufferBroken` has producers waiting for space and consumers waiting
for items - **on the same condition variable** - and signals with
`notify_one()`.

The failure: a producer finishes, calls `notify_one()`, and the kernel wakes
**another producer**. That producer's predicate (`size() < cap_`) is false, so
it goes straight back to sleep. The consumer that could have made progress was
never woken. The system stalls with work available.

This is intermittent, load-dependent, and extremely annoying.

### Two fixes

```cpp
// FIX 1: one condition variable per condition (preferred - no wasted wakeups)
std::condition_variable not_full_, not_empty_;
void put(int v) {
    not_full_.wait(lock, [this]{ return q_.size() < cap_; });
    ...
    not_empty_.notify_one();        // wakes a CONSUMER
}

// FIX 2: notify_all (correct, but wakes everyone - a thundering herd)
cv_.notify_all();
```

### `notify_one` vs `notify_all` - the rule

> Use `notify_one` **only** when every waiter on that condition variable is
> waiting for the *same* predicate and any one of them can handle the event.
> Otherwise use `notify_all`, or split the condition variable.

And **always `notify_all` for shutdown** - every waiter needs to learn the
queue is closed, not just one. `CorrectQueue::close()` does exactly this.

---

## Exercise D - timed waits turn hangs into alerts

```cpp
if (!cv_.wait_for(lock, timeout, predicate)) {
    log_warn("queue wait timed out after {} ms - possible lost wakeup", ms);
    return false;
}
```

In production code, prefer `wait_for` with a generous timeout over a bare
`wait`. A lost wakeup then produces a **log line and a metric** instead of a
silent hang that your monitoring reports as "healthy".

The program demonstrates `pop_for` returning `false` after 200 ms on an empty
queue.

> **`wait_for` with a predicate handles spurious wakeups correctly too** - it
> re-waits with the remaining time. The raw two-argument `wait_for` (no
> predicate) returns `cv_status::timeout`/`no_timeout` and makes you handle
> that yourself; use the predicate overload.

Always use `std::chrono::steady_clock` for timeouts. `system_clock` can jump
backwards when NTP adjusts the system time, which has caused real outages.

---

## The canonical correct queue

This is the shape worth memorising and reusing:

```cpp
template <typename T>
class Queue {
public:
    void push(T item) {
        { std::lock_guard<std::mutex> lock(m_); q_.push_back(std::move(item)); }
        cv_.notify_one();
    }

    bool pop(T& out) {                       // false == closed and drained
        std::unique_lock<std::mutex> lock(m_);
        cv_.wait(lock, [this]{ return !q_.empty() || closed_; });
        if (q_.empty()) return false;
        out = std::move(q_.front());
        q_.pop_front();
        return true;
    }

    void close() {
        { std::lock_guard<std::mutex> lock(m_); closed_ = true; }
        cv_.notify_all();                    // ALL, not one
    }

private:
    std::mutex              m_;
    std::condition_variable cv_;
    std::deque<T>           q_;
    bool                    closed_ = false;   // guarded by m_
};
```

Every element of it is load-bearing:

- `closed_` in the predicate - otherwise consumers hang at shutdown
- `notify_all` in `close()` - otherwise only one consumer exits
- `pop` returning `bool` - the caller needs to distinguish "item" from "done"
- `notify_one` outside the lock in `push` - avoids waking a thread that
  immediately blocks on the mutex you still hold

---

## ThreadSanitizer and condition variables

```bash
cmake --build build --target 25_condvar_lost_wakeup_san
./build/bin/25_condvar_lost_wakeup_san
```

TSan understands condition variables and will catch:

- modifying the predicate's state **without** holding the mutex (a race)
- destroying a `condition_variable` or `mutex` while a thread is waiting on it
- `notify` on a destroyed condition variable

It will **not** catch a missing predicate, because that is a logic error, not
a memory-model violation. No tool will. Only the three rules will.

---

## Checklist

- [ ] Every `cv.wait()` has a predicate (or an explicit `while` loop)
- [ ] The predicate reads only state protected by the same mutex
- [ ] State changes happen while holding the mutex, before the notify
- [ ] `notify_all` whenever waiters may have different predicates
- [ ] `notify_all` on shutdown, always
- [ ] A shutdown flag is part of every predicate
- [ ] Production waits use `wait_for` + a log line, not bare `wait`
- [ ] Timeouts use `steady_clock`, never `system_clock`
