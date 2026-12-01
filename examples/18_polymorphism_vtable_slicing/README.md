# 18 - Polymorphism: vtables, dynamic type, slicing, virtual destructors

**Goal:** see the vtable mechanism in the debugger, and recognise the four
bugs it produces - slicing, missing virtual destructor, virtual calls in
constructors, and a corrupted vptr.

---

## The mechanism, in the debugger

Every object of a polymorphic class starts with a hidden **vptr** pointing at
its class's **vtable** of function pointers.

Prove it. Breakpoint anywhere after `Circle c(3.0);` and run:

```
-exec p sizeof(Shape)
-exec p sizeof(Circle)
-exec p *(void**)&c
$3 = (void *) 0x404d40 <vtable for Circle+16>

-exec info symbol *(void**)&c
vtable for Circle + 16 in section .data.rel.ro

-exec x/4a *(void**)&c
0x404d40 <vtable for Circle+16>: 0x401f3c <Circle::~Circle()>  0x401fa8 <Circle::~Circle()>
0x404d50 <vtable for Circle+32>: 0x402044 <Circle::area() const> 0x4020a0 <Circle::describe() const>

-exec p c._vptr.Shape
```

You are looking at the actual dispatch table. `area()` is entry 2. A virtual
call is two loads and an indirect jump; there is nothing mystical about it.

Other useful GDB commands here:

```
-exec info vtbl c          # GDB prints the whole vtable, decoded
-exec ptype /o Circle      # full layout, including the __vptr field
-exec p typeid(c).name()
```

---

## Setting: `set print object on`

This one changes your life when working with class hierarchies.

```
-exec set print object off     # default
-exec p base
$1 = (Shape *) 0x7ffd3c2a9b40

-exec set print object on
-exec p base
$2 = (Circle *) 0x7ffd3c2a9b40      <-- the REAL type
```

With it on, the debugger reads the vptr and tells you what the object
*actually is*, not what the pointer is declared as. Add it to your launch
config's `setupCommands`:

```json
{ "text": "set print object on", "ignoreFailures": true }
```

---

## Bug 1 - slicing

```cpp
void print_area_sliced(Shape s)        // by VALUE
void print_area_correct(const Shape& s) // by REFERENCE
```

Run the program. The same `Circle` gives:

```
by ref   : circle r=3.000000  area=28.2743
by value : generic shape       area=0
```

### What happened

`Shape s = c;` invokes `Shape`'s copy constructor. It copies only the `Shape`
sub-object. `s` is a `Shape`, with `Shape`'s vptr. The `Circle` part - the
radius, the overrides - never existed in `s`.

### See it

1. Breakpoint inside `print_area_sliced`.
2. `-exec set print object on`
3. `-exec p s` -> a `Shape`, not a `Circle`.
4. `-exec p *(void**)&s` -> `vtable for Shape`, not `vtable for Circle`.

### Prevent it

- **Pass polymorphic types by `const&` or by pointer. Never by value.**
- Make the base class non-copyable, which turns slicing into a compile error:
  ```cpp
  class Shape {
  protected:
      Shape(const Shape&)            = default;
      Shape& operator=(const Shape&) = default;
  public:
      virtual ~Shape() = default;
  };
  ```
- Or make the base abstract (`virtual double area() const = 0;`) - you cannot
  instantiate it, so you cannot slice into it.
- `-Wextra` does not catch this. There is no warning. Only discipline.

---

## Bug 2 - a container of base objects

```cpp
std::vector<Shape> shapes;      // every element is sliced on insertion
```

Output: total area `0`, when it should be ~24.6.

Expand `shapes` in VARIABLES: three `Shape` objects, no radius, no width.

**Polymorphism requires indirection.** The only correct containers are:

```cpp
std::vector<std::unique_ptr<Shape>>   // owning, most common
std::vector<std::shared_ptr<Shape>>   // when ownership is genuinely shared
std::vector<Shape*>                   // non-owning observers only
std::vector<std::variant<Circle, Rectangle>>  // closed set, no heap
```

---

## Bug 3 - the missing virtual destructor

```cpp
Shape* p = new Circle(5.0);
delete p;                       // only ~Shape runs
```

Output shows `~Shape(circle)` and **no `~Circle`**. Any resource the `Circle`
owned - a string, a file handle, a socket - leaks.

Formally it is undefined behaviour: `delete` on a base pointer whose static
type has a non-virtual destructor. In practice the derived destructor is
skipped and the allocator may be told the wrong size.

### ASan catches exactly this

```bash
./build/bin/18_polymorphism_vtable_slicing_san
```

