# 17 - Iterator invalidation, and libstdc++ debug mode

**Goal:** learn the invalidation rules, see a stale iterator in the debugger,
and turn on the checked standard library that catches these automatically.

---

## The rules

| Container | Insert | Erase |
|---|---|---|
| `vector`, `string` | **all** iterators/references if capacity grows; otherwise those at/after the point | those at/after the erased element |
| `deque` | **all iterators**; references survive a push at either end | middle: all. Ends: only that element |
| `list`, `forward_list` | nothing | only the erased element |
| `map`, `set`, `multimap`, `multiset` | nothing | only the erased element |
| `unordered_*` | **all iterators** if a rehash happens; **references survive** | only that element |

Two distinctions people miss constantly:

1. **Iterators and references are invalidated separately.** `deque::push_back`
   kills iterators but not references. `unordered_map` rehash kills iterators
   but not references.
2. **`reserve()` is the vector escape hatch.** If you reserve enough up front,
   `push_back` never reallocates and nothing is invalidated. That is a
   contract you must then maintain.

---

## Exercise A - watch an iterator go stale

1. Breakpoints on both marked lines in `bug_push_back_invalidates`.
2. WATCH:
   ```
   tasks.size()
   tasks.capacity()
   tasks.data()
   &*it
   tasks.data() == &*it
   it->id
   ```
3. `F5` to the first stop. `tasks.data() == &*it` is **true**.
4. `F5` to the second, after the reallocating `push_back`.
   `tasks.data()` has changed. `&*it` has not. The comparison is now **false**
   and `it->id` reads freed memory.

**That boolean watch expression -`container.data() == &*it`- is the fastest
manual check for vector iterator validity there is.** Keep it in your toolkit.

---

## Exercise B - the erase-during-iteration bug

1. Breakpoint on `if (it->done) {` in `bug_erase_during_iteration`.
2. Condition: `it->done`
3. WATCH:
   ```
   it->id
   it - tasks.begin()
   tasks.size()
   ```
4. `F5` through each hit and watch the index jump.

The output shows task 3 survived. Here is why: tasks 2 and 3 are adjacent and
both `done`. Erasing 2 shifts 3 into 2's slot; `++it` then moves past it.

The same loop can also run past `end()` entirely if the last element is
erased, which is a straight-up buffer overrun.

### The three fixes, in order of preference

```cpp
// C++20 - best
std::erase_if(tasks, [](const Task& t){ return t.done; });

// C++11..17 - the erase-remove idiom. One pass, O(n).
tasks.erase(std::remove_if(tasks.begin(), tasks.end(),
                           [](const Task& t){ return t.done; }),
            tasks.end());

// manual - when you need to do something else per element
for (auto it = tasks.begin(); it != tasks.end(); ) {
    if (it->done) it = tasks.erase(it);   // reassign from the return value
    else          ++it;
}
```

Note what is **missing from that loop header**: no `++it`. That is the tell
that you are doing it right.

> **A range-based `for` cannot be fixed.** It hides the iterator, so you
> cannot reassign it. If you need to erase, you must write the explicit loop
> or use `erase_if`.

### The old `erase(it++)` idiom

```cpp
cache.erase(it++);     // correct for map/set/list, WRONG for vector
```

`it++` returns a copy of the old position and advances `it` first, so the
advanced iterator is still valid after the node is removed. For `vector` the
shift invalidates everything after the point anyway, so it is wrong there.
You will see this in older code; prefer `it = c.erase(it)` which works for
everything.

---

## Exercise C - turn on the checked standard library

This is the payoff. Rebuild with `-D_GLIBCXX_DEBUG`:

```bash
cmake --build build --target 17_iterator_invalidation_dbg
./build/bin/17_iterator_invalidation_dbg
```

In VS Code: *Terminal -> Run Task -> `build checked-STL (example 17)`*, then
use the **"C++: Debug example by name (prompt)"** launch configuration and
type `17_iterator_invalidation_dbg`. The program `abort()`s on the error, so
the debugger stops you there with the full stack.

Or by hand:

