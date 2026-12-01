# 03 - Conditional breakpoints, hit counts, and logpoints

**Goal:** stop on the *one* iteration that matters out of 250,000, and learn
to log without recompiling.

---

## The three breakpoint upgrades

Right-click in the gutter (or right-click an existing red dot ->
*Edit Breakpoint...*). You get a small inline editor with a dropdown:

| Mode | You type | Behaviour |
|---|---|---|
| **Expression** | `r.balance_cents < 0` | stops only when the C++ expression is true |
| **Hit Count** | `100000` | stops only on the Nth hit |
| **Log Message** | `id={r.id} bal={r.balance_cents}` | never stops; prints to DEBUG CONSOLE |

Icons in the gutter change accordingly: a red dot with `=` for conditional,
a red dot with a number for hit count, a **diamond** for a logpoint.

---

## Exercise A - find the needle

1. Open `main.cpp`, go to `sum_active_balances`.
2. Right-click the gutter on `if (r.active) {` -> **Add Conditional Breakpoint**.
3. Expression: `r.balance_cents < 0`
4. `F5`.

You stop exactly once. VARIABLES shows:

```
r : {id = 73421, name = "ghost_account", balance_cents = -4200, active = true}
total : <the running total up to that point>
inspected : 73422
```

Compare that with the alternative: a plain breakpoint there, pressing `F5`
73,422 times.

### Conditions that work

Anything GDB can evaluate in the current frame:

```
r.id == 73421
r.name == "ghost_account"            // std::string comparison works
r.balance_cents < 0 && r.active
inspected > 70000 && inspected < 80000
total < 0                            // catch the exact iteration that flips it
strcmp(r.name.c_str(), "ghost_account") == 0
```

### Conditions that will bite you

- Calling a function with side effects (`r.recompute()`): GDB really runs it,
  in your process, every time the line is reached.
- A condition on a line hit tens of millions of times: expect a huge slowdown.
  See "the fast alternative" below.
- A variable not in scope at that line: the breakpoint silently never fires, or
  errors in the console. Check the VARIABLES panel first.

---

## Exercise B - hit counts

1. Right-click the `(void)0;` line -> **Add Conditional Breakpoint** ->
   switch the dropdown to **Hit Count** -> enter `100000`.
2. `F5`. You stop on the 100,000th iteration.

Hit counts answer "is it broken from the start, or does it go wrong partway?"
Bisect with them: stop at 100,000 - looks fine. Stop at 200,000 - broken. Now
you know the window.

---

## Exercise C - logpoints

1. Right-click the gutter on `std::int64_t total = sum_active_balances(...)`
   -> **Add Logpoint**.
2. Message: `about to sum {records.size()} records, first id {records[0].id}`
3. `F5`. Watch DEBUG CONSOLE. The program never paused.

Now the powerful combination - **a conditional logpoint**:

1. Put a logpoint on `if (r.active) {` with the message
   `BAD id={r.id} name={r.name} bal={r.balance_cents}`
2. Edit it again and add the condition `r.balance_cents < 0`.

You now have a filtered trace of 250,000 iterations, with no edit to the
source and no rebuild. On a codebase where a clean build takes 20 minutes,
this capability is worth more than every other debugger feature combined.

---

## The fast alternative when a condition is too slow

A conditional breakpoint stops the process on *every* hit. On a line executed
50 million times, that is minutes of ptrace round-trips. Put the condition in
the source instead and break on the body:

```cpp
if (record.id == 73421) {
    volatile int trap = 1;   // <-- breakpoint HERE, no condition
    (void)trap;
}
```

The CPU evaluates `record.id == 73421` at full native speed and GDB is only
involved once. `volatile` stops the optimiser deleting the line.

Related GDB tricks you can type in the DEBUG CONSOLE:

```
-exec break main.cpp:95 if r.balance_cents < 0
-exec info breakpoints          # list them with hit counts
-exec ignore 2 50000            # skip the next 50000 hits of breakpoint 2
-exec condition 2 r.id == 73421 # change breakpoint 2's condition
-exec delete 2
```

---

## What you learned

Breakpoints are programmable filters, not just stop signs. Learning to express
"the situation I care about" as a condition is the difference between
debugging a loop and being defeated by one.
