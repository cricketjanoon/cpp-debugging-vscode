# 21 - Exceptions: catching them where they are thrown

**Goal:** stop debugging exceptions from inside the `catch` block, where all
the useful information has already been destroyed.

---

## The core problem

```cpp
try {
    deep_call_chain();
} catch (const std::exception& e) {
    // <-- breakpoint here is almost useless
}
```

When this `catch` runs, the stack has been **unwound**. Every frame between
the `throw` and here has been destroyed. The input that caused it, the loop
index, the file being read - all gone. You have `e.what()` and nothing else.

---

## The fix: break on throw

### In the VS Code UI

1. Start a debug session (the checkboxes only appear once a C++ session has
   started).
2. In the **BREAKPOINTS** panel, tick:
   ```
   [x] C++: on throw
   [ ] C++: on catch
   ```
3. Restart (`Ctrl+Shift+F5`).

Execution now stops **at the `throw` statement**, with every frame alive.

### In the DEBUG CONSOLE

```
-exec catch throw                     # stop at every throw
-exec catch throw ParseError          # only this type (GDB 7.10+)
-exec catch rethrow                   # stop at rethrows
-exec catch catch                     # stop when a handler is entered
-exec info catch                      # what is in scope here
-exec break __cxa_throw               # the low-level equivalent, always works
```

---

## Exercise A - the difference, side by side

### First, the useless way

1. Breakpoint on the `std::cout << "  caught ParseError: "` line in `main`.
2. `F5`. Look at CALL STACK: just `main`. Look at VARIABLES: just `e` and the
   locals of `main`. You cannot see which key failed, or which line, except
   through what the exception type happened to carry.

### Now, the useful way

1. Remove that breakpoint. Tick **C++: on throw**.
2. Restart.
3. You stop inside `parse_int`, and the CALL STACK reads:
   ```
   parse_int(std::string const&, std::string const&, unsigned long)   main.cpp:84
   build_settings(std::map<...> const&, unsigned long&)               main.cpp:106
   load_config(std::string const&)                                    main.cpp:119
   main()                                                             main.cpp:182
   ```
4. Click each frame:
   - `parse_int`: `key = "worker_threads"`, `value = "eight"`, `line_number = 3`
   - `build_settings`: the whole `raw` map, `current_line`
   - `load_config`: `profile = "broken"`

**Everything you wanted to know, available by clicking.** No logging, no
rebuild, no reproduction script.

---

## Exercise B - watch unwinding run destructors

1. Keep "on throw" ticked.
2. `F5` until you stop in `demonstrate_unwinding`.
3. Look at the console output as you press `F5` again:

```
    acquire outer-lock
    acquire inner-file
    acquire heap-buffer
    release heap-buffer   (ran during unwinding)
    release inner-file    (ran during unwinding)
    release outer-lock    (ran during unwinding)
    caught: something went wrong deep inside
```

Destructors run in reverse order of construction, for every frame the
unwinder passes through. **That is what makes RAII exception-safe**, and it
is why the commented-out `new Guard("leaked")` line would leak: raw pointers
have no destructor to run.

> **The practical consequence:** any function that can throw must not own a
> raw resource across the throw. Either there are no raw resources, or there
> is no exception safety. There is no third option.

---

## Exercise C - filter by exception type

Stopping at *every* throw is painful in code that uses exceptions for control
flow (and plenty of libraries do - `std::stoi` throws internally here).

```
-exec catch throw ParseError
```

Or use a condition on the catchpoint:

```
-exec catch throw
-exec info breakpoints          # find the catchpoint's number, say 2
-exec condition 2 $_streq((char*)$_exception_type, "ParseError")
```

Simpler in practice: breakpoint the **constructor of your exception type**.

```
-exec break ParseError::ParseError
```

This is often the best approach in a large codebase, because it ignores every
library exception and stops only on yours.

---

## Exercise D - nested exceptions

Output:

```
    -> while opening database 'orders'
      -> while reading segment 42
        -> disk read failed: EIO
```

`std::throw_with_nested` + `std::rethrow_if_nested` preserve the whole chain
of context as the exception travels up. Each layer adds what it knows without
discarding what the layer below knew.

This is the answer to "my error message says 'EIO' and I have no idea what was
being read". Adopt it in any layered system.

```cpp
void layer_two() {
    try { layer_three(); }
    catch (...) { std::throw_with_nested(std::runtime_error("context here")); }
}
```

---

## The `std::terminate` cases - and how they look

These do **not** unwind, do **not** run destructors, and cannot be caught.

| Cause | What you see |
|---|---|
| Throw from a `noexcept` function | `terminate called after throwing...` + SIGABRT |
| Throw from a destructor during unwinding | same |
| Throw from a thread's entry function | same, process dies |
| Uncaught exception | `terminate called after throwing an instance of 'std::logic_error'` |
| Throw before/after `main` (static init) | same, often with no useful stack |

Under the debugger you get SIGABRT and **the stack is still intact** - which
is actually easier to debug than a caught exception. To stop earlier:

```
-exec break __cxa_throw
-exec break std::terminate
-exec break abort
```

Or install a terminate handler to get a message out:

```cpp
std::set_terminate([]{
    std::cerr << "TERMINATE\n";
    if (auto p = std::current_exception()) {
        try { std::rethrow_exception(p); }
        catch (const std::exception& e) { std::cerr << e.what() << '\n'; }
    }
    std::abort();
});
```

### Thread entry points need a catch-all

```cpp
std::thread([&]{
    try { do_work(); }
    catch (const std::exception& e) { log_fatal(e.what()); }
    catch (...)                      { log_fatal("unknown exception"); }
});
```

Without this, one exception in one worker kills the whole process with no
diagnostic. This is a real production outage pattern.

---

## Exercise E - catch ordering

```cpp
try { ... }
catch (const std::exception& e) { }   // catches EVERYTHING
catch (const ParseError& e)     { }   // NEVER REACHED
```

Handlers are tried **in source order**, not by best match. Base classes must
come **last**.

GCC warns: `-Wexceptions` ("exception of type ... will be caught by earlier
handler"). It is in `-Wall`. Do not ignore it.

Correct order: most derived -> least derived -> `catch (...)`.

---

## Designing exceptions for debuggability

The catch block only sees what the exception carries. Put the context *in the
exception*:

```cpp
class ParseError : public ConfigError {
public:
    ParseError(std::string key, std::string value, std::size_t line);
    const std::string& key() const;
    std::size_t        line() const;
};
```

Rules worth following:

1. **Derive from `std::runtime_error` or `std::logic_error`**, so a generic
   `catch (const std::exception&)` always works.
2. **Carry structured data, not just a string.** `e.line()` is usable by
   code; parsing it out of `e.what()` is not.
3. **Build `what()` once in the constructor.** `what()` is `noexcept` and must
   not allocate.
4. **Catch by `const&`**, always. Catching by value slices (example 18) and
   loses the derived type.
5. **Never throw from a destructor.** Mark destructors `noexcept` (they are by
   default) and swallow errors inside them, or provide an explicit `close()`
   that can throw.

---

## Quick reference

| Goal | How |
|---|---|
| Stop where it is thrown | tick **C++: on throw**, or `-exec catch throw` |
| Stop only for my type | `-exec catch throw MyError`, or break on its constructor |
| Stop where it is caught | tick **C++: on catch**, or `-exec catch catch` |
| Stop on `terminate` | `-exec break std::terminate` or `break abort` |
| See the exception in flight | `-exec p $_exception` (GDB 10+) |
| Low-level, always works | `-exec break __cxa_throw` |
