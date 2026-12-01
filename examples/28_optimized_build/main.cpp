// =====================================================================
//  EXAMPLE 28 - Debugging an optimised build
// =====================================================================
//
//  "IT ONLY HAPPENS IN RELEASE"
//  ----------------------------
//  Sooner or later you will have to debug a binary built with -O2.
//  Either the bug does not reproduce at -O0, or it IS a production
//  binary and you cannot rebuild it.
//
//  Optimised code is still debuggable. It is just a different skill,
//  and the first step is understanding what the compiler did.
//
//  WHAT -O2 DOES TO YOUR DEBUGGING EXPERIENCE
//
//    <optimized out>         The variable has no storage. It lives in a
//                            register that has since been reused, or it
//                            was folded into a constant, or it never
//                            existed at all. This is the most common
//                            frustration and it is not a bug.
//
//    Stepping jumps around   Instructions from several source lines are
//                            interleaved. You step from line 20 to line
//                            12 to line 23. The debug info is correct;
//                            the execution really is in that order.
//
//    Missing stack frames    Inlined functions have no frame. GDB can
//                            often still show them as "inlined frames"
//                            if the debug info is good - look for
//                            "(inlined)" in the backtrace.
//
//    Breakpoints move        A breakpoint on a line that generated no
//                            instructions slides to the next line that
//                            did.
//
//    Variables look wrong    A value may be shown before it is stored,
//                            or kept in a register the debugger reads
//                            at the wrong moment.
//
//  THE PRACTICAL ANSWERS, in order
//
//    1. -Og    "optimise for debugging". Most optimisations that do not
//              hurt debuggability. Usually 80% of -O2's speed with a
//              nearly intact debugging experience. ALWAYS TRY THIS
//              FIRST.
//
//    2. -O2 -g Always ship with -g. Debug info does not slow anything
//              down - it is not loaded at runtime - and it costs only
//              disk space. Strip it into a separate file (example 27).
//
//    3. -fno-inline / -fno-omit-frame-pointer
//              Selectively disable the transformations that hurt most.
//              Frame pointers cost ~1% and make every profiler and
//              stack unwinder work properly. Most distributions now
//              build with them on by default, for exactly this reason.
//
//    4. Read the assembly. At some point this stops being optional.
//              VS Code: right-click -> "Open Disassembly View"
//              GDB:     disassemble /s
//
//  WHY A BUG MIGHT ONLY APPEAR AT -O2
//    - Undefined behaviour. The optimiser is allowed to assume UB never
//      happens, so it deletes your checks. (Examples 13, 14.)
//    - Uninitialised memory: different stack layout, different garbage.
//    - Data races: different instruction ordering, different timing.
//    - Floating point: values kept in wider registers; -ffast-math.
//    - Strict aliasing: type-punning through incompatible pointers is
//      UB, and -O2 enables -fstrict-aliasing.
//
//  Of those, the first is by far the most common. "It works at -O0" is
//  not evidence that the code is correct - it is evidence that you have
//  undefined behaviour.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <numeric>
#include <cstdint>
#include <cstdio>
#include <cstring>

// ---------------------------------------------------------------------
//  Small functions. At -O0 each is a real call with a real frame.
//  At -O2 they vanish into their callers.
// ---------------------------------------------------------------------
static inline int square(int x)            { return x * x; }
static inline int add(int a, int b)        { return a + b; }
static int        combine(int a, int b)    { return add(square(a), square(b)); }

// ---------------------------------------------------------------------
//  A loop the optimiser will transform aggressively: it can be reduced
//  to a closed-form expression, vectorised, or unrolled.
// ---------------------------------------------------------------------
static long sum_to(int n)
{
    long total = 0;
    for (int i = 1; i <= n; ++i) {
        // <<< BREAKPOINT >>> here.
        // At -O0: you stop n times, `i` and `total` both readable.
        // At -O2: the loop may not exist at all. GCC recognises it as
        //         n*(n+1)/2 and computes it with a few instructions.
        //         The breakpoint may never be hit.
        total += i;
    }
    return total;
}

