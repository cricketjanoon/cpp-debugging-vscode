# 08 - Object lifetime: stack frames, dangling references, moving vectors

**Goal:** see, with addresses on screen, what "the object no longer exists"
means - and recognise the four lifetime bugs that account for most of the
"it works on my machine" reports in C++.

---

## The one-sentence rule

> A pointer or reference is only valid while the object it names is alive.
> Nothing in C++ checks this for you.

Everything below is a different way of breaking that rule.

---

## Bug 1 - returning the address of a local

```cpp
const char* make_greeting_bad(const std::string& who) {
    char buffer[64];
    snprintf(buffer, sizeof buffer, "hello, %s!", who.c_str());
    return buffer;        // buffer dies HERE
}
```

The compiler already told you:

```
warning: address of local variable 'buffer' returned [-Wreturn-local-addr]
```

### Exercise

1. Breakpoint inside `make_greeting_bad`, on the `return buffer;` line.
   Note `&buffer` - something like `0x7ffd3c2a9ab0`.
2. Breakpoint in `main` on `std::cout << "immediately: " << g`.
   `g` holds that exact same address. The frame is gone; the address is not.
3. `F10` over the "immediately" line - it probably still prints
   `hello, world!`. **Nothing overwrote the bytes yet.**
4. `F10` over `stomp_the_stack()`.
5. `F10` over the "after stomp" line - now it prints `AAAAAAAA...` or garbage.

That is the entire character of stack-dangling bugs: *it works until some
unrelated function call happens to reuse the frame.* Adding a log line "causes"
the bug; removing it "fixes" it. Neither is true.

### Fix

Return by value. `std::string` owns its data; copy elision and move semantics
make this free in practice.

---

## Bug 2 - a reference into a vector that grew

This is the one that will actually bite you in modern C++.

### Exercise

1. Breakpoints on both marked lines in `bug_vector_reallocation`.
2. Add to WATCH:
   ```
   nodes.size()
   nodes.capacity()
   nodes.data()
   &first
   nodes.data() == &first
   first.label
   ```
3. `F5` to the first breakpoint. `nodes.data() == &first` is **true**.
4. `F5` to the second. `nodes.data()` has a **different address**.
   `&first` is unchanged. The comparison is now **false**.
5. Expand `first`. It will often still show `"alpha"` - stale bytes in a freed
   block.

### What actually happened

`reserve(4)` gave capacity 4. The fifth `push_back` had to:

1. allocate a bigger block (capacity usually doubles -> 8),
2. move-construct all 4 existing elements into it,
3. destroy the originals,
4. free the old block.

Every pointer, reference, and iterator into the old block died in step 4.

### The invalidation rules worth memorising

| Container | What invalidates references |
|---|---|
| `vector` | any growth past `capacity()`; `insert`/`erase` from that point on |
| `deque` | `insert`/`erase` in the middle; push at either end invalidates *iterators* but not references |
| `list`, `forward_list` | only erasing that element |
| `map`, `set` | only erasing that element |
| `unordered_map`, `unordered_set` | rehash invalidates **iterators**; references to elements survive |

`list`, `map` and `unordered_map` give stable references. `vector` does not.
If you must hold on to something from a `vector`, hold an **index**, not a
reference.

### Catch it automatically

```bash
./build/bin/08_stack_vs_heap_lifetime_san
```

ASan reports `heap-use-after-free` with the allocation and free stacks - the
free stack points straight at the `push_back` that reallocated.

Or add `-D_GLIBCXX_DEBUG` (example 17) and libstdc++ will abort with
"attempt to dereference a past-the-end iterator"-class messages.

---

## Bug 3 - a pointer into a temporary

```cpp
const char* path = build_path("/var/log", "app.log").c_str();
```

The temporary `std::string` returned by `build_path` is destroyed **at the
semicolon**. `path` points into its freed buffer on the very next line.

### Exercise

Breakpoint on `std::cout << "path = "`. In the DEBUG CONSOLE:

```
-exec p path
-exec x/s path
```

Sometimes you get the right text (nothing reused the block yet), sometimes
garbage. Run it under the sanitized build and it is diagnosed instantly.

**Rule:** never let a raw `const char*` outlive the expression that produced
it. Either bind the string to a named variable, or pass `std::string` /
`std::string_view` around and only call `.c_str()` at the final C API call.

---

## Bug 4 - a lambda capturing a dead local by reference

```cpp
std::function<int()> make_counter_bad() {
    int count = 0;
    return [&]() { return ++count; };   // count dies when we return
}
```

`[&]` captures by reference. The lambda stores a pointer to `count`, which
lives in a frame that ceases to exist.

### Exercise

Breakpoint in `bug_lambda_capture`, step over each call with `F10`. The values
jump around and change after `stomp_the_stack()` runs.

### The capture rule

- `[&]` - only for lambdas that are **called before the enclosing scope ends**
  (`std::sort` comparators, `for_each`, immediately-invoked).
- `[=]` or explicit `[x]` - for anything **stored, queued, or passed to
  another thread**.
- Capturing `this` is capturing a raw pointer. A lambda that captures `this`
  and outlives the object is the same bug wearing a suit.

---

## How a senior engineer avoids all four

1. **Return by value.** Moves make it cheap; copy elision often makes it free.
2. **Own, don't observe** - `std::string` not `const char*`, `std::vector<T>`
   not `T*`, `unique_ptr<T>` not `T*`.
3. **Hold indices into vectors, not references.**
4. **If a type's name contains `view`, `span`, `ref`, or `*`, it does not own
   anything** - `std::string_view`, `std::span`, raw pointers, iterators.
   Ask "what keeps the real object alive?" every single time.
5. **Run tests under ASan.** Stack-use-after-return needs
   `ASAN_OPTIONS=detect_stack_use_after_return=1`, which the sanitized launch
   config already sets.
