# 29 - Arguments, environment, stdin, files and exit codes

**Goal:** configure a debug session so the program actually runs the way it
does in your shell. This is the unglamorous half of debugging that blocks
everything else.

---

## The launch.json fields that matter

```json
{
  "name": "C++: Debug with args + stdin (example 29)",
  "type": "cppdbg",
  "request": "launch",
  "program": "${workspaceFolder}/build/bin/29_args_env_stdin_io",
  "args": ["--mode", "sum", "7", "11", "oops", "13"],
  "cwd": "${workspaceFolder}/examples/29_args_env_stdin_io",
  "environment": [
    { "name": "TUTORIAL_LOG_LEVEL", "value": "debug" },
    { "name": "TUTORIAL_USER", "value": "student" }
  ],
  "console": "integratedTerminal",
  "stopAtEntry": true,
  "MIMode": "gdb"
}
```

This configuration is already in your `.vscode/launch.json`.

| Field | What it controls | The mistake people make |
|---|---|---|
| `args` | `argv[1..]` | writing `["--mode sum"]` - one arg with a space |
| `cwd` | working directory | leaving it as `${workspaceFolder}` so relative paths break |
| `environment` | extra env vars | assuming your `.bashrc` exports are inherited (they are not) |
| `envFile` | env vars from a file | - |
| `console` | where stdio goes | leaving the default, so `std::cin` fails |
| `stopAtEntry` | break at `main` | - |

---

## Exercise A - inspect argv properly

1. Run **"C++: Debug with args + stdin (example 29)"**. `stopAtEntry` is on,
   so you stop at the first line of `main`.
2. DEBUG CONSOLE:

```
-exec p argc
$1 = 6

-exec p argv[0]
$2 = 0x7ffd... "/home/.../build/bin/29_args_env_stdin_io"

-exec p *argv@argc
$3 = {0x7ffd... "/home/.../29_args_env_stdin_io",
      0x7ffd... "--mode", 0x7ffd... "sum",
      0x7ffd... "7", 0x7ffd... "11",
      0x7ffd... "oops", 0x7ffd... "13"}
```

**`p *argv@argc` is the command to remember.** It prints the whole argument
array in one line instead of six separate `p argv[i]` calls.

```
-exec p argv[argc]
$4 = 0x0
```

`argv[argc]` is **always** `nullptr`. That is guaranteed by the standard and
is how `execve` and friends find the end of the list.

---

## Exercise B - find the parser bug

The arguments include `"oops"`, which `std::stol` cannot parse.

1. In the BREAKPOINTS panel, tick **C++: on throw** (example 21).
2. Restart.
3. You stop inside `std::stol`, with the CALL STACK showing `parse_args`.
4. Click the `parse_args` frame:
   ```
   arg = "oops"
   i   = 5
   ```

Found in three clicks. Without "on throw" you get
`terminate called after throwing an instance of 'std::invalid_argument'` and
no context at all.

The fix:

```cpp
try {
    cfg.numbers.push_back(std::stol(arg));
} catch (const std::exception&) {
    errors.push_back("not a number: " + arg);
}
```

---

## Exercise C - the working directory

The program tries to open `sample_input.txt` with a **relative** path.

1. Run with `"cwd": "${workspaceFolder}/examples/29_args_env_stdin_io"`:
   ```
   read sample_input.txt: first line = "first line of the sample input"
   ```
2. Change `cwd` to `"${workspaceFolder}"` and run again:
   ```
   could NOT open sample_input.txt - wrong cwd!
   ```

> **"It works in the terminal but not under the debugger" is `cwd` about 80%
> of the time.** Check it first, always:
> ```
> -exec shell pwd
> -exec p (char*)getcwd(0,0)
> ```

A useful habit in your own programs: log the working directory and the
resolved path of every config file at startup. It makes this class of problem
self-diagnosing.

---

## Exercise D - the environment

```
-exec p (char*)getenv("TUTORIAL_LOG_LEVEL")
$1 = 0x7ffd... "debug"

-exec p (char*)getenv("NOT_SET")
$2 = 0x0                    <-- getenv returns NULL, not ""
```

**`std::string(getenv("X"))` when `X` is unset is undefined behaviour.**
`std::string` constructed from `nullptr` crashes or corrupts. Always:

```cpp
const char* v = std::getenv(name);
std::string value = v ? v : default_value;
```

Dump the whole environment:

```
-exec p *environ@60
-exec shell env | sort
```

### Why your shell's variables are missing

VS Code's debug session inherits the environment **of the VS Code process**,
not of your interactive shell. Variables exported in `.bashrc` are usually
*not* there (`.bashrc` runs for interactive shells only; VS Code may have been
launched from a desktop session).

Solutions:
1. Put them in `"environment"` in launch.json.
2. Use `"envFile": "${workspaceFolder}/.env"` with a `KEY=value` file.
3. Launch VS Code from a terminal that already has them (`code .`).
4. Put them in `.profile` rather than `.bashrc`, so login shells get them.

---

## Exercise E - stdin and `console`

1. Set `"args": ["--mode", "interactive"]`.
2. With `"console": "internalConsole"` (the default), run it:
   ```
   isatty(stdin) = 0  (a pipe/file - or no terminal at all)
   getline FAILED - there is no terminal.
   ```
