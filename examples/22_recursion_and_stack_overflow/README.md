# 22 - Recursion, deep stacks, and stack overflow

**Goal:** recognise a stack overflow instantly, navigate a 100,000-frame call
stack, and know the three ways to prevent it.

---

## The facts

```bash
ulimit -s            # your main thread's stack limit, in KB (usually 8192)
```

Each thread gets a fixed stack with a **guard page** at the end. Walking into
that page raises SIGSEGV. That is all a stack overflow is.

Run the program for your machine's numbers:

```
=== stack facts ===
  RLIMIT_STACK soft = 8192 KB  hard = -1 KB
  one frame of this shape costs about 48 bytes of stack
  a stack address right now: 0x7ffd3c2a9b4f
```

---

## Exercise A - make it crash and read the crash

Set `"args": ["--overflow"]` in your launch configuration (or use the
**C++: Debug example by name (prompt)** config and run from a terminal), then
`F5`.

```
Exception has occurred: SIGSEGV
Segmentation fault
```

Now diagnose it with the four-question checklist from example 07:

**1. Faulting address?**
```
-exec p $_siginfo._sifields._sigfault.si_addr
$1 = (void *) 0x7fffff7feff8
-exec p $sp
$2 = (void *) 0x7fffff7feff0
```
The faulting address is **just below the stack pointer**. That is the
signature. A null-pointer bug faults at `0x0`-ish; a stack overflow faults
*adjacent to `$sp`*.

**2. What does the stack look like?**
```
-exec bt 3
#0  recurse_small (depth=<error reading variable: Cannot access memory
                          at address 0x7fffff7feff8>) at main.cpp:84
#1  recurse_small (depth=262007) at main.cpp:97
#2  recurse_small (depth=262006) at main.cpp:97
(More stack frames follow...)
```

Note frame #0: GDB cannot even read `depth`, because the frame it would live
in is **past the end of the stack**. That is another tell.

**3. How deep?**
```
-exec bt -3                 # the LAST three frames - the bottom of the stack
#262007 recurse_small (depth=1) at main.cpp:97
#262008 recurse_small (depth=0) at main.cpp:97
#262009 main (argc=2, argv=0x7fffffffe0f8) at main.cpp:249
```

`bt -N` is the command people do not know and desperately need: it shows the
**oldest** frames, which is where the recursion actually started and what
arguments it started with.

**4. Confirm the arithmetic.**
```
-exec p 8388608 / 262009     # stack size / depth = 32 bytes per frame
```

That matches the frame size the program measured at startup. Diagnosis
complete: 8 MB of stack, 32 bytes per frame, 262,009 frames, guard page hit.

---

## Navigating a huge call stack

VS Code's CALL STACK panel shows the top frames and a "Load more stack frames"
link. For 262,000 frames, use the console instead:

```
-exec bt 20                 # first 20 (newest)
-exec bt -20                # last 20 (oldest) - usually what you want
-exec frame 200000          # jump to a specific depth
-exec frame                 # where am I?
-exec up 50                 # move 50 frames up
-exec down 50
-exec info frame            # this frame: size, saved registers, return addr
-exec bt -full 5            # with locals
-exec set backtrace limit 50   # stop printing after 50
```

### Finding where the parameters go wrong

The real value of `bt -N` is on *bounded* recursion that goes too deep. The
oldest frames show you the initial input. Combine with:

```
-exec frame 262008
-exec p depth
-exec info args
```

---

## Exercise B - frame size matters enormously

```bash
./build/bin/22_recursion_and_stack_overflow --overflow      # ~262,000 deep
./build/bin/22_recursion_and_stack_overflow --overflow-big  # ~2,000 deep
```

The only difference is `char scratch[4096]` in the second function.
**8 MB / 4 KB = 2048 frames.**

This is the mechanism behind a very common production surprise: a recursive
function that handled 10,000 levels fine in testing starts crashing after
someone adds a local buffer, or after the code is moved to a worker thread
with a smaller stack.

Measure your own frames:

```
-exec p $sp                 # in frame 0
-exec up
-exec p $sp                 # in frame 1 - the difference is the frame size
```

or use `info frame`, which prints the frame's extent directly.

---

## Exercise C - the realistic bug (case 3)

```cpp
for (const TreeNode& c : node.children)
    total += sum_tree_buggy(node, depth + 1);   // passes `node`, not `c`
```

A one-character typo. Infinite recursion on any node with children.

**This is what actually happens in practice** - not deliberate infinite
recursion, but a recursive step that fails to make progress.

### How to find it in 10 seconds

1. Crash with the overflow.
2. `-exec bt 3`
3. Look at the arguments:
   ```
   #0  sum_tree_buggy (node=..., depth=51234)
   #1  sum_tree_buggy (node=..., depth=51233)
   #2  sum_tree_buggy (node=..., depth=51232)
   ```
