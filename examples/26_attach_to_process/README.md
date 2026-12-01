# 26 - Attaching to an already-running process

**Goal:** debug a process you did not start - the only way to investigate a
service that misbehaves after hours of uptime, or one that is hung right now.

---

## Start the target

In a VS Code terminal:

```bash
cmake --build build --target 26_attach_to_process
./build/bin/26_attach_to_process 600
```

It prints its PID and starts a heartbeat:

```
 long-running service, PID = 48213
[tick 1] handled=1182 failed=12 qdepth=24 cache=483 hits=699 misses=483 ...
[tick 2] handled=2374 failed=24 qdepth=48 cache=500 hits=1874 misses=500 ...
```

Leave it running.

---

## Attach from VS Code

1. `Ctrl+Shift+D` -> choose **"C++: Attach to a running process"**.
2. Press `F5`.
3. A process picker appears. Type `26_attach` to filter, select it, Enter.
4. **The process freezes.** The heartbeat in the terminal stops. You now have
   CALL STACK, VARIABLES and the DEBUG CONSOLE, exactly as with a launched
   process.

### If it fails with "ptrace: Operation not permitted"

You have hit the Yama security policy. Check it:

```bash
cat /proc/sys/kernel/yama/ptrace_scope
```

| Value | Meaning |
|---|---|
| `0` | any process of the same user may attach |
| `1` | **only direct descendants** (the common default) |
| `2` | admin only |
| `3` | nobody, ever (until reboot) |

Fixes, in order of preference:

```bash
# 1. temporary, for a development machine
sudo sysctl kernel.yama.ptrace_scope=0
# set it back when you are done:
sudo sysctl kernel.yama.ptrace_scope=1

# 2. persistent for gdb only (better - does not weaken the whole system)
sudo setcap cap_sys_ptrace+ep /usr/bin/gdb

# 3. just run gdb as root from a terminal
sudo gdb -p <pid>
```

Other causes of a failed attach:

- the process is already being traced (one tracer at a time)
- it is a zombie or in uninterruptible sleep (`D` state in `ps`)
- a container without `CAP_SYS_PTRACE` - add `--cap-add=SYS_PTRACE` to
  `docker run`, or `securityContext.capabilities.add: [SYS_PTRACE]` in
  Kubernetes

---

## Exercise A - inspect a long-running process

Attached and stopped:

```
-exec info threads
```

```
  Id   Target Id                         Frame
* 1    Thread ... (LWP 48213) "26_attach_to_p"  clock_nanosleep ...
  2    Thread ... (LWP 48214) "worker-1"        clock_nanosleep ...
  3    Thread ... (LWP 48215) "worker-2"        clock_nanosleep ...
  4    Thread ... (LWP 48216) "worker-3"        clock_nanosleep ...
  5    Thread ... (LWP 48217) "reporter"        clock_nanosleep ...
```

Every thread, named. Now inspect the live state:

```
-exec p g_state.requests_handled
-exec p g_state.cache.size()
-exec p g_state.cache_hits
-exec p g_state.cache_misses
-exec p g_state.log_level
```

**This is the entire point of attaching.** The cache size is what it is after
however long the process has been running. You cannot get that number by
restarting under a debugger - restarting destroys the evidence.

For the slow-leak bug in this program: attach after 10 seconds, note the
cache size, continue, attach again after a minute. A growing number on a
cache with no eviction is your diagnosis.

---

## Exercise B - change a running program

This is the capability people find hardest to believe.

```
-exec p g_state.log_level
$1 = {<std::__atomic_base<int>> = {_M_i = 1}, ...}

-exec set var g_state.log_level._M_i = 5
-exec set var g_state.feature_enabled._M_i = true
-exec set var g_state.max_queue_depth._M_i = 500
```

Press `F5` (continue) and watch the terminal:

```
[tick 7] ... loglevel=5 feature=1
```

**You changed a running production service's configuration without
restarting it, without a config reload path, and without a deploy.**

Use this to:

- turn on verbose logging for 30 seconds on a misbehaving instance
- flip a feature flag to confirm it is the cause
- raise a limit to let a stuck queue drain
- set a counter back to a sane value to buy time for a real fix

It is a live-fire capability. Confirm the expression first with `p`, change
one thing at a time, and write down what you changed.

---

## Exercise C - call a function in the live process

```
-exec call dump_state()
```

Switch to the program's terminal:

```
=== dump_state() called from the debugger ===
  requests_handled : 14238
  cache entries    : 500
  ...
```

GDB really executed your function, on the target's current thread.

> **Design tip worth adopting:** put an `extern "C" void dump_state()` in
> every long-running service you write. `extern "C"` keeps the symbol name
> unmangled and easy to call. It costs nothing and gives you a one-command
> diagnostic on any live process. Make sure it is not optimised away - mark it
> `__attribute__((used))` if needed.

