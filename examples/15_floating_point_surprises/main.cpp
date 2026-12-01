// =====================================================================
//  EXAMPLE 15 - Floating point: why 0.1 + 0.2 != 0.3, and how to debug it
// =====================================================================
//
//  THE ONE FACT THAT EXPLAINS EVERYTHING
//  -------------------------------------
//  An IEEE-754 double is  sign * mantissa * 2^exponent  with a 52-bit
//  mantissa. It can represent fractions whose denominator is a power of
//  two, exactly. 0.5, 0.25, 0.125 - exact. 0.1, 0.2, 0.3 - NOT
//  representable, in the same way 1/3 is not representable in decimal.
//
//  So `double x = 0.1;` does not store 0.1. It stores the nearest
//  double, which is
//      0.1000000000000000055511151231257827021181583404541015625
//  Your program then computes with that number, and the small error
//  accumulates.
//
//  THE DEBUGGER SHOWS YOU THE TRUTH IF YOU ASK FOR IT
//    By default GDB prints 0.1 as "0.10000000000000001" (17 digits,
//    enough to round-trip a double). To see the exact value:
//        -exec p/x  x            the raw bits
//        -exec printf "%.60f\n", x
//    To see the bits broken into fields, use the union trick in the
//    code below - it is the clearest way to make this concrete.
//
//  THE SPECIAL VALUES
//    +0.0 and -0.0   different bit patterns, compare EQUAL
//    inf, -inf       from overflow or x/0.0 - NOT an error, no signal
//    NaN             from 0.0/0.0, inf-inf, sqrt(-1)
//                    NaN != NaN is TRUE. This breaks sorting, breaks
//                    std::map, and silently poisons every sum it
//                    touches.
//
//  WHY NO CRASH?
//    Integer division by zero raises SIGFPE. Floating-point division by
//    zero does not: IEEE-754 defines it as infinity and sets a status
//    flag nobody reads. Your program carries on with inf and the
//    nonsense surfaces three modules later.
//    You can opt in to traps with feenableexcept() - see case 5.
// =====================================================================

#include <iostream>
#include <iomanip>
#include <string>
#include <vector>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <limits>
#include <algorithm>
#include <cfenv>

// ---------------------------------------------------------------------
//  Look at a double's actual bits. This is the single most clarifying
//  thing you can do when floating point confuses you.
// ---------------------------------------------------------------------
static void dissect(const char* label, double d)
{
    std::uint64_t bits;
    std::memcpy(&bits, &d, sizeof bits);

    int      sign     = static_cast<int>(bits >> 63);
    int      exponent = static_cast<int>((bits >> 52) & 0x7FF);
    std::uint64_t mantissa = bits & 0xFFFFFFFFFFFFFULL;

    std::printf("  %-14s = %.17g\n", label, d);
    std::printf("  %-14s   bits=0x%016llX  sign=%d exp=%d(%d) mantissa=0x%013llX\n",
                "", (unsigned long long)bits, sign, exponent, exponent - 1023,
                (unsigned long long)mantissa);
    std::printf("  %-14s   exact = %.60f\n", "", d);
}

// ---------------------------------------------------------------------
//  CASE 1 - accumulation error. The money bug.
// ---------------------------------------------------------------------
void case_accumulation()
{
    std::cout << "\n--- CASE 1: accumulated rounding error ---\n";

    // <<< BREAKPOINT >>> here. WATCH these as you step:
    //      sum
    //      sum - 1.0
    //      sum == 1.0
    //      std::abs(sum - 1.0) < 1e-9
    double sum = 0.0;
    for (int i = 0; i < 10; ++i) {
        sum += 0.1;
    }

    std::printf("  0.1 added 10 times = %.17g\n", sum);
    std::printf("  sum == 1.0         : %s\n", sum == 1.0 ? "true" : "FALSE");
    std::printf("  sum - 1.0          = %.17g\n", sum - 1.0);
    std::printf("  |sum - 1.0| < 1e-9 : %s\n",
                std::fabs(sum - 1.0) < 1e-9 ? "true" : "false");

    // The money version of the same bug.
    double price = 0.0;
    for (int i = 0; i < 100; ++i) price += 0.01;     // 100 x 1 cent
    std::printf("  100 x $0.01        = %.17g  (should be exactly 1.00)\n", price);

    // The correct approach for money: integer cents. Exact, always.
    long cents = 0;
    for (int i = 0; i < 100; ++i) cents += 1;
    std::printf("  integer cents      = %ld  (exact)\n", cents);
}

// ---------------------------------------------------------------------
//  CASE 2 - equality comparison. Never do it; here is why.
// ---------------------------------------------------------------------
bool nearly_equal(double a, double b, double rel_eps = 1e-9,
                  double abs_eps = 1e-12)
{
    double diff = std::fabs(a - b);
    if (diff <= abs_eps) return true;                 // handles a,b near 0
    return diff <= rel_eps * std::max(std::fabs(a), std::fabs(b));
}

void case_equality()
{
    std::cout << "\n--- CASE 2: equality ---\n";

    double a = 0.1 + 0.2;
    double b = 0.3;

    dissect("0.1 + 0.2", a);
    dissect("0.3", b);

    std::printf("  a == b            : %s\n", a == b ? "true" : "FALSE");
    std::printf("  a - b             = %.17g\n", a - b);
    std::printf("  nearly_equal(a,b) : %s\n",
                nearly_equal(a, b) ? "true" : "false");

    // Why a plain absolute epsilon is not enough: it fails at scale.
    double big1 = 1e16, big2 = 1e16 + 2.0;
    std::printf("\n  big1 = %.17g\n  big2 = %.17g\n", big1, big2);
    std::printf("  big1 == big2            : %s  <-- 1e16+2 is not representable\n",
                big1 == big2 ? "TRUE" : "false");
    std::printf("  |big1-big2| < 1e-9      : %s  <-- absolute epsilon useless here\n",
                std::fabs(big1 - big2) < 1e-9 ? "true" : "false");
    std::printf("  nearly_equal(big1,big2) : %s  <-- relative epsilon works\n",
                nearly_equal(big1, big2) ? "true" : "false");
}

