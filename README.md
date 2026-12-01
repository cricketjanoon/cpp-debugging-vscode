# Debugging C++ in the VS Code GUI Debugger

A hands-on course in 30 worked examples, written for someone who is new to
C++ and to low-level programming, by someone who has spent a long time
debugging production systems.

Every example is a small, self-contained program with a real bug in it, heavily
commented, plus a README that walks you through finding that bug with the
debugger. The point is not to read about debugging. It is to sit in front of
the debugger and do it.

---

## What you will be able to do by the end

- Stop a program exactly where you want, including "only on the 73,421st
  iteration where the balance is negative"
- Read the call stack and answer "how did I get here?" and "what input caused
  this?"
- Point at a variable and ask the debugger **who changed it** - and get an
  answer
- Diagnose a segfault in four questions
- Find memory leaks, buffer overflows, use-after-free and uninitialised reads
  with the right tool rather than by staring
- Debug a deadlock in a hung production process you did not start
- Debug a crash that already happened, on a machine you do not have, from a
  core file
- Debug an optimised build, and know why some bugs appear only there
- Use GDB directly from the VS Code console when the GUI runs out of road

---

## Prerequisites

You have these already if you are reading this on the machine it was built on.

| Tool | Check | Notes |
|---|---|---|
| g++ | `g++ --version` | 7 or newer; this course uses C++17 |
| gdb | `gdb --version` | 8 or newer, built with Python for pretty-printers |
| cmake | `cmake --version` | 3.16+ |
| valgrind | `valgrind --version` | optional but used by several examples |
| VS Code C/C++ extension | `ms-vscode.cpptools` | **required** |

### Strongly recommended: install the sanitizer runtimes

```bash
sudo dnf install -y libasan libubsan libtsan liblsan     # RHEL / CentOS / Fedora
# Debian / Ubuntu: already included with g++
```

Without these, the `_san` targets are skipped. Everything still works - the
READMEs give you the Valgrind route for each - but AddressSanitizer and
ThreadSanitizer are the two highest-value tools in this whole course, and they
are worth the one-line install.

Re-run `cmake -S . -B build` after installing; the build will pick them up.

---

