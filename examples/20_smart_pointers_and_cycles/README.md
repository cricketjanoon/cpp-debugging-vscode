# 20 - Smart pointers: ownership, reference counts, and cycles

**Goal:** read `use_count` in the debugger, recognise a `shared_ptr` cycle by
its signature, and know the five classic misuses.

---

## The three pointers, in one table

| | Owns? | Size | Cost | Use when |
|---|---|---|---|---|
| `unique_ptr<T>` | yes, exactly one | 8 bytes | **zero** | **default choice** |
| `shared_ptr<T>` | yes, shared | 16 bytes | atomic inc/dec + a control-block allocation | ownership genuinely shared and lifetimes unpredictable |
| `weak_ptr<T>` | no | 16 bytes | must `lock()` | observing, and **breaking cycles** |
| `T*` / `T&` | no | 8 bytes | zero | a non-owning parameter or local observer |

> **`shared_ptr` is not "the safe one". It is the one that expresses shared
> ownership.** Reaching for it by default gives you atomic traffic you do not
> need and makes lifetimes impossible to reason about. `unique_ptr` is the
> default; you upgrade to `shared_ptr` when you can name the second owner.

---

## Exercise A - `unique_ptr` is just a pointer

1. Breakpoints on both marked lines in `case_unique_ptr`.
2. VARIABLES shows:
   ```
   a  std::unique_ptr<Node> = {get() = 0x41eeb0}
   b  std::unique_ptr<Node> = {get() = 0x0}
   ```
3. Step over `b = std::move(a);`
   ```
   a  = {get() = 0x0}        <- source nulled
   b  = {get() = 0x41eeb0}   <- same address, moved
   ```

Nothing was allocated, copied, or counted. The raw pointer moved and the
source was set to null. `sizeof(unique_ptr<T>) == sizeof(T*)`.

In the DEBUG CONSOLE:
```
-exec p a
-exec p a.get()
-exec p *b
-exec p b->name
```

---

## Exercise B - watch `use_count`

1. Breakpoint on the marked line in `case_shared_count`.
2. WATCH:
   ```
   p1.use_count()
   w.use_count()
   w.expired()
   p1
   ```

The pretty-printer shows it directly:

```
p1 = std::shared_ptr<Node> (use count 3, weak count 2) = {get() = 0x41ef10}
```

Read `weak count 2` as "1 weak_ptr, plus 1 because any live shared_ptr counts
as a weak reference too".

### Facts the counts teach you

- **Copying** a `shared_ptr` increments. **Moving** does not - it transfers.
  That is why `std::move` on a `shared_ptr` is measurably faster in hot code.
- A **`weak_ptr` does not affect `use_count`.** It affects `weak_count`.
- The **object** is destroyed when `use_count` hits 0. The **control block** is
  freed when `weak_count` also hits 0.
- With `make_shared` the object and the control block are a **single
  allocation**, so a surviving `weak_ptr` keeps the object's *memory* (though
  not the object) alive. For a large object with long-lived `weak_ptr`
  observers, `shared_ptr<T>(new T)` can actually be preferable.

---

## Exercise C - the cycle

This is the headline bug.

1. Breakpoints on both marked lines in `case_cycle`.
2. At the first, WATCH:
   ```
   parent.use_count()               -> 2
   child.use_count()                -> 2
   parent->children[0].use_count()  -> 2
   child->parent.use_count()        -> 2
   ```
3. `F5` to the second breakpoint - after the scope ended.
4. **The console shows no `~Node` messages.** `g_live_nodes` is still 2.

### The arithmetic

```
   parent (local)  --+
                     +--> Node A  use_count = 2
   child->parent   --+

   child (local)   --+
                     +--> Node B  use_count = 2
   A->children[0]  --+
```

Both locals go out of scope. Each count drops 2 -> 1. Neither reaches 0.
Node A is kept alive by Node B, and Node B by Node A. Nothing outside can
reach either, and nothing will ever free them.

### The signature to recognise

> **`use_count` that never drops to zero, with the object unreachable from
> any scope, is a cycle.** If you see a destructor that "should have run"
> and did not, go looking for a `shared_ptr` that points backwards or
> sideways.

Structures where this happens: parent/child trees with parent links, doubly
linked lists, observer registrations, graphs, callbacks that capture
`shared_from_this()`, and any cache that holds `shared_ptr` to things that
hold `shared_ptr` to the cache.

### What the tools say

```bash
valgrind --leak-check=full --show-leak-kinds=all ./build/bin/20_smart_pointers_and_cycles
```

```
80 bytes in 2 blocks are definitely lost in loss record 4 of 6
   at 0x...: operator new(unsigned long)
   by 0x...: std::make_shared<Node, char const (&)[13]>(...)
   by 0x...: case_cycle() (main.cpp:148)
```

It tells you **where it was allocated** - and nothing about *why* it was not
freed. No memory tool detects cycles; they have no notion of reachability
graphs the way a garbage collector does. **Recognising the shape is your
job**, and reading `use_count` is how you confirm it.

---

## Exercise D - the fix

`GoodNode` uses `std::weak_ptr<GoodNode> parent;`.

