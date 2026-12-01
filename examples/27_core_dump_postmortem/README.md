# 27 - Post-mortem debugging: core dumps

**Goal:** debug a crash that already happened, on a machine you were not
watching, from a file.

This is the technique that turns "it crashed at 3am on a customer's server"
from unsolvable into routine.

---

## Step 1: enable core dumps

Your system is probably not writing them. Check:

```bash
ulimit -c                                 # 0 means "no cores"
cat /proc/sys/kernel/core_pattern
```

On this machine `core_pattern` begins with `|`, which means cores are **piped
to systemd-coredump** rather than written as files. That changes how you
retrieve them - see Step 3b.

```bash
ulimit -c unlimited        # for this shell and everything it starts
```

To get plain `core` files in the current directory instead (needs root):

```bash
sudo sysctl -w kernel.core_pattern='core.%e.%p'
```

| Code | Meaning |
|---|---|
| `%e` | executable name |
| `%p` | PID |
| `%t` | timestamp |
| `%s` | signal number |
| `%h` | hostname |
| `%u` | UID |

Make it permanent in `/etc/sysctl.d/50-coredump.conf`.

---

## Step 2: crash the program

```bash
cd examples/27_core_dump_postmortem
ulimit -c unlimited
../../build/bin/27_core_dump_postmortem segv
```

```
RLIMIT_CORE soft=0 hard=-1
after raising: soft=-1
PID = 51204

crash mode: segv

Segmentation fault (core dumped)
```

The `(core dumped)` is what you want to see.

> Note the program **raises its own `RLIMIT_CORE`** at startup. Do this in
> every service you write - it means you get a core even when the operator
> forgot to set `ulimit`.

---

## Step 3a: open the core (plain file)

```bash
gdb ./build/bin/27_core_dump_postmortem ./core.27_core_dump_postmortem.51204
```

Or in VS Code - the launch config is already written for you:

1. Copy or rename the core file to
   `examples/27_core_dump_postmortem/core`
2. `Ctrl+Shift+D` -> **"C++: Post-mortem (open core dump)"** -> `F5`

You land directly on the crashing line, with the full CALL STACK and VARIABLES
panels populated. There is no "run" or "continue" - the program is already
dead - but everything else works exactly as in a live session.

The config, for reference:

```json
{
  "name": "C++: Post-mortem (open core dump)",
  "type": "cppdbg",
  "request": "launch",
  "program": "${workspaceFolder}/build/bin/27_core_dump_postmortem",
  "coreDumpPath": "${workspaceFolder}/examples/27_core_dump_postmortem/core",
  "MIMode": "gdb"
}
```

## Step 3b: open the core (systemd-coredump)

On RHEL/Fedora/recent Ubuntu, this is your path:

```bash
coredumpctl list                      # every recent core on the system
coredumpctl info 51204                # summary: signal, stack, build id
coredumpctl debug 51204               # launches gdb with the right binary
coredumpctl dump 51204 -o ./core      # extract it as a file for VS Code
```

`coredumpctl dump ... -o ./core` is how you get a file that the VS Code
launch config can open.

---

## Step 4: the post-mortem checklist

Work down this list every time. It takes two minutes.

### 1. What killed it?

```
-exec p $_siginfo.si_signo
-exec p $_siginfo.si_code
-exec p $_siginfo._sifields._sigfault.si_addr
```

Or GDB tells you on load:

```
Program terminated with signal SIGSEGV, Segmentation fault.
#0  0x... in apply_discount (order=..., pct=10) at main.cpp:96
```

### 2. Where?

```
-exec bt
-exec bt full          # with every frame's locals
-exec frame 1
-exec info locals
-exec info args
```

```
#0  apply_discount (order=..., pct=10) at main.cpp:96
#1  process_order (id=99999, discount_pct=10) at main.cpp:116
#2  crash_segv () at main.cpp:125
#3  main (argc=2, argv=0x7ffd...) at main.cpp:180
```

### 3. Which pointer?

```
-exec frame 1
-exec p o
$1 = (Order *) 0x0
-exec p id
$2 = 99999
```

**Found it.** `find_order(99999)` returned null and `process_order` did not
check. Frame 1's arguments tell you the input that caused it.

### 4. What was the application doing?

This is where a core dump beats a stack trace from a crash reporter: **all
your global state is there**.

```
-exec p g_ctx
-exec p g_ctx.build_version
-exec p g_ctx.config_path
-exec p g_ctx.orders_processed
-exec p g_ctx.counters
-exec p g_ctx.recent_orders
-exec p g_ctx.recent_orders.size()
-exec p g_ctx.recent_orders[0]
```

```
$3 = "2.7.1-rc3+gitabc123"       <- exactly which build crashed
$5 = 2                           <- it had processed 2 orders
$6 = std::map with 2 elements = {["processed"] = 2, ["received"] = 3}
```

### 5. The breadcrumbs

```
-exec p g_breadcrumb_index
$4 = 10
-exec p g_breadcrumbs[5]
$5 = "find_order id=1002 in 3 orders", '\000' <repeats 97 times>
-exec p g_breadcrumbs[6]
$6 = "apply_discount order=1002 pct=5.0", '\000' <repeats 94 times>
-exec p g_breadcrumbs
```

Index 10 means ten events were recorded; entries `0..9` of the 16-slot ring
hold them, oldest first. (For a ring that has wrapped, the oldest entry is at
`g_breadcrumb_index % 16`.)

Tidy the output with:
```
-exec set print null-stop on
-exec p g_breadcrumbs
```
`null-stop` makes GDB stop printing a char array at the first NUL instead of
showing `'\000' <repeats 97 times>` after every entry.

A **log of the last 16 significant actions**, embedded in the crash.

