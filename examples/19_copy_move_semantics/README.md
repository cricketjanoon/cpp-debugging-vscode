# 19 - Copy and move semantics: tracing what really happens

**Goal:** answer "is this a copy or a move?" with evidence instead of
intuition, and recognise the three performance traps and one correctness trap
that this area produces.

---

## The technique: an instrumented type

The core idea of this example is reusable and worth internalising:

> When you cannot tell what the compiler is doing, **make the operations
> announce themselves**, then put breakpoints on them and read the call stack.

`Tracked` prints on every construction, copy, move, assignment and
destruction, with a serial number. Breakpoint the copy constructor, and the
CALL STACK names the exact line of *your* code that caused a copy.

Copy this class into any project where you suspect hidden copies. It takes
five minutes and ends the argument.

---

## Run it and read the output

```bash
./build/bin/19_copy_move_semantics
```

Walk through each case with the source side by side.

---

## Case 1 - parameter passing

| Call | What happens |
|---|---|
| `by_const_ref(a)` | **nothing** - a reference is bound |
| `by_value(a)` | **COPY ctor** |
| `by_value(std::move(a))` | **MOVE ctor** |
| `by_rvalue_ref(std::move(b))` | **nothing** - still just a reference! |

That last row catches everybody. `std::move` **does not move anything**. It is
a cast to `T&&`. The move only happens if something then *constructs or
assigns from* that rvalue. Binding an `&&` parameter moves nothing.

> **`std::move` is a request, not an action.** Read it as
> `static_cast<T&&>(x)`, which is literally what it is.

### Debug it

1. Breakpoint on the `Tracked(const Tracked& other)` body.
2. `F5`. Look at CALL STACK:
   ```
   Tracked::Tracked(Tracked const&)   main.cpp:72
   by_value(Tracked)                  <- the parameter being constructed
   main()                             main.cpp:201
   ```
   Frame 3 names the exact source line that cost you a 1 KB copy.

This is how you find the copies in a real codebase: instrument the type,
breakpoint the copy constructor, run the workload, read the stacks.

---

## Case 2 - returning values, and copy elision

```
-- Tracked t1 = make_by_value(): expect ONE ctor only
  [4] ctor         (made-locally)
```

One constructor. No copy. No move. The compiler built `local` **directly in
the caller's storage**.

- **RVO** (returning a temporary): mandatory since C++17.
- **NRVO** (returning a named local): optional but universally implemented.

### The anti-pattern

```cpp
return std::move(local);     // DON'T
```

This turns the return value into an rvalue, which **disables NRVO** and forces
an actual move where there would have been nothing at all. It is strictly
worse. GCC warns: `-Wpessimizing-move`, `-Wredundant-move`.

**Rule: never write `std::move` on a return statement** that returns a local
of the function's return type.

---

## Case 3 - vector growth, and the `noexcept` cliff

Three `push_back`s with no `reserve`:

```
[7] ctor  (v1)
[8] MOVE ctor (from [7])      <- push_back moving the temporary in
[9] ctor  (v2)
[10] MOVE ctor (from [9])
[11] MOVE ctor (from [8])     <- REALLOCATION moving v1 to the new buffer
...
```

Two things to notice:

1. `reserve(3)` up front removes all the reallocation moves.
2. The reallocation uses **move** - but only because `Tracked`'s move
   constructor is marked `noexcept`.

### The most important `noexcept` in C++

`std::vector` must provide the **strong exception guarantee** on reallocation:
if anything throws, the vector must be unchanged. If moving an element could
throw, a half-moved reallocation would be unrecoverable - so the vector
**copies instead**.

Prove it:

1. Delete `noexcept` from `Tracked`'s move constructor.
2. Rebuild and run.
3. Every `MOVE ctor` in case 3 becomes a `COPY ctor`.

A one-word change doubles the cost of growing every vector of your type, with
no warning and no error.

```
std::is_nothrow_move_constructible<T>::value
```

is the check. Put it in a `static_assert` for your performance-critical types:

```cpp
static_assert(std::is_nothrow_move_constructible_v<MyType>,
              "MyType must be nothrow-movable or vectors of it will copy");
```

---

## Case 4 - `emplace_back` vs `push_back`

```
push_back(Tracked("p"))   ->  ctor, then MOVE ctor      (2 operations)
emplace_back("e")         ->  ctor                       (1 operation)
```

