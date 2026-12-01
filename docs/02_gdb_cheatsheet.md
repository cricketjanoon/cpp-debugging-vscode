# GDB cheat sheet

Everything here works in the VS Code DEBUG CONSOLE with an `-exec` prefix, and
in a plain `gdb` terminal without one.

```
-exec info threads          # in VS Code
info threads                # in gdb
```

---

## Starting

```bash
gdb ./prog                        # load a program
gdb --args ./prog --flag value    # with arguments
gdb -p 1234                       # attach to a running process
gdb ./prog core.1234              # post-mortem on a core dump
gdb -q                            # quiet, no banner
gdb -x script.gdb ./prog          # run commands from a file
gdb -batch -ex "bt" ./prog core   # one command, then exit
gdb -p 1234 -batch -ex "thread apply all bt"   # snapshot every thread's stack
```

## Running

```
run / r                 start
run arg1 arg2           start with arguments
start                   run and break at main
set args a b c          set arguments for the next run
continue / c            resume
kill                    stop the program
detach                  leave an attached process RUNNING
quit / q
```

## Breakpoints

```
break FILE:LINE                 b main.cpp:42
break FUNCTION                  b my_function
break FILE:LINE if COND         b main.cpp:42 if i == 73421
break FUNCTION thread N         only for thread N
tbreak ...                      temporary: deleted after one hit
rbreak REGEX                    break on every function matching a regex
break *0x401b2c                 at a raw address

info breakpoints                list, with hit counts
delete / delete N
disable N / enable N
ignore N COUNT                  skip the next COUNT hits
condition N EXPR                change the condition
condition N                     remove the condition
clear FILE:LINE                 delete by location

commands N                      attach a command list
> silent
> printf "x=%d\n", x
> continue
> end
```

## Watchpoints (data breakpoints)

```
watch EXPR              stop when the value CHANGES
rwatch EXPR             stop when it is READ (hardware only)
awatch EXPR             either
watch -l EXPR           watch the LOCATION (resolve the address once)
watch EXPR if COND
info watchpoints
```

Read GDB's reply: **"Hardware watchpoint"** is free (uses DR0-DR3, max 4, up
to 8 bytes each). Plain **"Watchpoint"** means software single-stepping, about
1000x slower.

## Exceptions

```
catch throw             stop at every throw
catch throw TYPE        only this exception type (gdb 7.10+)
catch rethrow
catch catch             stop when a handler is entered
break __cxa_throw       the low-level equivalent, always works
break std::terminate
info catch
p $_exception           the exception in flight (gdb 10+)
```

## Stepping

```
next / n                step over
step / s                step into
finish / fin            run to the end of this frame, PRINT THE RETURN VALUE
until LINE / u LINE     run until a line (does not loop backwards)
advance LOCATION        run until a location is reached
stepi / si              one machine instruction
nexti / ni              one instruction, over calls
return [VALUE]          force a return - DANGEROUS, skips destructors
jump LINE               set the PC - DANGEROUS, skips initialisation
```

## Stack navigation

```
backtrace / bt          the call stack
bt N                    first N frames (newest)
bt -N                   last N frames (OLDEST) - for deep recursion
bt full                 with every frame's locals
frame N / f N           select a frame
up / down [N]
info frame              frame size, saved registers, return address
info locals
info args
```

## Printing

```
print EXPR / p EXPR
p /r EXPR               RAW - bypass pretty-printers
p/x  p/d  p/u  p/o  p/t p/c  p/a  p/s  p/f
                        hex dec unsigned octal binary char address string float
p *ptr@N                ARTIFICIAL ARRAY: N elements from a pointer
p arr[1]@3              3 elements starting at arr[1]
p $rax  $rip  $sp  $pc  registers
p $1                    the value-history entry $1
set $v = EXPR           a convenience variable
display EXPR            print EXPR automatically at every stop
undisplay N
```

## Types and layout

```
ptype TYPE_OR_EXPR      full type definition
ptype /o STRUCT         LAYOUT with offsets, sizes and padding holes
whatis EXPR             the declared type
info types REGEX
info functions REGEX
info variables REGEX
info line FUNCTION
info address VARIABLE   WHERE a variable lives (register or stack slot)
info symbol ADDRESS     which function is at this address
```

## Memory