> **Adopt this pattern.** A fixed-size ring buffer of `char[128]` strings in a
> global costs nothing at runtime, needs no I/O, cannot fail, and appears in
> every core dump. It is the cheapest high-value debugging investment you can
> make in a service. Add the thread name and a timestamp and it is even better.

### 6. All the threads

```
-exec info threads
-exec thread apply all bt
```

Even though only one thread crashed, the others' stacks tell you what the
system was doing at that moment - often the real context.

---

## Exercise - the other crash modes

```bash
./build/bin/27_core_dump_postmortem abort    # uncaught exception -> SIGABRT
./build/bin/27_core_dump_postmortem fpe      # integer divide by zero -> SIGFPE
./build/bin/27_core_dump_postmortem smash    # stack protector -> SIGABRT
```

Each produces a different-looking core. Learn to recognise them:

| Top of stack | Means |
|---|---|
| your function, bad pointer in args | plain null/wild dereference |
| `abort`, `__GI_raise`, `std::terminate`, `__cxa_throw` | uncaught exception |
| `abort`, `__fortify_fail`, `__stack_chk_fail` | **stack smashing** - a buffer overflow reached the canary |
| `abort`, `malloc_printerr`, `_int_free` | **heap corruption** - an overflow or double free elsewhere |
| `__lll_lock_wait` in several threads | not a crash: you dumped a deadlock |
| `??` frames, nonsense addresses | corrupted stack or vptr (examples 10, 18) |

For the `abort` case, find the exception:

```
-exec bt
-exec frame 5                 # get above the C library frames
-exec p $_exception           # GDB 10+ shows the exception object
```

---

## The golden rule: binary and core must match

> **The binary you debug with must be the exact binary that crashed.**

Rebuild anything in between and addresses no longer correspond. You get a
stack full of plausible-looking but completely wrong function names - which is
worse than no stack at all.

GDB warns you:

```
warning: core file may not match specified executable file.
```

**Never ignore that line** - but do check it rather than assume the worst.
This warning also appears benignly when the core records a *different path* to
the same binary (for example you ran `../../build/bin/prog` and are now
debugging `build/bin/prog`). The way to tell the difference is the build ID,
not the warning:

```bash
readelf -n ./build/bin/27_core_dump_postmortem | grep -i "build id"
eu-unstrip -n --core ./core
```

If the IDs match, the symbols are correct and the warning is noise. If they
differ, **stop** - every function name in that stack is a lie.

Real output on this machine:

```
$ readelf -n ./build/bin/27_core_dump_postmortem | grep -i "build id"
    Build ID: b8380aaaaa61926f5fe3d371394f43345757f910

$ eu-unstrip -n --core ./core
0x400000+0x20f000 b8380aaaaa61926f5fe3d371394f43345757f910@0x400284 . .
    /home/shahbaz/repos/debugging_notes/build/bin/27_core_dump_postmortem
```

Same ID: the warning was noise, and the stack above is trustworthy.
`eu-unstrip -n --core` lists the build ID of **every** object the process had
loaded, which is also how you find out exactly which version of a shared
library was in play.

A quick sanity check that costs nothing: does the stack look plausible? Do
the argument values make sense? A mismatched binary typically produces
nonsensical arguments and functions that could not call each other.

### Production workflow: ship stripped, keep symbols

```bash
# at build time
objcopy --only-keep-debug  myprog  myprog.debug
objcopy --strip-debug      myprog
objcopy --add-gnu-debuglink=myprog.debug myprog
# ship myprog, archive myprog.debug keyed by its build ID
```

At analysis time GDB finds the symbols automatically if `myprog.debug` is
beside the binary, or in `/usr/lib/debug/.build-id/xx/yyyy.debug`, or via:

```
-exec set debug-file-directory /path/to/symbols
-exec symbol-file /path/to/myprog.debug
```

This is how every serious C++ deployment works: small stripped binaries in
production, a symbol archive keyed by build ID, and full post-mortem
capability from a core file.

---

## Taking a core without crashing

```bash
gcore <pid>              # snapshot; the process keeps running
kill -QUIT <pid>         # SIGQUIT: dump core and die
kill -ABRT <pid>         # SIGABRT: same
```

`gcore` is the right tool for a **hung** process in production: it costs a
brief pause, after which you analyse the snapshot offline with zero further
impact on the service. Far better than holding a debugger attached to a live
service for twenty minutes.

---

## Core dump hygiene for a real service

1. **Raise `RLIMIT_CORE` from inside the program** (this example does).
   For systemd units: `LimitCORE=infinity`.
2. **Set `core_pattern` to a dedicated directory** with enough disk, or use
   `systemd-coredump` with a size limit in
   `/etc/systemd/coredump.conf`.
3. **Cores can be enormous** - roughly RSS. A 32 GB service writes a 32 GB
   core. Use `/proc/<pid>/coredump_filter` to exclude shared and file-backed
   mappings, and make sure the filesystem has room.
4. **Cores contain everything in memory** - passwords, keys, customer data.
   Treat them as the most sensitive artefact your system produces. Restrict
   permissions, encrypt at rest, delete on a schedule.
5. **Archive debug symbols by build ID** for every release.
6. **In containers:** `core_pattern` is a *host* setting, shared by all
   containers. The path must exist inside the container's mount namespace, or
   use `systemd-coredump` on the host.

---

## Checklist

- [ ] `ulimit -c unlimited` and a sane `core_pattern` on your dev machine
- [ ] Your services raise `RLIMIT_CORE` themselves
- [ ] Debug symbols are archived by build ID for every release
- [ ] You verify the build ID before trusting a stack
- [ ] Your services keep a breadcrumb ring buffer in a global
- [ ] Cores are treated as sensitive data
- [ ] You know `gcore` for hung processes and `coredumpctl` on systemd hosts
