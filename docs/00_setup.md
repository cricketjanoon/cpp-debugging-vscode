# Setup, configuration, and what to do when the debugger will not start

---

## 1. Install

### Compiler and debugger

```bash
# RHEL / CentOS / Fedora
sudo dnf install -y gcc-c++ gdb cmake make valgrind
sudo dnf install -y libasan libubsan libtsan liblsan    # sanitizer runtimes

# Debian / Ubuntu
sudo apt install -y g++ gdb cmake make valgrind
# sanitizer runtimes ship inside g++ on Debian/Ubuntu
```

Verify:

```bash
g++ --version
gdb --version
gdb -q -batch -ex "python print('python ok')"    # pretty-printers need this
```

If the last command fails, your GDB was built without Python and cannot run
pretty-printers. Install a full `gdb` package.

### VS Code extensions

Only one is required:

| Extension | ID | Why |
|---|---|---|
| **C/C++** | `ms-vscode.cpptools` | the debugger itself, plus IntelliSense |
| CMake Tools | `ms-vscode.cmake-tools` | optional: build/configure from the UI |
| C/C++ Extension Pack | `ms-vscode.cpptools-extension-pack` | bundles the above |

Install from the Extensions panel (`Ctrl+Shift+X`), or:

```bash
code --install-extension ms-vscode.cpptools
```

> **Not needed:** CodeLLDB, unless you prefer LLDB. The configurations in this
> repository use `cppdbg` + GDB, which is the right default on Linux.

---

