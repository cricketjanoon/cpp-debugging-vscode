# The VS Code debugger UI, panel by panel

A reference for every control. Keep it open while you work through the
examples.

---

## Starting and stopping

| Action | Key | Notes |
|---|---|---|
| Open Run & Debug panel | `Ctrl+Shift+D` | pick a configuration from the dropdown |
| Start / Continue | `F5` | starts a session, or resumes a stopped one |
| Start without debugging | `Ctrl+F5` | runs the program, no breakpoints |
| Stop | `Shift+F5` | **kills** the process |
| Disconnect | (plug icon) | detaches, **leaves the process running** - use this when attached to something you did not start |
| Restart | `Ctrl+Shift+F5` | kill and relaunch |
| Pause | `F6` | freeze a running program - this is how you diagnose a hang |

> **Stop vs Disconnect matters.** When you are attached to a production
> process, Stop kills it. Disconnect does not.

---

## The debug toolbar

A small floating bar appears at the top when a session is active.

| Button | Key | What it does |
|---|---|---|
| ▶ Continue | `F5` | run until the next breakpoint |
| ↷ Step Over | `F10` | execute this line, including any calls, stop on the next |
| ↓ Step Into | `F11` | descend into the function called on this line |
| ↑ Step Out | `Shift+F11` | run until the current function returns |
| ↺ Restart | `Ctrl+Shift+F5` | |
| ■ Stop | `Shift+F5` | |

Not on the toolbar but essential:

| Action | How |
|---|---|
| **Run to Cursor** | `Ctrl+F10`, or right-click a line | a one-shot breakpoint |
| **Jump to Cursor** | right-click -> *Jump to Cursor* (where supported) | **changes the program counter.** Skips code. Dangerous - skips constructors and initialisation |
| **Step into Target** | right-click on a line with several calls | choose *which* call to step into |

### Instruction-level stepping

Right-click in the editor -> **Open Disassembly View**. The step buttons then
move one machine instruction at a time (`stepi`/`nexti`). See example 28.

---

## VARIABLES panel

Shows everything in scope **in the currently selected stack frame**.

Sections you will see:

- **Locals** - local variables and parameters
- **Registers** - CPU registers (expand it; `rip` is the instruction pointer)
- **this** - inside a member function
- **Static/Globals** - sometimes shown, depending on configuration

What you can do:

