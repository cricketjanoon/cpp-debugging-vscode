# 30 - The DEBUG CONSOLE: GDB power tools inside VS Code

**Goal:** stop being limited to the fifteen things the GUI exposes. This page
is a reference you keep open while debugging.

---

## How the DEBUG CONSOLE works

Type an expression and VS Code evaluates it in the current frame:

```
numbers.size()
pkt.crc
a.at(1,1)
```

Prefix with `-exec` to send a raw GDB command:

```
-exec info threads
-exec x/16xb buffer
-exec watch g_tick
```

Everything below uses `-exec`. Drop it if you are in a plain `gdb` terminal.

---

## 1. Printing and formatting

```
-exec p numbers                 # pretty-printed vector
-exec p /r numbers              # RAW - no pretty-printer
-exec p names[1]
-exec p groups["evens"]
-exec p *owned
-exec p shared.use_count()

# number bases
-exec p/x pkt.crc               # 0xdeadbeef
-exec p/d pkt.crc               # 3735928559
-exec p/t pkt.flags             # 10100101  (binary)
-exec p/o pkt.length            # octal
-exec p/c pkt.payload[0]        # 104 'h'
-exec p/u (signed char)-1       # 255 (unsigned)
-exec p/a $pc                   # as an address: symbol + offset
-exec p/s c_string
-exec p/f *(unsigned long*)&pi  # reinterpret integer bits as a float

# sizes and types
-exec p sizeof(Packet)
-exec ptype Packet
-exec ptype /o Packet           # FULL LAYOUT with offsets and padding holes
-exec whatis a
-exec ptype matrix_trace        # a function's signature
```

**`ptype /o` is the best struct-layout tool there is.** It prints every
member's offset and size and explicitly marks padding holes. Use it whenever a
`sizeof` surprises you, or before writing a struct to a file or socket.

---

## 2. Memory examination: the `x` command

```
x/ COUNT FORMAT SIZE ADDRESS
```

| Format | | Size | |
|---|---|---|---|
| `x` | hex | `b` | 1 byte |
| `d` | signed decimal | `h` | 2 bytes |
| `u` | unsigned decimal | `w` | 4 bytes |
| `t` | binary | `g` | 8 bytes |
| `c` | char | | |
| `s` | string | | |
| `i` | instruction | | |
| `f` | float | | |
| `a` | address (with symbol) | | |

```
-exec x/32xb &pkt           # 32 bytes of the packet, hex
-exec x/8xw &pkt            # same as 8 words
-exec x/4xg &pkt            # as 4 giant words
-exec x/s pkt.payload       # as a string
-exec x/s c_string
-exec x/9fg a.data._M_impl._M_start   # 9 doubles from the matrix
-exec x/16i $pc             # the next 16 machine instructions
-exec x/4a $sp              # 4 addresses from the stack top
```

### The `@` operator - artificial arrays

The most underused feature in GDB. Turns a `(pointer, length)` pair into
something printable:

```
-exec p *numbers.data()@numbers.size()
-exec p *a.data.data()@9
-exec p/x *buffer@32
-exec p *argv@argc                  # the whole argument array
-exec p *environ@40
```

Since most C and systems code passes data as `(T* ptr, size_t n)`, this is how
you actually look at it.

---

## 3. Breakpoints beyond the gutter

```
-exec break main.cpp:120
-exec break multiply
-exec break Matrix::at                  # all overloads
-exec break main.cpp:120 if i == 1 && j == 2
-exec break multiply thread 3           # only for thread 3
-exec tbreak main.cpp:150               # TEMPORARY: deletes after one hit
-exec rbreak ^Matrix::                  # REGEX: break on every Matrix method

-exec info breakpoints                  # list, with hit counts
-exec disable 2
-exec enable 2
-exec delete 2
-exec delete                            # all of them
-exec ignore 2 1000                     # skip the next 1000 hits
-exec condition 2 i > 5                 # change a condition
-exec condition 2                       # remove the condition
```

### Breakpoint command lists - automation without recompiling

```
-exec break multiply
-exec commands
> silent
> printf "multiply: %dx%d by %dx%d\n", a.rows, a.cols, b.rows, b.cols
> continue
> end
```

The program now logs every call to `multiply` and never stops. This is a
logpoint built by hand, and it can do things logpoints cannot - conditional
continues, changing variables, dumping memory to a file.

A genuinely useful pattern - stop only on the Nth interesting event:

```
-exec break process_item if item.id == target_id
-exec commands
> silent
> p item
> if item.status == 3
>   printf "FOUND IT\n"
> else
>   continue
> end
> end
```

---

## 4. Data breakpoints (see example 09 for the full treatment)

```
-exec watch g_tick                      # stop when it CHANGES
-exec rwatch g_tick                     # stop when it is READ
-exec awatch g_tick                     # either
-exec watch -l a.data[0]                # watch the LOCATION, not the expression
-exec watch g_tick if g_tick > 100
-exec info watchpoints
```