3. Change to `"console": "integratedTerminal"` and run again. A terminal tab
   opens, `isatty` is 1, and you can type.

| `console` value | stdin | stdout | When |
|---|---|---|---|
| `internalConsole` (default) | **none** | DEBUG CONSOLE | non-interactive programs |
| `integratedTerminal` | real TTY | VS Code terminal | **anything interactive** |
| `externalTerminal` | real TTY | a separate window | full-screen TUIs, ncurses |

> **Set `"console": "integratedTerminal"` by default in your C++ configs.**
> The only thing you lose is having the output inside the DEBUG CONSOLE
> alongside GDB's messages. The thing you gain is a program that behaves like
> it does in real life.

### Redirecting stdin from a file

`cppdbg` has no built-in option for this, and `"args": ["<", "file"]` does
**not** work (no shell is involved - the `<` becomes a literal argument).

Options, best first:

1. **Make your program accept a filename argument.** `--file input.txt`
   instead of relying on redirection. Designing for testability *is*
   designing for debuggability, and this is the cleanest answer.
2. **Run it in the integrated terminal yourself**, then attach (example 26):
   ```bash
   ./build/bin/prog < input.txt
   ```
3. **Use a `setupCommands` entry** (works with some GDB/MI versions):
   ```json
   "setupCommands": [ { "text": "set args < input.txt" } ]
   ```
4. **`pipeTransport`** with a shell wrapper - powerful but fiddly.

---

## Exercise F - output buffering, the silent killer

Run the program and look at the ordering of `std::cout` and `std::cerr`
output. They may be interleaved differently depending on `console`.

### The rules

| Stream | Buffering when connected to a **terminal** | to a **pipe** |
|---|---|---|
| `stdout` / `std::cout` | line buffered | **fully buffered (4 KB)** |
| `stderr` / `std::cerr` | unbuffered | **unbuffered** |

The DEBUG CONSOLE is a pipe. So:

```cpp
std::cout << "about to call dangerous_thing\n";
dangerous_thing();     // crashes
```

The message **never appears** - it died in the buffer. You conclude the crash
happened earlier than it did, and debug the wrong function.

### The fixes

```cpp
// 1. Use cerr for anything diagnostic
std::cerr << "about to call dangerous_thing\n";

// 2. Flush explicitly
std::cout << "message" << std::endl;    // endl = '\n' + flush
std::cout << "message\n" << std::flush;

// 3. Disable buffering entirely at startup (debug builds)
std::setvbuf(stdout, nullptr, _IONBF, 0);

// 4. Tie them so cout flushes before cerr writes
std::cerr.tie(&std::cout);
```

And in launch.json, `"console": "integratedTerminal"` gives a real TTY, which
means line buffering rather than block buffering.

> **`std::endl` vs `'\n'`:** `endl` flushes, `'\n'` does not. In a hot loop
> `endl` is a performance bug (a syscall per line). In diagnostic output it is
> exactly what you want. Know which you are writing.

---

## Exit codes

```bash
./build/bin/29_args_env_stdin_io --mode sum 7 11 13
echo $?                # 0
```

In the DEBUG CONSOLE you see:
```
The program 'xyz' has exited with code 0 (0x00000000).
```

Conventions worth following:

| Code | Meaning |
|---|---|
| `0` | success |
| `1-125` | your application's errors |
| `126` | found but not executable |
| `127` | command not found |
| `128+N` | killed by signal N (`139` = `128+11` = SIGSEGV, `134` = SIGABRT) |

**`139` means segfault** and `134` means abort. Recognising those two numbers
in CI output saves you opening the logs.

Under the debugger:
```
-exec info inferiors
-exec p $_exitcode
-exec p $_exitsignal
```

---

## Debugging a program you normally launch via a script

Common for services started by `systemd`, `docker run`, or a wrapper shell
script. Two approaches:

**1. Reproduce the environment in launch.json.**

```bash
# capture the real environment of a running instance
tr '\0' '\n' < /proc/<pid>/environ > /tmp/env.txt
cat /proc/<pid>/cmdline | tr '\0' ' '   # the real argv
pwdx <pid>                               # the real cwd
```

Then transcribe into `args`, `cwd`, `envFile`.

**2. Let the script start it and attach** (example 26). Often easier. Add a
sleep or an env-controlled wait at the start of `main` so you have time:

```cpp
if (std::getenv("WAIT_FOR_DEBUGGER")) {
    std::cerr << "PID " << getpid() << " waiting for debugger...\n";
    std::raise(SIGSTOP);        // resume with: kill -CONT <pid>
}
```

---

## Checklist

- [ ] `args` is a list of individual arguments, not one string with spaces
- [ ] `cwd` matches where the program normally runs
- [ ] `"console": "integratedTerminal"` for anything that reads stdin
- [ ] Every `getenv` result is null-checked
- [ ] Diagnostic output goes to `std::cerr`, not `std::cout`
- [ ] `p *argv@argc` is in your muscle memory
- [ ] You recognise exit code 139 (SIGSEGV) and 134 (SIGABRT)
