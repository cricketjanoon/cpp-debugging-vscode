# 16 - Inspecting STL containers, and GDB pretty-printers

**Goal:** read `std::map`, `std::vector`, `std::shared_ptr` and friends in the
debugger as easily as you read an `int` - and know what to do when the
pretty-printers are not loaded.

---

## First, check your setup

Start a debug session, stop at the breakpoint, and in the DEBUG CONSOLE:

```
-exec info pretty-printer
```

You want a long list like:

```
libstdc++-v6
  std::_Bit_reference
  std::deque
  std::map
  std::shared_ptr
  std::string
  std::unique_ptr
  std::vector
  ...
```

If you only see `builtin / mpx_bound128`, jump to **Troubleshooting** below.

The magic that enables them is in `.vscode/launch.json`:

```json
"setupCommands": [
  { "text": "-enable-pretty-printing", "ignoreFailures": true }
]
```

**Put this in every C++ launch config you ever write.** It is the single
largest quality-of-life difference in C++ debugging, and the VS Code template
does not always include it.

---

## Exercise A - the difference, in one line

At the breakpoint:

```
-exec p m
$1 = std::map with 3 elements = {["errors"] = 0, ["hits"] = 17, ["misses"] = 3}
```

Now the same thing raw:

```
-exec p /r m
$2 = {_M_t = {_M_impl = {<std::allocator<std::_Rb_tree_node<...> >> = {...},
      _M_key_compare = {<std::binary_function<...>> = {<No data fields>}},
      _M_header = {_M_color = std::_S_red, _M_parent = 0x41f2c0,
      _M_left = 0x41f290, _M_right = 0x41f320}, _M_node_count = 3}}}
```

Both are correct. One is usable.

`/r` is your escape hatch when you need the internals - debugging the
container itself, or inspecting a structure whose invariants are broken and
whose printer therefore lies or crashes.

---

## Exercise B - tour the VARIABLES panel

Expand each of these and note what the printer gives you:

| Variable | What you should see |
|---|---|
| `vi` | `std::vector of length 8, capacity 8 = {3, 1, 4, ...}` - **note capacity** |
| `vs` | strings, readable, not `_M_dataplus` noise |
| `vb` | `std::vector<bool> of length 4, capacity 64 = {1, 0, 1, 1}` (GCC prints bits as 1/0) |
| `arr` | `std::array of length 4 = {...}` |
| `dq` | `std::deque with 3 elements` |
| `ls` | `std::list` walked for you |
| `m` | `std::map with 3 elements = {["errors"] = 0, ...}` |
| `s` | `std::set with 4 elements = {1, 3, 5, 9}` (sorted) |
| `um` | `std::unordered_map with 2 elements` |
| `q`, `st`, `pq` | the adaptors, showing the underlying container |
| `up` | `std::unique_ptr<Employee> = {get() = 0x...}` - expand to see the object |
| `sp` | `std::shared_ptr<std::string> (use count 2, weak count 1) = {get() = ...}` |
| `opt_set` / `opt_empty` | `std::optional<int> = {[contained value] = 42}` vs `= {[no contained value]}` |
| `var` | `std::variant<...> [index 1] = {"I am a string"}` |
| `tup` | `std::tuple containing = {[0] = 7, [1] = "seven", [2] = 7}` |
| `bits` | `std::bitset = {[2] = 1, [3] = 1, ...}` |
| `org` | nested map of vectors of structs, fully walked |

**`sp` deserves attention.** The printer shows `use count 2, weak count 1`.
That is the refcount, visible without any work, and it is how you debug
`shared_ptr` leaks and cycles (example 20).

**`vi`'s capacity deserves attention.** `length 8, capacity 8` tells you the
next `push_back` will reallocate - and invalidate every reference into it
(example 08).

---

## Exercise C - useful expressions on containers

In WATCH or the DEBUG CONSOLE. Remember GDB really calls these methods:

```
vi.size()
vi.capacity()
vi[3]
vi.front()
vi.back()
vi.empty()
m.size()
m.count("hits")
m["hits"]                     # NOTE: this INSERTS if absent. See the warning.
s.count(5)
up->name
up->skills
sp.use_count()
*sp
org["Engineering"][0].name
org["Engineering"].size()
std::get<1>(tup)
opt_set.has_value()
opt_set.value()
bits.to_ulong()
```

> **Warning:** `m["key"]` on a `std::map` **inserts a default-constructed
> element if the key is absent**. Evaluating it in a WATCH window therefore
> *modifies your program*. Use `m.count(key)` or `m.find(key)` to look without
> touching. This is the most common way people accidentally corrupt state
> while debugging.

### Viewing raw container storage