4. `-exec p &node` in frames 0, 1 and 2.

**The same address in every frame.** The recursion is not descending - it is
calling itself on the same object. Found.

> **The general technique: in a repeating stack, compare the arguments
> between adjacent frames.** If they are identical, the recursion makes no
> progress. If they change but never approach the base case, your base case
> is wrong.

A conditional breakpoint does the same job preventively:

```
-exec break main.cpp:140 if depth > 500
```

---

## The three fixes

### 1. Make it iterative (best)

```cpp
int sum_tree_iterative(const TreeNode& root) {
    int total = 0;
    std::vector<const TreeNode*> stack{ &root };
    while (!stack.empty()) {
        const TreeNode* n = stack.back();
        stack.pop_back();
        total += n->value;
        for (const TreeNode& c : n->children) stack.push_back(&c);
    }
    return total;
}
```

Benefits beyond safety:

- **The depth is a variable** (`stack.size()`) you can watch, log and bound.
- The "call stack" is a data structure you can **print in the debugger**.
- It uses the heap, which is gigabytes, not the stack, which is 8 MB.

Breakpoint inside the loop and watch `stack.size()` - that is your recursion
depth, visible as an ordinary number.

### 2. Bound the depth (mandatory for untrusted input)

```cpp
class DepthGuard {
public:
    DepthGuard(int& counter, int limit) : counter_(counter) {
        if (++counter_ > limit) { --counter_; throw std::runtime_error("too deep"); }
    }
    ~DepthGuard() { --counter_; }   // exception-safe: unwinding decrements
private:
    int& counter_;
};
```

The program demonstrates this: 5000 levels of `[` are **rejected**, not
crashed.

> **Any recursive parser fed by the network must have a depth limit.** Deeply
> nested JSON/XML/protobuf is a well-known denial-of-service technique, and
> "stack overflow" is not a recoverable error - you cannot catch SIGSEGV
> meaningfully, so the process dies.

### 3. Give the thread a bigger stack (last resort)

```bash
ulimit -s 65536                        # 64 MB for the main thread
```

```cpp
pthread_attr_t attr;
pthread_attr_init(&attr);
pthread_attr_setstacksize(&attr, 64 * 1024 * 1024);
pthread_create(&tid, &attr, fn, arg);
```

This moves the cliff; it does not remove it. Use it when you have a genuinely
deep but bounded algorithm, not to paper over unbounded recursion.

---

## Threads have smaller stacks - and this surprises people

```cpp
std::thread t([]{ deep_recursion(); });   // 8 MB by default on glibc
```

`std::thread` gives no way to set the stack size. If you need a specific size
you must use `pthread_create` directly, or restructure. Code that works on the
main thread can overflow in a worker, especially on platforms where the
default thread stack is smaller (512 KB on some embedded and Windows configs).

---

## Why `-O2` "fixes" some stack overflows

GCC can turn **tail recursion** into a loop (`-foptimize-sibling-calls`, on at
`-O2`). `return f(n+1);` with nothing after it becomes a jump, using no extra
stack at all.

So:

- `-O0` (your debug build): overflows at ~262,000
- `-O2` (your release build): runs forever without overflowing

**Never rely on this.** It is not guaranteed by the standard, it silently
stops applying if you add anything after the recursive call (even a
destructor), and it means your debug and release builds have different
fundamental limits. Treat it as an optimisation, not a contract.

---

## Detection tools

- **ASan** reports `stack-overflow` with a clear message instead of a bare
  SIGSEGV:
  ```
  ERROR: AddressSanitizer: stack-overflow on address 0x7ffc...
  ```
- **`-fstack-usage`** makes GCC emit a `.su` file per translation unit listing
  every function's frame size. Invaluable for embedded work and for auditing
  which functions are stack hogs:
  ```bash
  g++ -fstack-usage -c main.cpp && cat main.su
  ```
- **`-Wstack-usage=4096`** warns at compile time about any function using more
  than 4 KB of stack.
- **`-Wvla`** - variable-length arrays are a stack overflow waiting for the
  right input. Ban them.

---

## Checklist

- [ ] Every recursion that depends on input data has a depth limit
- [ ] No large local buffers in recursive functions (heap-allocate instead)
- [ ] No VLAs or `alloca` in anything that can be called deeply
- [ ] Prefer an explicit `std::vector` stack over recursion for tree/graph walks
- [ ] On a SIGSEGV, check `$sp` against the faulting address before anything else
- [ ] `bt -20` to see where the recursion *started*
- [ ] Compare arguments between adjacent frames to spot non-progressing recursion