```
ERROR: AddressSanitizer: new-delete-type-mismatch on 0x60700000dfa0
  object passed to delete has wrong type:
  size of the allocated type:   56 bytes;
  size of the deallocated type: 40 bytes.
```

### The rule

> **Any class that is ever deleted through a base pointer needs a virtual
> destructor.** In practice: if a class has *any* virtual function, give it
> `virtual ~Class() = default;`.

The alternative, for a base you do not intend to delete polymorphically, is a
**protected non-virtual destructor** - which makes `delete base_ptr` a compile
error.

GCC warns with `-Wnon-virtual-dtor` (or `-Weffc++`). Turn it on.

---

## Bug 4 - virtual calls in constructors and destructors

Look at the construction output:

```
Shape ctor: describe() -> generic shape      <-- NOT "circle r=3"
Circle ctor: describe() -> circle r=3.000000
```

During `Shape`'s constructor, the object **is** a `Shape` - the `Circle` part
has not been constructed yet, so calling `Circle::describe()` would read
uninitialised members. The language therefore sets the vptr to `Shape`'s
vtable while `Shape`'s constructor runs, and updates it to `Circle`'s as
`Circle`'s constructor begins.

The same happens in reverse during destruction.

### Watch it live

1. Breakpoint on the `std::cout` line inside `Shape`'s constructor.
2. `-exec p *(void**)this` -> `vtable for Shape`.
3. Breakpoint on the `std::cout` line inside `Circle`'s constructor.
4. `-exec p *(void**)this` -> `vtable for Circle`.

**The vptr changes during construction**, and you just watched it happen.

### Consequence

Never call a virtual function from a constructor or destructor expecting
polymorphic behaviour. If you need "initialise then configure", use a
two-phase factory function:

```cpp
template <class T, class... A>
std::unique_ptr<T> make_shape(A&&... a) {
    auto p = std::make_unique<T>(std::forward<A>(a)...);
    p->on_constructed();     // now fully constructed; virtual works
    return p;
}
```

Calling a **pure** virtual from a constructor is worse: it terminates with
"pure virtual method called".

---

## Bug 6 - a corrupted vptr

This is how memory corruption usually *presents* in C++ code.

1. Breakpoint in `bug_corrupted_vptr` after the corruption line.
2. ```
   -exec p *(void**)c
   $1 = (void *) 0xdeadbeef
   -exec info symbol *(void**)c
   No symbol matches.
   ```
3. Uncomment the `c->area()` call, rebuild, and run. You get SIGSEGV (or
   SIGILL) **inside what looks like an ordinary method call**, with a call
   stack that shows `??` frames or nonsense.

### The diagnostic habit

> When a crash happens on a virtual call, or the stack contains `??`, check
> the vptr first:
> ```
> -exec p *(void**)this
> -exec info symbol *(void**)this
> ```
> If it does not resolve to `vtable for SomeClass`, you have memory
> corruption, not a logic bug. Stop reading the crashing function - it is the
> victim, not the culprit.

Common causes of a corrupted vptr, in order of likelihood:

1. **Use-after-free** - the allocator wrote its free-list pointer into the
   first 8 bytes of the block. A freed object's vptr is very often a heap
   address instead of a `.rodata` address. That mismatch is itself the clue.
2. **Buffer overflow** from the object *before* this one.
3. **Writing through a dangling or wrong-type pointer.**
4. **Memcpy'ing over a polymorphic object** - `memset(&obj, 0, sizeof obj)` on
   a class with virtuals destroys the vptr. Never memset a non-trivial type.

---

## `dynamic_cast` and RTTI in the debugger

```
-exec p typeid(*base).name()
$1 = "6Circle"              # mangled

-exec p dynamic_cast<Circle*>(base)
$2 = (Circle *) 0x7ffd...   # non-null: it really is a Circle

-exec p dynamic_cast<Rectangle*>(base)
$3 = (Rectangle *) 0x0      # null: it is not
```

`dynamic_cast` from the debugger is a safe, definitive way to answer "what is
this object really?" without trusting a vptr you may not be able to read.

Demangle names with `c++filt`:
```bash
echo "6Circle" | c++filt -t
```

---

## Checklist

- [ ] Every polymorphic base has `virtual ~Base() = default;`
- [ ] `-Wnon-virtual-dtor` is enabled and clean
- [ ] Polymorphic parameters are `const&` or pointers, never by value
- [ ] Containers hold `unique_ptr<Base>`, never `Base`
- [ ] No virtual calls in constructors or destructors
- [ ] `set print object on` is in your launch config
- [ ] On any vtable-dispatch crash, check the vptr before anything else