```
-exec p *vi._M_impl._M_start@vi.size()      # the raw array behind a vector
-exec p vi.data()                           # same address, easier
-exec p *vi.data()@8
```

Useful when the printer is unavailable (optimised build, missing Python) or
when you suspect the container's own bookkeeping is corrupt.

---

## Exercise D - `std::vector<bool>` is not a container of bool

```
-exec p vb
$ = std::vector<bool> of length 4, capacity 64 = {true, false, true, true}

-exec p vb[0]
$ = {_M_p = 0x41f3a0, _M_mask = 1}       <-- a PROXY, not a bool
```

`std::vector<bool>` is a bit-packed specialisation. `operator[]` returns a
proxy object, not `bool&`. That is why:

- `bool& r = vb[0];` does not compile
- `auto x = vb[0];` gives you a *proxy*, not a `bool` - and the proxy dangles
  if the vector dies
- the address of an element does not exist

The debugger showing `_M_p` and `_M_mask` is your clue. Use
`std::vector<char>`, `std::deque<bool>` or `std::bitset` when you want real
addressable booleans.

---

## Exercise E - the nested case

```
-exec p org
$ = std::map with 2 elements = {
  ["Design"] = std::vector of length 1, capacity 1 = {{
      id = 3, name = "Zaha", department = "Design", salary = 110000,
      skills = std::vector of length 2, capacity 2 = {"CAD", "Sketch"}}},
  ["Engineering"] = std::vector of length 2, capacity 2 = {...}}
```

Printers compose. A map of vectors of structs containing vectors of strings
prints correctly all the way down, and the VARIABLES panel lets you expand it
level by level.

Control the depth and volume when it gets large:

```
-exec set print elements 20      # only first 20 elements (default 200)
-exec set print elements 0       # unlimited - careful with big data
-exec set print repeats 5        # collapse "<repeats 1000 times>"
-exec set print array on         # one element per line
-exec set print null-stop on     # stop char arrays at the first NUL
-exec set print static-members off
```

---

## Troubleshooting: "my containers print as garbage"

Work down this list.

**1. Is `-enable-pretty-printing` in your launch config?**
Most common cause. Add the `setupCommands` block shown above.

**2. Does your GDB have Python?**
```bash
gdb -q -batch -ex "python print('ok')"
```
If this fails, your GDB was built without Python and cannot run printers at
all. Install a full `gdb` package.

**3. Are the libstdc++ printers installed?**
They ship in `libstdc++-devel` / `gcc-gdb-plugin` / `libstdc++6-*-dbg`
depending on distribution. Check:
```bash
find / -name "printers.py" -path "*libstdcxx*" 2>/dev/null
```

**4. Is auto-load blocked?**
GDB refuses to auto-load scripts from directories it does not trust:
```
-exec show auto-load safe-path
-exec info auto-load
```
Fix by adding to `~/.gdbinit`:
```
set auto-load safe-path /
```
(or a narrower path you trust).

**5. Load them by hand** if all else fails - put this in `~/.gdbinit`:
```python
python
import sys
sys.path.insert(0, '/usr/share/gcc-8/python')   # adjust for your GCC
from libstdcxx.v6.printers import register_libstdcxx_printers
register_libstdcxx_printers(None)
end
```

**6. Mismatched versions.** Printers from GCC 13 shown against a binary built
with GCC 8 may crash or print nonsense, because the internal field names
changed. Match them.

---

## Writing your own pretty-printer

For your project's core types this is a one-hour investment that pays off for
years. A minimal example for the `Employee` struct in this file:

```python
# employee_printer.py
import gdb.printing

class EmployeePrinter:
    def __init__(self, val):
        self.val = val
    def to_string(self):
        return "Employee #%d %s (%s) $%.0f" % (
            int(self.val['id']),
            self.val['name'],
            self.val['department'],
            float(self.val['salary']))
    def children(self):
        yield 'skills', self.val['skills']

def build_pp():
    pp = gdb.printing.RegexpCollectionPrettyPrinter("myproject")
    pp.add_printer('Employee', '^Employee$', EmployeePrinter)
    return pp

gdb.printing.register_pretty_printer(gdb.current_objfile(), build_pp())
```

Load it in your launch config:

```json
"setupCommands": [
  { "text": "-enable-pretty-printing" },
  { "text": "source ${workspaceFolder}/.gdb/employee_printer.py" }
]
```

Teams that do this for their handle types, IDs, timestamps and protocol
structs debug visibly faster than teams that do not.

---

## What you learned

- `-enable-pretty-printing` is mandatory, not optional.
- `p /r` gets you the raw truth when you need it.
- `sp.use_count()` and `v.capacity()` are visible for free, and both answer
  real questions.
- `m["key"]` in a watch window mutates your program.
- `std::vector<bool>` is a trap with a proxy at the bottom of it.