## Getting started

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
```

Then, in VS Code:

1. Open this folder (`File -> Open Folder`).
2. Open `examples/01_breakpoints_basics/main.cpp`.
3. Click in the gutter to the left of a line number - a red dot appears.
4. Press `F5` and choose **C++: Debug current example**.

That configuration uses `${fileDirnameBasename}`, so **F5 always debugs
whichever example's file you have open**. You will rarely need to touch
`launch.json`.

`Ctrl+Shift+B` builds everything.

---

## How to work through this

**Do them in order for the first fifteen.** They build on each other: 01-04
teach the tool, 05-09 teach pointer and memory inspection, 10-15 are the
classic memory and arithmetic bug classes.

For each example:

1. **Run it first, without the debugger**, and look at the wrong output. Seeing
   the symptom before you know the cause is the whole experience of real
   debugging.
2. Read `main.cpp`'s header comment - it explains the mechanism.
3. Follow the exercises in that example's `README.md`.
4. Only then read the bottom of the source, where the fix is spelled out.

Expect 20-40 minutes per example. The threading ones (23-25) and the
production ones (26-27) take longer and are worth it.

---

## The examples

### Part 1 - Driving the debugger (start here)

| # | Example | What it teaches |
|---|---|---|
| [01](examples/01_breakpoints_basics/) | Breakpoints basics | breakpoints, the VARIABLES panel, hovering, editing values live |
| [02](examples/02_stepping_and_call_stack/) | Stepping and the call stack | step over/into/out, reading and clicking the call stack |
| [03](examples/03_conditional_breakpoints_logpoints/) | Conditional breakpoints & logpoints | stopping on the 1-in-250,000 case; printf debugging without rebuilding |
| [04](examples/04_watch_and_expressions/) | Watch expressions | the WATCH panel as a REPL; format specifiers; artificial arrays; calling functions |

### Part 2 - Pointers, memory and lifetime

| # | Example | What it teaches |
|---|---|---|
| [05](examples/05_off_by_one_loop/) | Off-by-one errors | loop invariants as watch expressions; unsigned underflow; the canary trick |
| [06](examples/06_pointers_and_memory_view/) | Pointers and memory | the address space map, the Memory Inspector, `x/`, endianness, struct padding |
| [07](examples/07_null_and_dangling_pointers/) | Reading a crash | SIGSEGV; null vs wild vs dangling; the four-question crash checklist |
| [08](examples/08_stack_vs_heap_lifetime/) | Object lifetime | returning addresses of locals; vector reallocation; temporaries; lambda captures |
| [09](examples/09_data_breakpoints_watchpoints/) | **Data breakpoints** | *"who is changing my variable?"* - the single most valuable technique here |

### Part 3 - The classic bug classes

| # | Example | What it teaches |
|---|---|---|
| [10](examples/10_buffer_overflow/) | Buffer overflow | why the crash is in the wrong place; **AddressSanitizer** |
| [11](examples/11_use_after_free/) | Use-after-free & double-free | reading an ASan report; ownership as the real fix |
| [12](examples/12_memory_leak/) | Memory leaks | LeakSanitizer, Valgrind categories, and the leak no tool reports |
| [13](examples/13_uninitialized_memory/) | Uninitialised memory | "works sometimes"; `--track-origins`; the initialisation table |
| [14](examples/14_integer_overflow/) | Integer overflow & signedness | **UBSan**; the overflow check the compiler deletes |
| [15](examples/15_floating_point_surprises/) | Floating point | bits of a double; NaN; `feenableexcept` to crash at the source |

### Part 4 - C++ language mechanics under the debugger

| # | Example | What it teaches |
|---|---|---|
| [16](examples/16_stl_containers_pretty_printers/) | STL containers | **pretty-printers** - mandatory setup; writing your own |
| [17](examples/17_iterator_invalidation/) | Iterator invalidation | the rules table; `-D_GLIBCXX_DEBUG` |
| [18](examples/18_polymorphism_vtable_slicing/) | Polymorphism | vtables in the debugger; slicing; missing virtual destructors; corrupted vptr |
| [19](examples/19_copy_move_semantics/) | Copy and move | the instrumented-type technique; the `noexcept` cliff; use-after-move |
| [20](examples/20_smart_pointers_and_cycles/) | Smart pointers | reading `use_count`; recognising a `shared_ptr` cycle |
| [21](examples/21_exceptions_and_break_on_throw/) | Exceptions | **break on throw** - stop where it is thrown, not where it is caught |
| [22](examples/22_recursion_and_stack_overflow/) | Recursion | navigating a 174,000-frame stack; `bt -20`; depth limits |

### Part 5 - Concurrency

| # | Example | What it teaches |
|---|---|---|
| [23](examples/23_data_race/) | Data races | why breakpoints hide races; **ThreadSanitizer**; thread navigation |
| [24](examples/24_deadlock/) | Deadlock | `thread apply all bt`; identifying mutex owners; the four fixes |
| [25](examples/25_condvar_lost_wakeup/) | Condition variables | lost and spurious wakeups; telling a hang from a deadlock |

### Part 6 - Production debugging

| # | Example | What it teaches |
|---|---|---|
| [26](examples/26_attach_to_process/) | Attaching to a live process | ptrace permissions; inspecting and **changing** a running service |
| [27](examples/27_core_dump_postmortem/) | Core dumps | enabling, retrieving and reading them; build IDs; breadcrumbs |
| [28](examples/28_optimized_build/) | Optimised builds | `<optimized out>`; inlining; why UB only breaks in release; `-Og` |
| [29](examples/29_args_env_stdin_io/) | Arguments, env, stdin | the launch.json fields that block everything; output buffering |
| [30](examples/30_gdb_console_power_tools/) | **GDB power tools** | the command reference; `~/.gdbinit`; scripting GDB in Python |

---

## Reference documents

- [docs/00_setup.md](docs/00_setup.md) - installation, `launch.json` and
  `tasks.json` explained field by field, and a troubleshooting section for when
  the debugger will not start
- [docs/01_debugger_ui_tour.md](docs/01_debugger_ui_tour.md) - every panel,
  button and keyboard shortcut
- [docs/02_gdb_cheatsheet.md](docs/02_gdb_cheatsheet.md) - one-page GDB
  reference, printable
- [docs/03_sanitizers_and_valgrind.md](docs/03_sanitizers_and_valgrind.md) -
  which tool finds which bug, and how to read each report
- [docs/04_methodology.md](docs/04_methodology.md) - **how to actually debug**:
  the process, the habits, and the traps. Read this one even if you read
  nothing else.

---

## The five-line summary, if you only have two minutes

1. **`F9` sets a breakpoint. `F5` runs to it. The yellow line has not run yet.**
2. **Click frames in the CALL STACK** to see each caller's variables.
3. **Right-click a variable -> "Break on Value Change"** to find out who is
   modifying it.
4. **Build with `-fsanitize=address`** and most memory bugs report themselves,
   with the line number.
5. **`-exec <any gdb command>`** in the DEBUG CONSOLE when the GUI is not
   enough. Start with `thread apply all bt`.

---

## A note on how the examples are built

Every binary is compiled `-g3 -O0 -Wall -Wextra -fno-omit-frame-pointer`, so the
debugger experience is as good as it gets. Several examples additionally build:

- `<example>_san` - the same source with AddressSanitizer, UBSan or
  ThreadSanitizer, for the "now let the tool find it" half of the exercise
- `17_iterator_invalidation_dbg` - with `-D_GLIBCXX_DEBUG`
- `28_optimized_build_opt` - with `-O2`, so you can compare

### The build warnings are deliberate

A clean build emits exactly five warnings. Each one is the lesson of its own
example - the compiler finding the bug before you even run it:

```
05_off_by_one_loop:97      comparison of unsigned expression >= 0 is always true
07_null_and_dangling:118   's' is used uninitialized in this function
08_stack_vs_heap:56        address of local variable 'buffer' returned
18_polymorphism:177        deleting object of polymorphic class type 'Shape'
                           which has non-virtual destructor
27_core_dump:179           writing 50 bytes into a region of size 16 overflows
                           the destination
```

**Compiler warnings are the cheapest debugging tool there is** - they run
before the program does. In your own projects, build with
`-Wall -Wextra -Werror` at `-O2` (several of these warnings require the
optimiser's analysis and do not fire at `-O0`).