```bash
g++ -std=c++17 -g -O0 -D_GLIBCXX_DEBUG \
    examples/17_iterator_invalidation/main.cpp -o /tmp/iter_dbg && /tmp/iter_dbg
```

Instead of silently wrong output, you get:

```
/usr/include/c++/8/debug/safe_iterator.h:270:
Error: attempt to dereference a singular iterator.

Objects involved in the operation:
    iterator "this" @ 0x0x7ffe0117d3e0 {
      type = __gnu_debug::_Safe_iterator<__gnu_cxx::__normal_iterator<
             Task*, std::__cxx1998::vector<Task, std::allocator<Task> > >,
             std::__debug::vector<Task, std::allocator<Task> > >
             (mutable iterator);
      state = singular;
      references sequence with type
             'std::__debug::vector<Task, std::allocator<Task> >' @ 0x0x7ffe0117d410
    }
Aborted (core dumped)
```

An English sentence naming the exact problem. And because it `abort()`s,
pressing `F5` in VS Code stops you **right there** with the full call stack.

### What `_GLIBCXX_DEBUG` checks

- dereferencing invalid, singular or past-the-end iterators
- mixing iterators from different containers
- out-of-range `operator[]` on `vector`, `string`, `deque`
- invalid ranges passed to algorithms (`last` before `first`)
- comparator requirements for `sort` (it checks strict weak ordering!)
- erasing with an iterator that does not belong to the container

### The costs, stated honestly

1. **Slow.** 2-10x on container-heavy code. Debug builds and tests only.
2. **ABI-incompatible.** `std::vector` becomes `std::__debug::vector`. Every
   translation unit and every library you link **must** use the same setting
   or you get link errors or, worse, silent corruption. In practice: either
   your whole project uses it or none of it does.
3. A lighter option is `-D_GLIBCXX_ASSERTIONS`, which only adds bounds checks
   to `operator[]` and friends. It is **ABI-compatible** and cheap enough that
   several distributions enable it for all packages. If you take one thing
   from this page, make it this flag.

```bash
g++ -O2 -D_GLIBCXX_ASSERTIONS   # cheap, safe, ABI-compatible. Use in release.
g++ -O0 -D_GLIBCXX_DEBUG        # thorough, slow, ABI-breaking. Use in tests.
```

---

## Exercise D - the unordered_map rehash

1. Breakpoint before the filler loop in `bug_unordered_rehash`.
2. WATCH:
   ```
   um.size()
   um.bucket_count()
   um.load_factor()
   um.max_load_factor()
   ```
3. Step and watch `bucket_count` jump (13 -> 29 -> 59 ...) when
   `load_factor` exceeds `max_load_factor` (1.0 by default).

At each jump, every iterator died. Every **reference** survived - `unordered_*`
containers are node-based, so the elements themselves never move.

This asymmetry is exploitable: if you need a stable handle into an
`unordered_map`, keep a `T&` or a pointer to the mapped value, not an
iterator.

---

## Exercise E - ASan on an invalidated iterator

```bash
cmake --build build --target 17_iterator_invalidation_san
./build/bin/17_iterator_invalidation_san
```

```
ERROR: AddressSanitizer: heap-use-after-free on address 0x60300000e018
READ of size 4 at ... in bug_push_back_invalidates() main.cpp:92
freed by thread T0 here:
    #1 std::vector<Task>::push_back(...)       <-- the reallocation
previously allocated by thread T0 here:
    #1 std::vector<Task>::reserve(...)
```

The "freed by" stack points straight at `push_back`. Once you learn to read
that, "use-after-free whose free stack is inside a container method" instantly
means *invalidation*, not a double-delete.

---

## Checklist

- [ ] Never modify a container while a range-based `for` is iterating it
- [ ] `it = c.erase(it)`, never bare `c.erase(it)` followed by `++it`
- [ ] `std::erase_if` / erase-remove instead of manual loops where possible
- [ ] Store **indices** into a `vector`, not iterators or references, if the
      vector can grow
- [ ] `reserve()` up front when you know the size, and document that code
      depends on it
- [ ] `-D_GLIBCXX_ASSERTIONS` in every build; `-D_GLIBCXX_DEBUG` in tests
