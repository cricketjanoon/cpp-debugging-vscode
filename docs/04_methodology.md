# How to actually debug

The tools are the easy part. This is the part that separates someone who
solves a hard bug in an hour from someone who is still on it three days later.

---

## The one-sentence version

> **Debugging is binary search over a space of hypotheses, and your job is to
> keep halving the space with evidence instead of guessing.**

Everything below is a consequence of that.

---

## The loop

```
   OBSERVE  ->  HYPOTHESISE  ->  PREDICT  ->  TEST  ->  (repeat)
      ^                                         |
      +-----------------------------------------+
```

1. **Observe.** What *exactly* is wrong? Not "it crashes" - "it segfaults in
   `apply_discount` with `order == nullptr` when the order id is not in the
   list".
2. **Hypothesise.** One concrete, falsifiable claim. "`find_order` returns
   null and the caller does not check."
3. **Predict.** "If I break on line 112, `o` will be `0x0`."
4. **Test.** Check. The prediction is right or wrong. Either outcome halves
   the space.

The failure mode is skipping steps 2 and 3 and going straight to changing
code. That is not debugging, it is gambling, and it is how a two-hour bug
becomes a two-day bug.

---

## Rule 1: Reproduce it first, reliably

You cannot debug what you cannot reproduce, and you cannot know you fixed
anything if you cannot reproduce it.

Invest in reproduction before you invest in investigation:

- Capture the exact input. Save it to a file, add it as a test.
- Find the minimum case. Delete half the input; still broken? Delete half
  again. Ten minutes of this often reduces a 50 MB file to three lines, and
  those three lines usually tell you the answer by themselves.
- Pin anything non-deterministic: seed the RNG, fix the thread count, fix the
  clock.
- **Write the reproduction down as a test.** It is the only proof your fix
  works, and the only protection against it coming back.

If the bug is rare, increase its rate: more threads than cores, a loaded
machine, a tighter loop, a smaller buffer, a slower disk. You are not trying
to be realistic, you are trying to make the bug common.

---

## Rule 2: Read the error message. All of it.

It sounds insulting. Watch how often it is the answer.

```
free(): invalid next size (fast)
```

That is not "something went wrong in free". It is: *the allocator found its
own metadata for the next block corrupted*, which means *something wrote past
the end of the previous block*. You now know the bug class before you have
opened a debugger.

```
*** stack smashing detected ***
```
A buffer on the stack overran its canary.

```
terminate called after throwing an instance of 'std::out_of_range'
  what(): vector::_M_range_check: __n (which is 10) >= this->size() (which is 0)
```
The index, the size, and the container type, all stated.

```
Segmentation fault (core dumped)
```
"core dumped" means **you have a core file** and can debug the crash
post-mortem (example 27).

Same for exit codes: `139` is `128 + 11` = SIGSEGV. `134` is `128 + 6` =
SIGABRT.

---

## Rule 3: Narrow in space, then in time

A bug has a location and a moment. Find them in that order.

**Space - which code?** Bisect the system:
- Does it happen with the network layer stubbed out? With the cache disabled?
- `git bisect` if it used to work. This is the single most under-used debugging
  tool in existence; it turns "somewhere in 400 commits" into "this one line"
  in about eight compile cycles, mechanically, with no thinking required.
  ```bash
  git bisect start
  git bisect bad HEAD
  git bisect good v2.6.0
  git bisect run ./test-script.sh    # fully automatic
  ```

**Time - which moment?** That is what the debugger is for:
- Line breakpoints answer "what is the state *here*?"
- **Watchpoints answer "*where* did the state become wrong?"** - which is
  usually the question you actually have. See example 09.
- Conditional breakpoints find the one bad iteration out of a million.

---

## Rule 4: Question your assumptions in order of confidence

Bugs hide behind the things you are *most* sure of. When you are stuck, the
answer is almost always inside something you have not checked because
"obviously that's fine".

The checklist, in the order that pays off:

1. **Am I running the code I think I am?** Rebuilt? Right binary? Right
   machine? Right branch? Add a print statement that says `XYZZY` - if it does
   not appear, stop debugging and go fix your build.
2. **Is the input what I think it is?** Print it. All of it. The whole buffer,
   in hex.
3. **Is this function being called at all?** With what arguments? How many
   times?
4. **Does this library do what I think?** Read its documentation again, now
   that you have a specific question.