// ---------------------------------------------------------------------
//  A function whose locals get optimised out.
// ---------------------------------------------------------------------
static int pipeline(const std::vector<int>& data)
{
    int sum   = 0;          // likely a register
    int count = 0;          // likely folded away
    int max   = data.empty() ? 0 : data[0];

    for (int v : data) {
        sum += v;
        ++count;
        if (v > max) max = v;
    }

    int mean = count ? sum / count : 0;

    // <<< BREAKPOINT >>> here and inspect sum, count, max, mean.
    // At -O0 all four are readable. At -O2 expect at least one
    // "<optimized out>".
    return mean + max;
}

// ---------------------------------------------------------------------
//  UNDEFINED BEHAVIOUR that changes meaning between -O0 and -O2.
//  This is the real reason "it only happens in release".
// ---------------------------------------------------------------------
static int ub_null_check(int* p) __attribute__((used));
static int ub_null_check(int* p)
{
    int value = *p;                 // dereference FIRST...

    // ...then check for null. The compiler reasons: "*p already
    // happened, so p cannot be null (dereferencing null is UB), so this
    // check is always true" - and DELETES it. At -O0 the check runs.
    if (p == nullptr) {
        return -1;
    }
    return value;
}

static int ub_signed_overflow(int x)
{
    // `x + 1 > x` is always true for an int in a well-defined program,
    // because signed overflow is UB. At -O2 the compiler replaces the
    // whole thing with `return 1;`.
    return (x + 1 > x) ? 1 : 0;
}

// Strict aliasing: writing through one type and reading through another
// is UB, and -O2 assumes it cannot happen.
static float ub_strict_aliasing(std::uint32_t bits)
{
    std::uint32_t local = bits;
    float* f = reinterpret_cast<float*>(&local);   // UB
    return *f;
}

// The CORRECT way to reinterpret bits:
static float safe_bit_cast(std::uint32_t bits)
{
    float out;
    std::memcpy(&out, &bits, sizeof out);          // always correct,
    return out;                                    // and free at -O2
}

int main()
{
    std::cout << "built with: "
#ifdef __OPTIMIZE__
              << "OPTIMISATION ON (-O1 or higher)"
#else
              << "no optimisation (-O0)"
#endif
              << ", __GNUC__=" << __GNUC__ << '\n';
    std::cout << "NDEBUG is " <<
#ifdef NDEBUG
                 "defined (assert() is disabled!)"
#else
                 "not defined (assert() is live)"
#endif
              << "\n\n";

    std::cout << "=== inlining ===\n";
    int c = combine(3, 4);
    std::cout << "  combine(3,4) = " << c << "  (expect 25)\n";
    std::cout << "  At -O0 the CALL STACK inside square() shows\n"
                 "    square <- add <- combine <- main\n"
                 "  At -O2 those frames are gone, or marked (inlined).\n\n";

    std::cout << "=== loop transformation ===\n";
    long s = sum_to(1000);
    std::cout << "  sum_to(1000) = " << s << "  (expect 500500)\n";
    std::cout << "  Try the breakpoint inside sum_to in both builds.\n\n";

    std::cout << "=== optimised-out locals ===\n";
    std::vector<int> data(64);
    std::iota(data.begin(), data.end(), 1);
    std::cout << "  pipeline(1..64) = " << pipeline(data) << '\n';
    std::cout << "  Inspect sum/count/max/mean in both builds.\n\n";

    std::cout << "=== undefined behaviour that changes with -O2 ===\n";
    std::cout << "  ub_signed_overflow(INT_MAX) = "
              << ub_signed_overflow(2147483647)
              << "   (at -O2 the compiler returns 1 unconditionally)\n";

    std::uint32_t bits = 0x40490FDB;        // pi as an IEEE-754 float
    std::cout << "  ub_strict_aliasing(0x40490FDB) = "
              << ub_strict_aliasing(bits) << '\n';
    std::cout << "  safe_bit_cast  (0x40490FDB) = "
              << safe_bit_cast(bits) << "   <-- always correct\n";

    std::cout << "\n  (ub_null_check is not called - it would crash. Read\n"
                 "   the source and the README to see why -O2 deletes the\n"
                 "   null check that -O0 executes.)\n";
    return 0;
}