| Action | How |
|---|---|
| Expand an object | click the arrow |
| **Change a value** | double-click it, type, Enter |
| Copy a value | right-click -> *Copy Value* |
| Copy the expression | right-click -> *Copy as Expression* |
| **Add to WATCH** | right-click -> *Add to Watch* |
| **Break on Value Change** | right-click -> this is a **data breakpoint**; see example 09 |
| **View in Memory Inspector** | the small binary/chip icon on hover - raw bytes; example 06 |
| Change the display format | right-click -> *View as Hex*/*Decimal*, or append `,x` in WATCH |

**Values that changed since the last stop are highlighted.** Train your eye on
this - "it should have changed and did not" is half of all bugs.

Useful setting:

```json
"debug.inlineValues": "on"
```

shows each variable's value in grey, inline at the end of its line. Excellent
in loops.

---

## WATCH panel

Expressions **you** choose, re-evaluated at every stop in the currently
selected frame.

Add with the `+`, or select an expression in the editor and right-click ->
*Add to Watch*.

Anything GDB can evaluate works:

```
counter
buffer[i]
*ptr
ptr->field.sub
v.size()
v.capacity()
sp.use_count()
i < v.size()                 // a boolean invariant - the best kind
nodes.data() == &first       // is my reference still valid?
flags,x                      // hex
*data@16                     // artificial array: 16 elements from a pointer
```

Three things to know:

1. **Watches evaluate in the selected CALL STACK frame.** Click a different
   frame and they re-evaluate there; some will go red ("not in scope"), which
   is itself information.
2. **The best watch expressions are invariants, not variables.** `i < v.size()`
   reads `true`/`true`/`true`/**`false`** and the `false` is your bug.
3. **Calling a function really runs it.** `m["key"]` on a `std::map` *inserts*.
   `cache.lookup(k)` mutates your cache. Be deliberate. See example 04.

---

## CALL STACK panel

The chain of function calls, newest at the top.

| Action | Effect |
|---|---|
| **Click a frame** | VARIABLES and WATCH switch to that frame; the editor jumps to its line |
| Right-click -> *Copy Call Stack* | for bug reports |
| "Load more stack frames" | for deep recursion - but `-exec bt -20` is usually better (example 22) |

**In a multithreaded program, the panel lists every thread**, each expandable
to its own stack. Click a thread to make it current. Threads show their names
if you called `pthread_setname_np` - do this in every real program (example 23).

Stepping always applies to the **top frame of the current thread**, not to
whichever frame you selected for viewing.

---

## BREAKPOINTS panel

Lists every breakpoint, with checkboxes to enable/disable without deleting.

### The five kinds

| Kind | How to create | Gutter icon |
|---|---|---|
| **Line breakpoint** | click the gutter, or `F9` | red dot |
| **Conditional** | right-click gutter -> *Add Conditional Breakpoint* -> Expression | red dot with `=` |
| **Hit count** | same dialog, switch the dropdown to *Hit Count* | red dot with a number |
| **Logpoint** | right-click gutter -> *Add Logpoint* | red **diamond** |
| **Data breakpoint** | right-click a variable in VARIABLES -> *Break on Value Change* | listed in the panel |

See example 03 for conditionals and logpoints, example 09 for data
breakpoints.

### The exception checkboxes

At the top of the panel, once a C++ session is running:

```
[ ] C++: on throw
[ ] C++: on catch
```

**Tick "on throw"** and you stop at the `throw` statement with the whole call
stack still alive, instead of in a `catch` block where everything useful has
already been destroyed. This is one of the highest-value features in the whole
UI and is easy to miss. See example 21.

### Function breakpoints

Click the `+` in the BREAKPOINTS panel header and type a function name:

```
multiply
Matrix::at
```

Breaks on every overload, without needing to find the file.

---

## DEBUG CONSOLE

Two things at once:

1. **Your program's output** (when `console` is `internalConsole`)
2. **An expression evaluator and a direct line to GDB**

Type an expression to evaluate it in the current frame:

```
numbers.size()
pkt.crc
```

Prefix with `-exec` to send a raw GDB command:

```
-exec info threads
-exec x/32xb &pkt
-exec watch g_counter
-exec thread apply all bt
```

**This is where you go when the GUI runs out of road**, which happens sooner
than you expect. Example 30 is a full command reference.

---

## Memory Inspector

Hover a variable in VARIABLES and click the small binary/chip icon
("View Binary Data" / "Show in Memory Inspector"). A live hex editor opens at
that address.

Use it to see endianness, struct padding, buffer contents and corruption
patterns. Example 06 walks through reading one.

The console equivalent, which always works:

```
-exec x/32xb &my_struct
```

---

## Disassembly View

Right-click in the editor -> **Open Disassembly View**.

Shows machine code interleaved with source, with the current instruction
highlighted. The step buttons switch to instruction granularity.

You need this when:

- debugging an optimised build where the source view misleads (example 28)
- a crash is inside a library with no source
- you suspect the compiler did something unexpected
- `<optimized out>` and you need to find the value in a register

---

## Settings worth changing

```jsonc
{
  // show values inline in the editor - excellent in loops
  "debug.inlineValues": "on",

  // show each variable's type in VARIABLES
  "debug.showVariableTypes": true,

  // keep the floating toolbar out of your code
  "debug.toolBarLocation": "docked",

  // open the debug console automatically
  "debug.internalConsoleOptions": "openOnSessionStart",

  // do not switch focus away from the editor on every stop
  "debug.focusWindowOnBreak": false,

  // show a breakpoint's condition in the gutter hover
  "debug.showInlineBreakpointCandidates": true
}
```

---

## Keyboard shortcuts worth memorising

| Key | Action |
|---|---|
| `F5` | Continue / Start |
| `F9` | Toggle breakpoint |
| `F10` | Step Over |
| `F11` | Step Into |
| `Shift+F11` | Step Out |
| `Ctrl+F10` | Run to Cursor |
| `F6` | Pause |
| `Shift+F5` | Stop |
| `Ctrl+Shift+F5` | Restart |
| `Ctrl+Shift+D` | Run & Debug panel |
| `Ctrl+Shift+Y` | Debug Console |
| `Ctrl+K Ctrl+I` | show hover (value tooltip) at the cursor |