5. **Is this a compiler/library bug?** Almost never. Put it last and mean it.

Steps 1 and 2 account for an embarrassing share of all "impossible" bugs.

---

## Rule 5: Change one thing at a time

Change three things, see the bug disappear, and you have learned **nothing** -
you do not know which change mattered, whether two of them cancel out, or
whether you merely moved the bug.

Keep a written log while you work:

```
14:02  repro: ./prog --input=big.json  -> segv every time
14:09  bt: crash in apply_discount, o == nullptr
14:11  hypothesis: find_order returns null for id 99999
14:14  confirmed - breakpoint at 112, o = 0x0, id = 99999
14:15  Q: why is 99999 in the input at all?
14:22  because the dedup step writes a sentinel; see parse.cpp:88
```

This feels bureaucratic for ten minutes and saves you on hour three, when you
cannot remember whether you already ruled something out. It is also the
bug-report write-up, already finished.

---

## Rule 6: Use the strongest tool for the bug class

Trying to debug a data race with breakpoints, or a use-after-free by reading
code, is how people lose weeks. Match the tool to the symptom:

| Symptom | Reach for |
|---|---|
| Crash at a plausible address | ASan |
| Crash inside `malloc`/`free` | ASan - the corruption is elsewhere |
| "Works sometimes" | Valgrind `--track-origins=yes`, or TSan |
| A value changes and you cannot find the writer | **a watchpoint** |
| Wrong arithmetic | UBSan |
| Hang, 0% CPU | `thread apply all bt` |
| Hang, 100% CPU | `perf top`, or pause repeatedly and compare stacks |
| Only breaks in release | UBSan - you have undefined behaviour |
| Used to work | `git bisect` |
| Memory grows forever | massif, and RSS over time |

[docs/03_sanitizers_and_valgrind.md](03_sanitizers_and_valgrind.md) has the
full table.

---

## Rule 7: Make the invisible visible

Most C++ bugs are invisible because the information you need is not displayed
anywhere. Fix that:

- **Put invariants in the WATCH panel as booleans.** `i < v.size()`,
  `balance >= 0`, `v.data() == &my_ref`. You are looking for one word changing,
  not comparing two numbers in your head.
- **Instrument the type.** When you cannot tell whether something copies,
  moves, or leaks, give the class print statements and counters. Example 19
  does exactly this and it answers the question in minutes.
- **Keep a breadcrumb buffer.** A fixed-size ring of `char[128]` strings in a
  global, written at key points. It costs nothing, cannot fail, and shows up
  in every core dump. Example 27.
- **Canaries.** A known value next to a buffer; watch whether it survives.
  Example 05.
- **Poison patterns.** `memset` to `0xCD` in debug builds so garbage is
  *recognisable and deterministic* rather than random. Example 13.
- **Name your threads.** One `pthread_setname_np` call turns
  `Thread 7 (LWP 48219)` into `Thread 7 "db-writer"`. Examples 23-25.
- **Expose a `dump_state()` function** in long-running services, callable from
  the debugger and from a signal handler. Example 26.

Every one of these is a small investment made *before* the bug, which pays off
enormously *during* it. Good engineers build this into code as a habit.

---

## Rule 8: When you are stuck

In order:

1. **Re-read the error message**, slowly, including the parts you skipped.
2. **Explain the problem out loud**, to a colleague or to the wall. Half the
   time you solve it mid-sentence - the act of making your reasoning explicit
   exposes the unchecked assumption.
3. **Go back to the last thing you were certain about** and re-verify it. It
   is probably where the mistake is.
4. **Take a break.** Genuinely. The incidence of "solved it in the shower" is
   not a joke; it is what happens when you stop reinforcing a wrong frame.
5. **Write the bug report** you would send to someone else. Forcing yourself
   to state the facts in order frequently reveals the gap.
6. **Question step 1 of rule 4 again.** Are you running the code you think you
   are?

---

## Rule 9: Understand the fix before you apply it

Three questions before you change a line:

1. **Why does this fix it?** If the answer is "I'm not sure, but the symptom
   went away", you have not fixed anything. You have moved it.
2. **Why did the bug exist?** Was it a typo, or a design that makes this class
   of mistake easy? The second deserves a bigger fix.
3. **Where else does this pattern appear?** `grep` for it. Bugs come in
   families; the one you found is rarely the only instance.