`emplace_back` forwards its arguments and constructs the element **in place**
in the vector's storage. `push_back` constructs a temporary and then moves it.

Use `emplace_back` when you are constructing from arguments. Use `push_back`
when you already have an object (it is clearer, and equivalent).

> `emplace_back` is not universally better: it accepts *explicit* constructors,
> so `v.emplace_back(10)` on a `vector<std::vector<int>>` creates a vector of
> 10 elements, where `push_back(10)` would not compile. Clarity has value.

---

## Case 5 - the destructor that disables moves

```cpp
class SlowType {
    std::vector<char> data;
    ~SlowType() { /* logging */ }     // <-- this line costs you moves
};
```

Declaring **any** of the destructor, copy constructor, or copy assignment
**suppresses the implicit move constructor and move assignment**. The class
silently falls back to copying everywhere.

Output:

```
FastType: move ctor generated? 1   nothrow? 1
SlowType: move ctor generated? 1   nothrow? 0     <-- the tell
```

`is_move_constructible` is `true` for both, because **copy construction
satisfies move construction**. Only `is_nothrow_move_constructible` reveals the
difference. This is why the naive check misleads people.

### The fixes

```cpp
// best - Rule of Zero: delete the destructor you did not need
class FastType { std::vector<char> data; };

// if you genuinely need the destructor, restore the moves explicitly
class SlowType {
public:
    ~SlowType() { /* ... */ }
    SlowType(SlowType&&) noexcept            = default;
    SlowType& operator=(SlowType&&) noexcept = default;
    SlowType(const SlowType&)                = default;
    SlowType& operator=(const SlowType&)     = default;
};
```

**The Rule of Five restated:** declare all of them or none of them. "Some of
them" is where the bugs live.

---

## Case 6 - use-after-move

```
after move: src="" (size 0), dst="a long string ..."
```

### The actual rule

A moved-from object is in a **valid but unspecified state**. You may:

- destroy it
- assign a new value to it
- call any member with no precondition (`clear()`, `size()`, `empty()`)

You may **not** assume what its value is.

libstdc++ happens to leave moved-from `std::string` and `std::vector` empty.
**Do not rely on it.** Other implementations differ, and for your own types
"unspecified" means whatever your move constructor left behind.

### Catching use-after-move

1. **The compiler.** `clang-tidy` has `bugprone-use-after-move`, which is very
   good. GCC has nothing equivalent; run clang-tidy in CI even if you build
   with GCC.
2. **In the debugger.** Breakpoint after a `std::move` and inspect the source
   object. An empty string or a zero-size vector where you expected data is
   the signature.
3. **In your own types.** Add a `moved_from_` flag in debug builds (as
   `Tracked` does) and `assert(!moved_from_)` at the top of every member
   function. This catches it immediately and costs nothing in release.

---

## Finding hidden copies in a real codebase

The workflow, in order:

1. **Profile first.** `perf record ./prog && perf report`. If copy
   constructors and `memmove` are at the top, you have a copy problem.
2. **Instrument the hot type** with a `Tracked`-style counter, or just add a
   `static std::atomic<int> copies` incremented in the copy constructor.
3. **Breakpoint the copy constructor** and read the call stacks.
4. **Check the usual suspects:**
   - parameters taken by value that should be `const&`
   - range-for written `for (auto x : v)` instead of `for (const auto& x : v)`
   - lambdas capturing by `[=]` when `[&]` would do
   - `std::map` lookups returning `std::pair` by value
   - `substr()`, `operator+` on strings in a loop
   - missing `noexcept` on move constructors

Point 4's second bullet deserves emphasis: `for (auto x : big_vector)` copies
every element. Written `for (const auto& x : ...)` it copies nothing. This
single typo is responsible for an enormous amount of avoidable C++ slowness.

---

## Checklist

- [ ] Move constructors and move assignments are `noexcept`
- [ ] `static_assert(std::is_nothrow_move_constructible_v<T>)` on hot types
- [ ] Rule of Zero where possible; Rule of Five where not; never "some"
- [ ] No `std::move` on return statements
- [ ] `for (const auto& x : v)`, not `for (auto x : v)`
- [ ] Parameters: `const&` to observe, by value + `std::move` to sink
- [ ] `clang-tidy bugprone-use-after-move` in CI
