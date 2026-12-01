# 15 - Floating point: why 0.1 + 0.2 != 0.3, and how to debug it

**Goal:** stop being surprised by floating point, learn to inspect the actual
bits in the debugger, and know which tool catches a NaN at its source.

---

## The one fact

A `double` is `sign x mantissa x 2^exponent` with a 52-bit mantissa. It can
represent fractions with power-of-two denominators exactly. `0.1` is not one
of those, exactly as `1/3` is not representable in decimal.

```
double x = 0.1;
```

stores

```
0.1000000000000000055511151231257827021181583404541015625
```

Everything in this example follows from that.

---

## Exercise A - see the bits in the debugger

1. Breakpoint on the first `dissect("0.1", 0.1);` in `main`.
2. In the DEBUG CONSOLE:

```
-exec p 0.1
$1 = 0.10000000000000001

-exec p/x 0.1
$2 = 0x1                      # careful - this converts to int first!

-exec p/x *(unsigned long*)&d
$3 = 0x3fb999999999999a       # the actual bits

-exec printf "%.60f\n", 0.1
0.100000000000000005551115123125782702118158340454101562500000
```

> **Gotcha:** `p/x some_double` converts the value to an integer and prints
> *that* in hex. To see the raw bits you must reinterpret the memory:
> `p/x *(unsigned long*)&x`, or use `x/gx &x`.

Useful GDB formats for floats:

```
-exec p/f  bits_as_int        # interpret an integer's bits as a float
-exec x/gf &x                 # examine as a 64-bit float
-exec x/gx &x                 # examine as 64-bit hex
-exec p (float)x              # see what precision you lose in a float
```

### VS Code WATCH equivalents

```
x
x - 0.1
x == 0.1
*(unsigned long*)&x,x
std::isnan(x)
```

---

## Exercise B - accumulation (case 1)

1. Breakpoint on `sum += 0.1;`.
2. WATCH:
   ```
   sum
   sum - 1.0
   i
   ```
3. `F5` ten times and watch the error creep in.

After 10 additions: `0.99999999999999989`, not `1.0`.

**Money is never a `double`.** Use integer cents (`int64_t`), or a decimal
library. Every currency bug you have ever heard of starts here.

---

## Exercise C - equality (case 2)

```
a = 0.1 + 0.2   ->  0.30000000000000004
b = 0.3         ->  0.29999999999999999
a == b          ->  false
```

The two values differ in the last bit. Both print as "0.3" at normal
precision, which is why this bug survives code review.

### How to compare properly

```cpp
bool nearly_equal(double a, double b,
                  double rel_eps = 1e-9, double abs_eps = 1e-12)
{
    double diff = std::fabs(a - b);
    if (diff <= abs_eps) return true;              // near zero
    return diff <= rel_eps * std::max(std::fabs(a), std::fabs(b));
}
```

You need **both** tolerances:

- An absolute epsilon alone fails at large magnitudes - the example shows
  `1e16` and `1e16 + 2` where the smallest representable gap is already 2.
- A relative epsilon alone fails near zero, where every value is "far" from
  every other in relative terms.

---

## Exercise D - NaN, the silent poison (case 3)

```
nan == nan   ->  false       <-- the rule that breaks everything
nan != nan   ->  true
nan < 1.0    ->  false
nan > 1.0    ->  false       <-- both comparisons false
std::isnan(nan) -> true      <-- the only correct test
```

Consequences you will actually hit:

- **One NaN in a sum makes the whole sum NaN**, with no indication of which
  element was bad.
- **`std::sort` on data containing NaN is undefined behaviour**, not merely
  "oddly ordered" - `std::sort` requires a strict weak ordering, NaN provides
  none, and the implementation can run off the end of the array. ASan
  sometimes reports this as a buffer overflow inside `std::sort`, which is
  extremely confusing until you know.
- **`std::map<double, T>` with a NaN key** corrupts the tree's invariants.

### Find the NaN that poisoned your data

The debugger trick: a conditional breakpoint.

1. Breakpoint on `total += r;` in `case_nan_inf`.
2. Condition: `std::isnan(r)`
3. `F5`. You stop exactly on the bad element.

For a running sum that has already gone NaN, break on `std::isnan(total)` -
you stop on the first iteration where it happened.

Or print the whole container:

```
-exec p readings
$1 = std::vector of length 5 = {1.5, 2.5, nan(0x8000000000000), 4.5, 5.5}
```

GDB prints NaN clearly. So does the VARIABLES panel.

---

## Exercise E - make it crash at the source (case 5)

The best floating-point debugging technique on Linux, and almost nobody uses
it:

```cpp
#include <cfenv>
feenableexcept(FE_DIVBYZERO | FE_INVALID | FE_OVERFLOW);
```

After that line, any operation producing NaN, infinity from division by zero,
or an overflow raises **SIGFPE**. The debugger stops you **at the exact
instruction**, with the operands in registers.

Uncomment the block in `case_trapping()`, rebuild, and press `F5`:

```
Program received signal SIGFPE, Arithmetic exception.
0x... in case_trapping () at main.cpp:214
214         double boom = z / z;
```

Compare that with hunting a NaN that appeared somewhere in a million-element
pipeline.

**Put `feenableexcept` behind a debug flag or a command-line switch** in any
numerical program you write. It converts "the output has NaNs in it" into a
stack trace.

Caveats: it is a GNU extension (glibc); some third-party libraries
legitimately produce NaN/inf internally and will trip it, so you may need to
enable it only around your own code with `fedisableexcept` either side.

The portable alternative, also shown in the code, is to check
`std::fetestexcept(FE_INVALID)` after a block of computation. No trap, but no
guesswork either.

---

## Exercise F - catastrophic cancellation (case 4)

```
naive derivative   = 2.0000000000575113      (h = 1e-12)
with h = 1e-6      = 2.0000000000000000      (better!)
```

Counter-intuitive: a *smaller* step gives a *worse* answer. Subtracting two
nearly-equal numbers cancels the leading digits and leaves you with
amplified rounding noise.

Same for the quadratic formula with `b` much larger than `4ac`:
`-b + sqrt(b^2 - 4ac)` cancels catastrophically. The stable form
`2c / (-b - sqrt(...))` does not.

**The debugging habit:** when a numerical result is wrong by a lot, put the
*intermediate* subexpressions in WATCH, one per line, and look for the step
where many significant digits vanish at once.

```
b*b
4*a*c
b*b - 4*a*c
std::sqrt(b*b - 4*a*c)
-b + std::sqrt(b*b - 4*a*c)       <-- here the digits die
```

---

## A note on `float` vs `double`, and `long double`

```
-exec p (float)0.1          # 0.100000001   - only 24 mantissa bits
-exec p (double)0.1         # 0.10000000000000001
-exec p (long double)0.1    # 80-bit x87 on Linux/x86
```

Mixing `float` and `double` in a computation silently promotes and demotes.
If an algorithm is fine in `double` and wrong in `float`, you have a
precision problem, not a logic problem - and the debugger's ability to show
you both at once is how you tell them apart.

---

## Rules worth adopting

1. **Never use `==` on floating point.** Write a `nearly_equal` helper with
   both relative and absolute tolerance and use it everywhere.
2. **Never store money in a `double`.** Integer minor units.
3. **`std::isnan` / `std::isinf`** at the boundaries of any numerical
   subsystem, so bad data is rejected where it enters, not where it surfaces.
4. **`feenableexcept` in debug builds** of numerical code.
5. **Sort, map and set keys must never be NaN.** Validate first.
6. **Print with `%.17g`** when debugging - anything less hides the problem.