Read GDB's reply: "**Hardware** watchpoint" is free; "Watchpoint" alone means
software single-stepping, about 1000x slower.

---

## 5. Navigation

```
-exec bt                    # backtrace
-exec bt 10                 # first 10 frames
-exec bt -10                # LAST 10 frames  <- for deep recursion
-exec bt full               # with every frame's locals
-exec frame 2
-exec up / -exec down
-exec info frame            # frame size, saved registers, return address
-exec info locals
-exec info args
-exec info registers
-exec info all-registers
-exec finish                # run to the end of this frame, print return value
-exec until 140             # run until line 140 (does not go backwards in loops)
-exec advance multiply      # run until `multiply` is reached
-exec return 0              # force an immediate return - DANGEROUS, skips dtors
-exec jump 150              # jump to line 150 - DANGEROUS, skips initialisation
```

**`finish` is underused.** It runs the current function to completion and
prints its return value - the fastest way to answer "what did this call
return?" without stepping.

### Skipping library code

Nothing wastes more time than `F11` landing you inside `<bits/stl_vector.h>`.

```
-exec skip -gfi /usr/include/c++/*/*
-exec skip -gfi /usr/include/*
-exec skip function std::vector<int>::operator[]
-exec info skip
-exec skip delete 1
```

Put the first line in `~/.gdbinit` and never think about it again.

---

## 6. Changing the running program

```
-exec set var g_tick = 1000
-exec set var pkt.crc = 0
-exec set var numbers[0] = 99
-exec set var null_ptr = &g_tick
-exec set var a.data[0] = 42.0

-exec call describe(7)
-exec p matrix_trace(a)
-exec call (void)std::cout.flush()
```

> **Calling a function really executes it**, on the current thread, in your
> process. Pure functions: fine, and extremely useful. Anything that takes a
> lock, allocates, or mutates state: think first. See examples 04 and 26.

---

## 7. Threads

```
-exec info threads
-exec thread 3
-exec thread apply all bt           # EVERY thread's stack
-exec thread apply all bt 5         # top 5 frames of each
-exec thread apply 2-4 p g_tick     # run a command on a range of threads
-exec thread name my-worker
-exec thread find worker-2
-exec set scheduler-locking on      # step only the current thread
-exec set scheduler-locking off
```

**`thread apply all bt` is the first command for any hang.** Examples 24 and
25.

---

## 8. Disassembly and low-level

```
-exec disassemble                   # current function
-exec disassemble /s                # interleaved with source  <- the useful one
-exec disassemble /r                # with raw bytes
-exec disassemble multiply
-exec x/20i $pc
-exec stepi / -exec nexti           # one instruction at a time
-exec p $rip / $rsp / $rbp / $rax / $rdi
-exec info symbol 0x401b2c          # which function is at this address?
-exec info line *0x401b2c           # which source line?
-exec info address some_variable    # where does this variable live?
-exec set disassembly-flavor intel
```

In VS Code: right-click -> **Open Disassembly View** for a GUI version.

---

## 9. Process and system inspection

```
-exec info proc                     # pid, exe, cwd
-exec info proc mappings            # every memory region + permissions
-exec info sharedlibrary            # loaded .so files and their addresses
-exec info functions matrix         # all functions matching a regex
-exec info variables g_             # all globals matching a regex
-exec info source                   # the current source file's details
-exec info signals                  # signal handling policy
-exec shell ls -la                  # run a shell command
-exec pipe bt | grep multiply       # pipe GDB output into a shell command
```

`info proc mappings` is how you answer "is this address stack, heap, code or
nothing?" definitively.

---

## 10. Signal handling

```
-exec info signals
-exec handle SIGPIPE nostop noprint pass     # ignore a noisy signal
-exec handle SIGUSR1 stop print
-exec signal SIGUSR1                         # deliver a signal to the program
-exec p $_siginfo
-exec p $_siginfo._sifields._sigfault.si_addr
```

`handle SIGPIPE nostop noprint pass` is essential for network programs, which
otherwise stop in the debugger constantly for a signal they handle correctly.

---

## 11. Logging a session

```
-exec set logging file /tmp/debug.log
-exec set logging on
-exec thread apply all bt
-exec set logging off
```

Everything GDB printed is now in a file you can paste into a bug report. Far
better than screenshots of the DEBUG CONSOLE.

---

## 12. Convenience variables and history

```
-exec p numbers.size()
$1 = 7
-exec p $1 * 2
$2 = 14

-exec set $start = numbers.data()
-exec p *$start@7
-exec set $i = 0
-exec p numbers[$i++]        # evaluate repeatedly to walk an array
```

`$1`, `$2`... are the value history. `$name` creates your own convenience
variable, which persists across the session and survives frame changes.

---

## 13. Scripting with Python

GDB embeds Python. This is how you build project-specific tools.

