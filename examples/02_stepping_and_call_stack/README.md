# 02 - Stepping, and reading the call stack

**Goal:** move through code deliberately, and learn to read the CALL STACK
panel as the answer to "how did I get here?"

---

## The stack, in one picture

```
   high addresses
   +--------------------------+
   |  main()                  |   batch, avg
   +--------------------------+
   |  handle_request()        |   total_score, count, line
   +--------------------------+
   |  parse_record()          |   fields, r
   +--------------------------+
   |  extract_field()         |   fields, index
   +--------------------------+
   |  to_int()      <-- TOP   |   token            <- CALL STACK row 1
   +--------------------------+
   low addresses  (stack grows downward on x86-64)
```

The CALL STACK panel lists exactly these rows, top frame first. Each frame
owns its own locals. **Clicking a row changes which frame the VARIABLES panel
shows.** That is the feature; everything else is detail.

---

## Exercise A - step over vs step into

1. Breakpoint on the `std::vector<std::string> fields = split(line, ',');`
   line inside `parse_record`.
2. `F5` to get there.
3. Press `F10`. You stay in `parse_record`; `split` ran at full speed and
   `fields` now has 3 entries. Expand it in VARIABLES.
4. Press `F5` to come back round the loop to the same breakpoint.
5. This time press `F11`. You are now **inside** `split`, with `line` and
   `sep` as parameters and an empty `out`.
6. Press `Shift+F11`. You pop back out to `parse_record`, one line further on.

**When to use which:** `F10` unless you suspect the callee. `F11` is how you
burn an afternoon if you use it reflexively.

---

## Exercise B - read the stack from the bottom

1. Breakpoint on the `return std::stoi(token);` line in `to_int`.
2. `F5`.
3. Look at CALL STACK. Five frames.
4. Click `handle_request`. VARIABLES now shows `total_score`, `count`, `line`.
   The editor jumps to the `parse_record(line)` call. **You are reading a
   caller's state while its callee is still suspended.**
5. Click `main`. You can see the whole `batch` vector.
6. Click back to `to_int` (top frame) before you press `F10` again -
   stepping always applies to the top frame, not the one you selected.

This is how you answer "which input caused this?" when a utility function
fails: do not add print statements upstream, just walk up the stack.

---

## Exercise C - catch the crash with its stack intact

The last record `"dave,55"` has only two fields, so `extract_field` throws.

1. Run with no breakpoints (`F5`). The program prints `FAILED: field index 2...`
   and exits. Useless - the stack is already unwound by the time `catch` runs.
2. Now, **while a debug session is running**, open the BREAKPOINTS panel and
   tick **"C++ Exceptions: Thrown Exceptions"** (in some versions it is listed
   as `std::exception` / "All Exceptions"). Restart with `Ctrl+Shift+F5`.
3. Execution now stops **at the `throw`**, with all five frames still alive.
   Click up the stack: you can see `line = "dave,55"` in `handle_request`.

That is the single highest-value debugging trick in this whole tutorial.
Example 21 goes deeper.

---

## Keyboard set worth memorising

| Key | Action |
|---|---|
| `F5` | Continue / start |
| `F10` | Step Over |
| `F11` | Step Into |
| `Shift+F11` | Step Out |
| `Ctrl+F10` | Run to Cursor (one-shot breakpoint) |
| `F9` | Toggle breakpoint on the current line |
| `Ctrl+Shift+F5` | Restart |
| `Shift+F5` | Stop |

---

## Gotchas a newcomer will hit

- **`F11` into a standard library function.** You land in `<bits/basic_string.h>`
  and panic. Press `Shift+F11` to get out. To stop it happening at all, add
  `"justMyCode"`-style filtering via gdb: in the DEBUG CONSOLE type
  `-exec skip -gfi /usr/include/c++/*/*`.
- **Stepping seems to jump around.** You are debugging an optimised build.
  Check that you launched the Debug target, not an `-O2` one. Example 28.
- **"Step Out" of `main`** ends the program. That is normal.