And then: **write a test that fails before the fix and passes after.** If you
cannot, you do not understand the bug well enough yet.

---

## Rule 10: Prevention beats debugging, by a lot

The engineers who seem to debug fastest are mostly the ones who have arranged
not to need to. In rough order of value:

1. **`-Wall -Wextra -Werror` at `-O2` in CI.** Free, catches a surprising
   amount, and it is the only tool that runs before the code exists.
2. **ASan + UBSan on the test suite in CI.** Four hours to set up, catches an
   entire bug category forever.
3. **RAII for every resource.** `unique_ptr`, `vector`, `string`,
   `lock_guard`, and one-line wrappers for file handles and sockets. If the
   codebase has no bare `new`, it has no leaks of that kind.
4. **`std::vector`/`std::array`/`std::string`** instead of raw buffers. Most of
   the memory-safety examples in this course are impossible with them.
5. **`{}` on every declaration.** `int n{}; Options o{};` Removes the
   uninitialised-memory category.
6. **One owner for every piece of shared mutable state**, named in a comment
   next to the declaration: `int balance_;  // guarded by m_`.
7. **Assertions on invariants** in debug builds. An assertion that fires is a
   stack trace at the moment of corruption, instead of a wrong answer three
   modules later.
8. **Small functions with narrow interfaces.** A function you can hold in your
   head is a function you can debug.

---

## The anti-patterns

Things that feel like debugging and are not:

- **Changing code to see what happens.** If you cannot say what you expect to
  change, you are not testing a hypothesis.
- **Adding `printf` everywhere.** A few targeted ones are fine. Dozens means
  you are substituting volume for thought - and logpoints (example 03) do the
  same job without a rebuild.
- **Rewriting the function.** You may remove the bug. You will not learn what
  it was, and you will add new ones.
- **"It works now"** after a change you do not understand. The bug is still
  there. It will come back when the timing changes.
- **Adding a `try/catch` or a null check to make the symptom stop.** You have
  hidden the error, not fixed it. Now the corrupt state propagates silently.
- **Blaming the compiler, the OS, or the library.** Approximately never the
  answer. It is in your code, or in your understanding of the contract.
- **Debugging without reproducing.** You cannot confirm the fix.
- **Debugging a build you did not just produce.** See rule 4, step 1.

---

## A worked example, end to end

> **Report:** "The service crashes a few times a day. No pattern."

**Observe.**
```bash
coredumpctl list | tail
coredumpctl info 51204
```
Signal SIGSEGV. Two of the three cores show the crash in different functions.
*Different crash sites from one cause* is the signature of memory corruption,
not a logic bug.

**Hypothesise.** Heap corruption - an overflow or a use-after-free somewhere
unrelated to the crash sites.

**Predict.** If it is heap corruption, ASan will report it at the real line,
and the crash sites will become irrelevant.

**Test.**
```bash
g++ -fsanitize=address -g -O1 ...
ASAN_OPTIONS=detect_stack_use_after_return=1 ./service --replay capture.log
```
```
ERROR: AddressSanitizer: heap-use-after-free on address 0x60300000e018
READ of size 8 at ... in SessionRegistry::report() registry.cpp:88
freed by thread T0 here: SessionRegistry::close() registry.cpp:71
previously allocated: SessionRegistry::add() registry.cpp:63
```

**Understand.** `close()` deletes the Session but leaves the raw pointer in
the vector. Later `report()` walks it. Whether it crashes depends on what
reused the block - hence "no pattern".

**Fix.** `std::vector<std::unique_ptr<Session>>`, and `close()` erases the
element. Removing from the container and freeing the object become the same
operation and cannot be done separately.

**Generalise.** `grep -rn "vector<.*\*>" src/` - four more containers of raw
owning pointers. Convert them all.

**Prevent.** Add the ASan job to CI.

Elapsed: about ninety minutes, most of it the ASan build. Without ASan, the
same bug typically takes days, because every crash site points at innocent
code.

---

## Further reading

- *Debugging* - David J. Agans. Nine rules; this page is downstream of it.
- *Why Programs Fail* - Andreas Zeller. The scientific-method framing, and
  delta debugging, which is automated minimisation.
- The GDB manual, specifically the chapters on watchpoints and Python
  scripting - the two parts nobody reads and everybody needs.