```
-exec python print(gdb.parse_and_eval("g_tick"))
-exec python
>import gdb
>v = gdb.parse_and_eval("numbers")
>print([int(v["_M_impl"]["_M_start"][i]) for i in range(7)])
>end
```

A custom command you can define in a file and `source`:

```python
# .gdb/dump_matrix.py
import gdb

class DumpMatrix(gdb.Command):
    """dump-matrix <expr> : print a Matrix as a grid"""
    def __init__(self):
        super().__init__("dump-matrix", gdb.COMMAND_USER)

    def invoke(self, arg, from_tty):
        m = gdb.parse_and_eval(arg)
        rows, cols = int(m['rows']), int(m['cols'])
        data = m['data']['_M_impl']['_M_start']
        for i in range(rows):
            print(" ".join("%8.3f" % float(data[i * cols + j])
                           for j in range(cols)))

DumpMatrix()
```

```
-exec source .gdb/dump_matrix.py
-exec dump-matrix a
    2.000    3.000    4.000
    4.000    6.000    8.000
    6.000    9.000   12.000
```

Half a day building a handful of these for your project's core types pays
back for years. See example 16 for pretty-printers, which are the other half
of the same idea.

---

## 14. `~/.gdbinit` - the highest-value file in this tutorial

Create `~/.gdbinit` with this. It applies to every debug session, in every
project, forever.

```gdb
# --- display -------------------------------------------------------
set print pretty on                # multi-line struct printing
set print object on                # show the DYNAMIC type of polymorphic pointers
set print static-members off       # less noise
set print elements 200             # how many container elements to show
set print repeats 10               # collapse "<repeats N times>"
set print null-stop on             # stop char arrays at the first NUL
set print array-indexes on         # show [0] [1] [2] next to array elements
set pagination off                 # no "---Type <return> to continue---"
set confirm off                    # do not ask "are you sure?" constantly
set history save on                # remember commands between sessions
set history size 10000
set disassembly-flavor intel

# --- pretty printers ------------------------------------------------
python
import sys
# adjust for your GCC version if the printers are not auto-loaded
# sys.path.insert(0, '/usr/share/gcc-8/python')
# from libstdcxx.v6.printers import register_libstdcxx_printers
# register_libstdcxx_printers(None)
end

# --- skip the standard library when stepping -------------------------
skip -gfi /usr/include/c++/*/*
skip -gfi /usr/include/*

# --- allow auto-loading project .gdbinit files -----------------------
set auto-load safe-path /

# --- handy aliases ---------------------------------------------------
define bta
  thread apply all bt
end
document bta
Backtrace of every thread.
end

define hexdump
  dump binary memory /tmp/gdbdump.bin $arg0 $arg0+$arg1
  shell xxd /tmp/gdbdump.bin
end
document hexdump
hexdump ADDR LEN : hex dump LEN bytes at ADDR via xxd
end
```

Project-specific settings go in a `.gdbinit` in the project root (which
requires `set auto-load safe-path` to include it).

---

## 15. The commands to memorise first

If you learn ten, learn these:

| Command | Why |
|---|---|
| `p /r expr` | raw print, when a pretty-printer hides what you need |
| `p *ptr@n` | print a (pointer, length) pair as an array |
| `ptype /o Type` | exact struct layout with padding |
| `x/32xb addr` | raw memory in hex |
| `watch expr` | **who is changing my variable** |
| `thread apply all bt` | the first command for any hang |
| `bt -20` | the oldest frames, for deep recursion |
| `finish` | run out of this function and show the return value |
| `info address var` | where does this variable actually live? |
| `set var x = y` | test a fix without rebuilding |

---

## Hooking it into VS Code

Put anything you want on every session into `setupCommands`:

```json
"setupCommands": [
  { "text": "-enable-pretty-printing",  "ignoreFailures": true },
  { "text": "set print pretty on",      "ignoreFailures": true },
  { "text": "set print object on",      "ignoreFailures": true },
  { "text": "skip -gfi /usr/include/c++/*/*", "ignoreFailures": true },
  { "text": "source ${workspaceFolder}/.gdb/myproject.py", "ignoreFailures": true }
]
```

`"ignoreFailures": true` means a command that is unavailable in your GDB
version does not abort the session.

---

## Exercise

With the program stopped at the main breakpoint, run these in order and read
every result:

```
-exec ptype /o Packet
-exec x/32xb &pkt
-exec p/x pkt.crc
-exec p/t pkt.flags
-exec p *a.data.data()@9
-exec p groups
-exec p shared.use_count()
-exec call describe(7)
-exec p matrix_trace(a)
-exec info threads
-exec thread apply all bt 3
-exec watch g_tick
-exec continue
-exec info frame
-exec disassemble /s matrix_trace
-exec info proc mappings
```

By the end you will have inspected a struct's binary layout, printed a matrix
from a raw pointer, called two functions inside your own process, listed four
threads with their stacks, caught a variable being modified, and read your
process's memory map - none of which the GUI exposes.
