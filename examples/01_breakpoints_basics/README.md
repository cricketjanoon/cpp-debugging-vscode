# 01 - Breakpoints: making the program stop where you want

**Goal:** set a breakpoint, start a debug session, read the VARIABLES panel,
and find a wrong number by looking at it instead of guessing.

---

## Before you start

Build everything once:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
```

Or inside VS Code: `Ctrl+Shift+B` (runs the *cmake: build all* task).

---

## The five-minute tour of the debug UI

Open `main.cpp` and press `F5`. Nothing will stop yet - set a breakpoint first.

| Thing | Where | What it is |
|---|---|---|
| **Red dot** | left of a line number | breakpoint - execution freezes *before* that line runs |
| **Yellow line + arrow** | in the editor | the line about to execute (it has **not** run yet) |
| **VARIABLES** | top-left panel | live locals, parameters, `this`, registers |
| **WATCH** | left panel | expressions you want evaluated at every stop |
| **CALL STACK** | left panel | who called whom to get here |
| **BREAKPOINTS** | left panel | every breakpoint, with checkboxes to disable them |
| **DEBUG CONSOLE** | bottom panel | program output **and** a direct line to GDB |

The floating toolbar at the top:

| Button | Key | Meaning |
|---|---|---|
| Continue | `F5` | run until the next breakpoint |
| Step Over | `F10` | run this line, including any calls it makes, stop on the next line |
| Step Into | `F11` | if this line calls a function, go **inside** it |
| Step Out | `Shift+F11` | finish the current function, stop at the caller |
| Restart | `Ctrl+Shift+F5` | kill and relaunch |
| Stop | `Shift+F5` | kill the session |

---

## Exercise

1. Open `main.cpp`. Find the comment `<<< BREAKPOINT 1 >>>` and click in the
   gutter (just left of the line number) on the `double gross = ...` line.
   A red dot appears.
2. Press `F5`. Choose **C++: Debug current example** if asked.
   The program builds and stops with that line highlighted yellow.
3. In **VARIABLES**, expand `item`. You should see
   `sku = "KB-104"`, `quantity = 1`, `unit_price = 49.99`, `discount_pct = 10`.
4. Press `F10` once. `gross` now exists and holds `49.99`.
5. Press `F10` again. Now look at `discount`.
   You expected roughly `5`. You get `499.9`.
   **You have found the bug without reading a single line carefully.**
6. Press `F5` repeatedly to watch the loop run the remaining items, then
   look at the final `total`.

---

## Three habits to build right now

**1. The yellow line has not run yet.**
Beginners lose hours to this. If the yellow line is `x = compute();` then `x`
still holds its *old* value. Press `F10` once to make it run.

**2. Hover beats typing.**
Mouse over any variable in the frozen editor to see its value. For an object,
the tooltip is expandable. This is faster than the VARIABLES panel for a
quick check.

**3. Changed values are highlighted.**
After each step, VS Code shows values that changed since the previous stop in
a different colour. Train your eye on that - it is how you spot "this should
have changed and did not", which is half of all bugs.

---

## Try these too

- **Disable instead of delete.** In the BREAKPOINTS panel, untick a breakpoint.
  It stays in place but is ignored. Keeping a library of disabled breakpoints
  in a tricky file is a real working technique, not a gimmick.
- **Edit a value live.** Stop at `<<< BREAKPOINT 2 >>>`, double-click
  `discount_pct` in VARIABLES, type `0`, press Enter, then continue.
  The program now behaves as if that item had no discount. You just tested a
  hypothesis without recompiling.
- **Toolbar "Continue" vs the `Run to Cursor`** (right-click a line ->
  *Run to Cursor*, or `Ctrl+F10`): a one-shot breakpoint. Perfect for "just
  get me to the end of this loop" without cluttering the panel.

---

## What you learned

A debugger does not explain your program. It *shows* you its state at a moment
you choose. Choosing the right moment is the whole skill, and a breakpoint is
how you choose it.