1. Breakpoint on the marked line in `case_cycle_fixed`.
2. WATCH:
   ```
   parent.use_count()          -> 1    (only the local)
   child.use_count()           -> 2    (local + parent's children vector)
   child->parent.use_count()   -> 1
   child->parent.expired()     -> false
   ```
3. `F5`. Both destructors run. `g_live_nodes` returns to 0.

### Using a `weak_ptr`

```cpp
if (auto p = child->parent.lock()) {
    // p is a shared_ptr; the object is guaranteed alive inside this block
    use(p->name);
} else {
    // the parent is gone
}
```

`lock()` is atomic: it either gives you a valid `shared_ptr` or an empty one.
You cannot have the object die between the check and the use. Never write
`if (!w.expired()) use(*w.lock());` - that is a race.

### The design rule

> **Ownership edges are `shared_ptr`. Back-edges and observer edges are
> `weak_ptr` or raw pointers.** Draw the graph. If you can walk from a node
> back to itself following only `shared_ptr`, you have a leak.

---

## Exercise E - the five classic mistakes

### 1. Two control blocks for one object

```cpp
Node* raw = new Node("x");
std::shared_ptr<Node> s1(raw);
std::shared_ptr<Node> s2(raw);     // SECOND control block -> double free
```

Each `shared_ptr` thinks it is the only owner. Both delete.

**Always `std::make_shared<T>(args...)`.** It is also faster (one allocation
instead of two) and exception-safe. If you must adopt a raw pointer, do it
exactly once and immediately.

Uncomment the `s2` line to see ASan report the double free.

### 2. `shared_ptr` to a stack object

```cpp
Node local("x");
std::shared_ptr<Node> bad(&local);    // will call delete on a stack address
```

ASan: `attempting free on address which was not malloc()-ed`.

### 3. `.get()` outliving the owner

```cpp
Node* escaped;
{ auto sp = std::make_shared<Node>("x"); escaped = sp.get(); }
// escaped is dangling
```

`.get()` is the exit door from safety. Use it only to pass to a function that
does not retain the pointer. If a C API stores the pointer, you must keep the
`shared_ptr` alive yourself for exactly as long.

### 4. Passing `shared_ptr` by value

```cpp
void f(std::shared_ptr<Node> p);          // atomic inc + dec, every call
void f(const std::shared_ptr<Node>& p);   // free
void f(Node& n);                          // best: states you do not own it
void f(Node* n);                          // if it may be null
```

The last two are the right answer most of the time. **A function that does
not participate in ownership should not take an owning type.** This shows up
clearly in profiles as atomic contention in multithreaded code.

### 5. `enable_shared_from_this` misuse

```cpp
class Session : public std::enable_shared_from_this<Session> {
    void start() {
        auto self = shared_from_this();     // OK only if a shared_ptr
                                            // already owns this object
        io.async_read([self](...) { ... }); // keeps `this` alive - good
    }
};
```

Calling `shared_from_this()` on an object not owned by a `shared_ptr` throws
`std::bad_weak_ptr`. And a lambda capturing `self` by value and stored on the
object creates... a cycle. The async-callback cycle is the most common real
one in network code.

---

## Exercise F - custom deleters

A `unique_ptr` is RAII for *anything*, not just memory:

```cpp
auto closer = [](std::FILE* f) { if (f) std::fclose(f); };
std::unique_ptr<std::FILE, decltype(closer)> fp(std::fopen(path, "r"), closer);
```

The deleter type is part of `unique_ptr`'s type, so there is **no runtime
overhead** - but `sizeof` grows if the deleter has state.

`shared_ptr` type-erases its deleter into the control block, so
`shared_ptr<T>` is always the same type regardless of deleter. That costs an
indirect call but lets you store different deleters in one container.

Use this for file descriptors, sockets, mutex locks, OpenGL handles, database
connections - anything with a paired acquire/release. **Any time you see a
`close()`/`free()`/`release()` that must be called on every path, write a
one-line RAII wrapper instead.**

---

## Debugging smart pointers: the quick reference

```
-exec p sp                     # pretty-printed with use count
-exec p sp.use_count()
-exec p sp.get()
-exec p *sp
-exec p sp.unique()            # use_count() == 1
-exec p wp.expired()
-exec p wp.use_count()
-exec p up.get()
-exec p /r sp                  # raw: see _M_ptr and _M_refcount
-exec p sp._M_refcount._M_pi._M_use_count
-exec p sp._M_refcount._M_pi._M_weak_count
```

A **watchpoint on the use count** is a powerful trick for "who is holding a
reference to this?":

```
-exec p &sp._M_refcount._M_pi->_M_use_count
-exec watch -l *(int*)<that address>
```

Now every increment and decrement stops the debugger with the call stack of
whoever did it. That is how you find the one stray copy keeping an object
alive.

---

## Checklist

- [ ] `unique_ptr` by default; `shared_ptr` only when you can name both owners
- [ ] `make_unique` / `make_shared`, never a bare `new` handed to a smart pointer
- [ ] Back-edges and observer edges are `weak_ptr`, never `shared_ptr`
- [ ] Functions that do not take ownership take `T&` or `const T&`
- [ ] `.get()` results never outlive the smart pointer
- [ ] Every resource with a paired acquire/release has an RAII wrapper
- [ ] A destructor that "should have run" and did not means: look for a cycle