## 2. Build

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j
```

From the UI: `Ctrl+Shift+B` runs the default build task.

The binaries land in `build/bin/<example-name>`, matching each example's
directory name. The launch configurations depend on that layout.

---

## 3. `launch.json`, field by field

This file lives in `.vscode/launch.json` and defines every way a debug session
can start. Open it alongside this page.

### The essential fields

```jsonc
{
  "name": "C++: Debug current example",   // what shows in the dropdown
  "type": "cppdbg",                        // the C/C++ extension's debugger
  "request": "launch",                     // "launch" or "attach"
  "program": "${workspaceFolder}/build/bin/${fileDirnameBasename}",
  "args": [],                              // argv[1..], one string per argument
  "stopAtEntry": false,                    // break on the first line of main
  "cwd": "${fileDirname}",                 // working directory for the program
  "environment": [],                       // extra environment variables
  "externalConsole": false,                // legacy; prefer "console"
  "MIMode": "gdb",                         // the underlying debugger
  "miDebuggerPath": "/usr/bin/gdb",        // which gdb binary
  "preLaunchTask": "build current example",// a task from tasks.json
  "setupCommands": [ /* raw gdb commands */ ]
}
```

| Field | Notes |
|---|---|
| `program` | **Must be an absolute path to an existing binary.** The single most common cause of "it does nothing" is a stale or wrong path. |
| `args` | A list of individual arguments. `["--mode sum"]` is **one** argument containing a space, which is almost never intended. |
| `cwd` | Relative paths in your program resolve against this. If your program cannot find its config under the debugger but can from the shell, this is why. |
| `environment` | VS Code does **not** inherit your `.bashrc` exports. Put what you need here, or use `envFile`. |
| `console` | `internalConsole` (default, **no stdin**), `integratedTerminal` (real TTY - use this for anything interactive), `externalTerminal`. |
| `stopAtEntry` | Useful for inspecting `argc`/`argv` and for programs that crash during startup. |
| `preLaunchTask` | Guarantees you never debug a stale binary. Always set one. |
| `coreDumpPath` | Post-mortem mode: open a core file instead of running. Example 27. |
| `processId` | Attach mode: `"${command:pickProcess}"` gives a picker. Example 26. |

### `setupCommands` - the part people omit and should not

These are raw GDB commands run before your program starts. **Put these in
every C++ configuration you ever write:**

```json
"setupCommands": [
  {
    "description": "Enable pretty-printing for gdb",
    "text": "-enable-pretty-printing",
    "ignoreFailures": true
  },
  { "text": "set print pretty on",  "ignoreFailures": true },
  { "text": "set print object on",  "ignoreFailures": true },
  { "text": "skip -gfi /usr/include/c++/*/*", "ignoreFailures": true }
]
```

What each one buys you:

| Command | Effect |
|---|---|
| `-enable-pretty-printing` | `std::vector`/`map`/`string` print as values instead of internal pointers. **Without this, STL debugging is miserable.** (Example 16) |
| `set print pretty on` | multi-line struct layout - different setting, confusingly similar name |
| `set print object on` | shows the *dynamic* type of a polymorphic pointer (Example 18) |
| `skip -gfi ...` | `F11` stops dropping you into `<bits/stl_vector.h>` |

`"ignoreFailures": true` means a command unsupported by your GDB version does
not abort the session.

### Useful VS Code variables

| Variable | Expands to |
|---|---|
| `${workspaceFolder}` | the opened folder |
| `${file}` | the open file's full path |
| `${fileDirname}` | the open file's directory |
| `${fileDirnameBasename}` | just the name of that directory - **this is what makes "F5 debugs whatever example I have open" work** |
| `${fileBasenameNoExtension}` | the open file's name without extension |
| `${command:pickProcess}` | shows a process picker |
| `${input:yourInputId}` | prompts, using the `inputs` section |

If `${fileDirnameBasename}` is unsupported in your VS Code version, use the
**"C++: Debug example by name (prompt)"** configuration, which asks you to type
the target name.

---

## 4. `tasks.json`

A task is a named command line. `preLaunchTask` in `launch.json` runs one
before debugging, so you never debug a stale binary.

```jsonc
{
  "label": "build current example",
  "type": "shell",
  "command": "cmake --build build --target ${fileDirnameBasename} -j",
  "problemMatcher": "$gcc"      // parses compiler output into the PROBLEMS panel
}
```

`"problemMatcher": "$gcc"` is what makes compiler errors clickable in the
PROBLEMS panel. Always set it on a build task.

Run any task with `Ctrl+Shift+P` -> *Tasks: Run Task*. This repository's
tasks include Valgrind memcheck and helgrind runs for the file you have open.

---

## 5. `c_cpp_properties.json` and IntelliSense

IntelliSense (red squiggles, go-to-definition, autocomplete) is **separate**
from the debugger. The cleanest configuration is to point it at the
`compile_commands.json` that CMake generates:

```json
{
  "configurations": [{
    "name": "Linux",
    "compileCommands": "${workspaceFolder}/build/compile_commands.json",
    "compilerPath": "/usr/bin/g++",
    "cppStandard": "c++17",
    "intelliSenseMode": "linux-gcc-x64"
  }],
  "version": 4
}
```

With `set(CMAKE_EXPORT_COMPILE_COMMANDS ON)` in `CMakeLists.txt` (already set
here), every include path and flag is picked up automatically. You never have
to maintain an `includePath` list by hand.

> If IntelliSense shows errors but the build succeeds, it is an IntelliSense
> configuration problem, not a code problem. Check `compile_commands.json`
> exists and re-run `C/C++: Reset IntelliSense Database` from the command
> palette.

---

## 6. Troubleshooting: the debugger will not start

Work down this list. It covers essentially every case.

### "Unable to start debugging. Program path ... does not exist."

The `program` path is wrong or the binary was not built.

```bash
ls -la build/bin/
cmake --build build -j
```

Check that `${fileDirnameBasename}` resolves to a real target name - the
directory name of the file you have open must match a CMake target.

### Breakpoints are hollow/grey circles and never hit

A hollow circle means "the debugger could not bind this to an address".

1. **Built without `-g`?** `file build/bin/01_breakpoints_basics` should say
   `with debug_info, not stripped`.
2. **Debugging a different binary than you edited.** Rebuild. Always use a
   `preLaunchTask`.
3. **Optimised build** - the line may have generated no code. Example 28.
4. **The source path in the debug info does not match your open file.** Happens
   with containers, remote builds, and copied source trees. Fix with
   `sourceFileMap`:
   ```json
   "sourceFileMap": { "/build/path/in/container": "${workspaceFolder}" }
   ```
5. **Code in a shared library not yet loaded.** Set
   `"stopAtEntry": true`, let it load, then set the breakpoint.

### "ptrace: Operation not permitted" when attaching

The Yama security policy. See example 26.

```bash
cat /proc/sys/kernel/yama/ptrace_scope    # 1 = descendants only
sudo sysctl kernel.yama.ptrace_scope=0    # temporary
sudo setcap cap_sys_ptrace+ep /usr/bin/gdb  # better: gdb only
```

In containers, add `--cap-add=SYS_PTRACE`.

### Containers print as `_M_impl` garbage

Pretty-printers are not loaded. Add `-enable-pretty-printing` to
`setupCommands`. Full troubleshooting in
[example 16](../examples/16_stl_containers_pretty_printers/README.md).

### Variables show `<optimized out>`

You are debugging an optimised binary. Expected, not an error. See
[example 28](../examples/28_optimized_build/README.md).

### The program reads `std::cin` and immediately fails

Set `"console": "integratedTerminal"`. See
[example 29](../examples/29_args_env_stdin_io/README.md).

### Output from `std::cout` goes missing before a crash

Buffering. Use `std::cerr`, or `std::endl`, or
`"console": "integratedTerminal"`. See example 29.

### Stepping jumps to unexpected lines

Optimised build (example 28), or you are stepping a different thread than you
think (example 23), or template/inline code with merged line info.

### The debug session hangs on start

- A `preLaunchTask` that never finishes (a watch/serve task). Add
  `"isBackground": true` and a `problemMatcher` with a `background` section, or
  use a one-shot build task.
- GDB waiting for a terminal that does not exist - set `console`.

### "unable to open 'raise.c'" or similar

GDB is trying to show you the source of a C library function. Harmless. Press
`Shift+F11` to step out, or add the `skip` setupCommand.

---

## 7. Remote and container debugging

- **Remote SSH:** install the *Remote - SSH* extension and open the folder on
  the remote host. Everything in this repository then works unchanged, because
  the C/C++ extension runs server-side.
- **Docker:** the *Dev Containers* extension, same story. Add
  `"capAdd": ["SYS_PTRACE"]` and `"securityOpt": ["seccomp=unconfined"]` to
  `devcontainer.json` so ptrace works.
- **gdbserver**, for an embedded target or a machine with no VS Code:
  ```bash
  # on the target
  gdbserver :2345 ./myprogram
  ```
  ```json
  {
    "name": "Remote gdbserver",
    "type": "cppdbg",
    "request": "launch",
    "program": "${workspaceFolder}/build/bin/myprogram",  // local copy, same build
    "miDebuggerServerAddress": "target-host:2345",
    "MIMode": "gdb",
    "miDebuggerPath": "/usr/bin/gdb-multiarch",
    "sourceFileMap": { "/build/dir/on/target": "${workspaceFolder}" }
  }
  ```
  The local binary must be the **same build** as the one on the target, or the
  symbols will not match.