// ---------------------------------------------------------------------
//  CASE 3 - NaN and infinity: silent poison.
// ---------------------------------------------------------------------
void case_nan_inf()
{
    std::cout << "\n--- CASE 3: NaN and infinity ---\n";

    double zero = 0.0;
    double inf  = 1.0 / zero;         // no signal, no error: just inf
    double nan  = zero / zero;        // no signal, no error: just NaN

    dissect("1.0/0.0", inf);
    dissect("0.0/0.0", nan);

    std::printf("  nan == nan        : %s   <-- the rule that breaks everything\n",
                nan == nan ? "true" : "FALSE");
    std::printf("  nan != nan        : %s\n", nan != nan ? "TRUE" : "false");
    std::printf("  std::isnan(nan)   : %s   <-- the correct test\n",
                std::isnan(nan) ? "true" : "false");
    std::printf("  nan < 1.0         : %s\n", nan < 1.0 ? "true" : "false");
    std::printf("  nan > 1.0         : %s   <-- BOTH false. Not a total order.\n",
                nan > 1.0 ? "true" : "false");

    // NaN poisons a whole computation silently.
    std::vector<double> readings{ 1.5, 2.5, nan, 4.5, 5.5 };
    double total = 0.0;
    for (double r : readings) total += r;

    // <<< BREAKPOINT >>> here.
    // WATCH:  total, std::isnan(total)
    // Then step back through the vector and find which element is NaN:
    //     -exec p readings
    // GDB prints NaN clearly as "nan(0x8000000000000)".
    std::printf("\n  sum of readings   = %g  <-- one NaN ruined all of it\n", total);

    // Finding the offender in a large dataset: a conditional breakpoint
    // on `std::isnan(r)` in the loop finds it instantly.

    // NaN also breaks sorting. std::sort requires a strict weak
    // ordering; NaN provides none, so this is UNDEFINED BEHAVIOUR and
    // can read out of bounds, not merely produce a wrong order.
    std::printf("  (sorting a vector containing NaN is UB - ASan will\n"
                "   sometimes report a buffer overflow inside std::sort)\n");
}

// ---------------------------------------------------------------------
//  CASE 4 - catastrophic cancellation.
//  Subtracting two nearly-equal numbers destroys precision.
// ---------------------------------------------------------------------
void case_cancellation()
{
    std::cout << "\n--- CASE 4: catastrophic cancellation ---\n";

    double x = 1.0;
    double h = 1e-12;

    // Numerical derivative of x^2 at x=1. True answer: 2.0
    double naive = ((x + h) * (x + h) - x * x) / h;
    std::printf("  naive derivative    = %.17g  (true answer 2.0)\n", naive);

    // The subtraction (x+h)^2 - x^2 cancels ~12 significant digits.
    double h2 = 1e-6;                     // a far better step size
    double better = ((x + h2) * (x + h2) - x * x) / h2;
    std::printf("  with h=1e-6         = %.17g\n", better);

    // The classic quadratic-formula instability.
    double a = 1.0, b = 1e8, c = 1.0;
    double r1_naive = (-b + std::sqrt(b * b - 4 * a * c)) / (2 * a);
    double r1_stable = (2 * c) / (-b - std::sqrt(b * b - 4 * a * c));
    std::printf("\n  quadratic root, naive  = %.17g\n", r1_naive);
    std::printf("  quadratic root, stable = %.17g  <-- correct\n", r1_stable);
}

// ---------------------------------------------------------------------
//  CASE 5 - make floating point errors LOUD.
//  feenableexcept() turns IEEE flags into SIGFPE, so the debugger stops
//  you at the exact operation that produced the NaN or infinity.
//  This is a GNU extension and is enormously useful.
// ---------------------------------------------------------------------
void case_trapping()
{
    std::cout << "\n--- CASE 5: trapping FP exceptions ---\n";
    std::cout << "  Uncomment feenableexcept below and rerun: the\n"
                 "  program will take SIGFPE at the exact line that\n"
                 "  produces a NaN or divides by zero, and the debugger\n"
                 "  will stop you there.\n";

    // feenableexcept(FE_DIVBYZERO | FE_INVALID | FE_OVERFLOW);
    //
    // double z = 0.0;
    // double boom = z / z;        // <-- SIGFPE right here
    // std::printf("%g\n", boom);

    // The portable, non-trapping alternative: check the status flags.
    std::feclearexcept(FE_ALL_EXCEPT);
    volatile double z = 0.0;
    volatile double q = z / z;
    (void)q;
    std::printf("  after 0.0/0.0, FE_INVALID raised: %s\n",
                std::fetestexcept(FE_INVALID) ? "yes" : "no");
}

int main()
{
    std::cout << "=== the fundamental fact ===\n";
    dissect("0.1", 0.1);
    dissect("0.5", 0.5);      // exact: a power of two
    dissect("0.3", 0.3);

    case_accumulation();
    case_equality();
    case_nan_inf();
    case_cancellation();
    case_trapping();
    return 0;
}