```
x/NFU ADDRESS           examine memory
   N = count
   F = x d u o t c s i f a   (hex dec unsigned octal binary char string instr float addr)
   U = b h w g               (1, 2, 4, 8 bytes)

x/32xb &obj             32 bytes, hex
x/8xw ptr               8 words
x/4xg ptr               4 giant words
x/s str                 as a string
x/16i $pc               16 instructions
x/4a $sp                4 addresses with symbols

dump binary memory FILE START END
restore FILE binary ADDR
```

## Changing things

```
set var x = 5
set var obj.field = 0
set var arr[2] = 99
set var ptr = 0
call function(args)     EXECUTES the function in your process
p function(args)        same, and prints the result
```

## Threads

```
info threads
thread N
thread apply all bt         EVERY thread's stack - the first command for a hang
thread apply all bt 5       top 5 frames of each
thread apply 2-4 COMMAND
thread name NAME
thread find REGEX
set scheduler-locking on    step ONE thread; others stay frozen
set scheduler-locking step
set scheduler-locking off
```

## Mutexes (glibc)

```
p ((pthread_mutex_t*)&my_mutex)->__data.__owner   # TID of the holder, 0 = free
p ((pthread_mutex_t*)&my_mutex)->__data.__lock    # 0 = free, >0 = held
p ((pthread_mutex_t*)&my_mutex)->__data.__count   # recursion depth
```

Cast rather than calling `native_handle()` - that method is inlined, so GDB
replies `Cannot evaluate function -- may be inlined`.

## Signals

```
info signals
handle SIG nostop noprint pass     ignore a signal (e.g. SIGPIPE)
handle SIG stop print
signal SIG                          deliver a signal to the program
p $_siginfo
p $_siginfo._sifields._sigfault.si_addr     the FAULTING ADDRESS
```

## Process and system

```
info proc
info proc mappings          every memory region and its permissions
info sharedlibrary
info inferiors
p $_exitcode
p $_exitsignal
shell COMMAND
pipe bt | grep foo
```

## Disassembly

```
disassemble
disassemble /s              interleaved with source  <- the useful one
disassemble /r              with raw bytes
disassemble FUNCTION
set disassembly-flavor intel
info registers
info all-registers
```

## Display settings

```
set print pretty on             multi-line structs
set print object on             show the DYNAMIC type of polymorphic pointers
set print elements N            container elements shown (0 = unlimited)
set print repeats N             collapse "<repeats N times>"
set print null-stop on          stop char arrays at the first NUL
set print array-indexes on
set print static-members off
set print inline-frames on
set pagination off              no "---Type <return> to continue---"
set confirm off
set history save on
set listsize 20
```

## Pretty-printers

```
info pretty-printer             are they loaded?
enable  pretty-printer
disable pretty-printer NAME
p /r EXPR                       bypass for one print
```

## Skipping library code

```
skip -gfi /usr/include/c++/*/*      never step into these files
skip function std::vector<int>::operator[]
info skip
skip delete N
```

## Logging

```
set logging file /tmp/debug.log
set logging on
... commands ...
set logging off
```

## Source

```
list / l                around the current line
list FUNCTION
list FILE:LINE
directory PATH          add a source search path
set substitute-path FROM TO     remap build paths to local paths
info source
```

## Python scripting

```
python print(gdb.parse_and_eval("my_var"))
source myscript.py
define mycmd ... end        a simple macro
document mycmd ... end
```

---

## A `~/.gdbinit` worth copying

Applies to every session, in every project, forever.

```gdb
set print pretty on
set print object on
set print static-members off
set print elements 200
set print repeats 10
set print null-stop on
set print array-indexes on
set pagination off
set confirm off
set history save on
set history size 10000
set disassembly-flavor intel
set auto-load safe-path /

skip -gfi /usr/include/c++/*/*
skip -gfi /usr/include/*

define bta
  thread apply all bt
end
document bta
Backtrace of every thread.
end
```

---

## The ten commands to learn first

| Command | Why |
|---|---|
| `bt` / `bt -20` | where am I, and where did this start |
| `p /r expr` | raw print when a pretty-printer hides what you need |
| `p *ptr@n` | print a (pointer, length) pair as an array |
| `ptype /o Type` | exact struct layout with padding |
| `x/32xb addr` | raw memory in hex |
| `watch expr` | **who is changing my variable** |
| `thread apply all bt` | first command for any hang |
| `finish` | run out of this function and show the return value |
| `info address var` | where does this variable actually live |
| `set var x = y` | test a fix without rebuilding |