**The hazards** (same as example 04): the function runs on a real thread, in
the real process. If it takes a lock another thread holds, your debug session
hangs. If it crashes, you may corrupt the process. Keep these functions
simple, lock-light and side-effect-free.

---

## Exercise D - conditional breakpoints on a live process

A plain breakpoint in a hot loop will slow the service to a crawl (every hit
is a ptrace round-trip). On a live process, always use a condition:

```
-exec break worker if local_counter % 1000 == 0
-exec break main.cpp:118 if g_state.cache.size() > 495
```

Or better, use a **logpoint** - the program never stops at all.

---

## Detaching cleanly

**This matters.** A bad detach can leave the process stopped.

- In VS Code: press **Disconnect** (the plug icon), **not Stop** (the red
  square). Stop *kills* the process; Disconnect detaches and lets it run.
- In GDB: `detach`, then `quit`.

If you kill gdb while the target is stopped, resume it with:

```bash
kill -CONT <pid>
```

Check whether a process is stopped: `ps -o pid,stat,comm -p <pid>` - state `T`
means stopped.

---

## Production techniques that are less invasive

### 1. Snapshot all stacks and detach immediately

```bash
gdb -p <pid> -batch -ex "thread apply all bt" > /tmp/stacks.txt
```

Stops the process for well under a second. **This is the standard first move
on a hung production service.**

### 2. Take a core dump and let it keep running

```bash
gcore <pid>                       # writes core.<pid>, process continues
gdb ./myprogram core.<pid>        # analyse at leisure, offline
```

Usually the right production choice: a brief pause, then you debug a snapshot
with zero further impact. See example 27.

### 3. Lighter-weight stack dumpers

```bash
eu-stack -p <pid>                 # elfutils; much lighter than gdb
pstack <pid>                      # if available
cat /proc/<pid>/task/*/stack      # kernel-side stacks (needs root)
```

### 4. No debugger at all

```bash
cat /proc/<pid>/status            # threads, VmRSS, TracerPid, state
cat /proc/<pid>/maps              # memory map; a growing heap is visible here
ls /proc/<pid>/fd | wc -l         # file descriptor leak check
cat /proc/<pid>/wchan             # what the kernel is waiting on
top -H -p <pid>                   # per-thread CPU - which thread is hot?
strace -p <pid> -f -tt            # system calls, live
ltrace -p <pid>                   # library calls
perf top -p <pid>                 # where the CPU time goes
```

`top -H -p <pid>` is the fastest triage there is:
- all threads at 0% -> deadlock or waiting (examples 24, 25)
- one thread at 100% -> a spin loop
- high `sys` time -> syscall storm; `strace` next

### 5. A signal handler that dumps state

This program handles `SIGUSR1`:

```bash
kill -USR1 <pid>
```

No debugger, no stopping, no permissions problem. **Build this into every
daemon you write.** `SIGUSR1` for a state dump and `SIGUSR2` to toggle debug
logging is a convention worth adopting.

> Keep signal handlers async-signal-safe: set a `volatile sig_atomic_t` flag
> and do the work in your main loop, as this program does. Calling
> `std::cout` or `malloc` from a handler is undefined behaviour and can
> deadlock.

---

## launch.json reference for attaching

```json
{
  "name": "C++: Attach to a running process",
  "type": "cppdbg",
  "request": "attach",
  "program": "${workspaceFolder}/build/bin/26_attach_to_process",
  "processId": "${command:pickProcess}",
  "MIMode": "gdb",
  "miDebuggerPath": "/usr/bin/gdb",
  "setupCommands": [
    { "text": "-enable-pretty-printing", "ignoreFailures": true }
  ]
}
```

- **`program` must point at the same binary the process is running**, or GDB
  has no symbols and you get nothing but addresses.
- `"processId": "${command:pickProcess}"` gives you the picker.
  `"${command:pickRemoteProcess}"` for remote. A literal number also works,
  for scripted workflows.
- For a process on another machine, use `"pipeTransport"` with ssh, or run
  `gdbserver --attach :2345 <pid>` there and use a `remote` launch config.

---

## Checklist

- [ ] `ptrace_scope` is understood and handled on your dev machine
- [ ] You use **Disconnect**, not Stop, to leave a production process alive
- [ ] On a hung service your first move is
      `gdb -p <pid> -batch -ex "thread apply all bt"`
- [ ] Your services have an `extern "C" dump_state()` and a SIGUSR1 handler
- [ ] Breakpoints on live processes always have conditions
- [ ] You know `gcore` as the low-impact alternative to a long attach
