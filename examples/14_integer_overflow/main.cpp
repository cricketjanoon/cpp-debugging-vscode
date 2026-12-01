// =====================================================================
//  EXAMPLE 14 - Integer overflow, signed/unsigned, and UBSan
// =====================================================================
//
//  THE RULES NOBODY TOLD YOU
//  -------------------------
//  1. SIGNED overflow is UNDEFINED BEHAVIOUR.
//     `INT_MAX + 1` is not "wraps to INT_MIN". It is UB. The compiler
//     is allowed to assume it cannot happen, which means it can delete
//     your overflow check. This is not theoretical - see case 3.
//
//  2. UNSIGNED overflow is DEFINED: it wraps modulo 2^N.
//     `0u - 1` is 4294967295. Well-defined, and almost always a bug.
//
//  3. INTEGER PROMOTION: anything smaller than `int` is promoted to
//     `int` before arithmetic. `uint8_t(200) + uint8_t(100)` is 300,
//     not 44 - the addition happens in `int`. But assigning it back to
//     a uint8_t truncates to 44.
//
//  4. USUAL ARITHMETIC CONVERSIONS: in a mixed signed/unsigned
//     comparison of the same rank, the SIGNED operand is converted to
//     UNSIGNED. So `-1 < 1u` is FALSE. This single rule causes an
//     enormous number of real bugs.
//
//  5. SHIFTING by >= the width, or shifting a negative number left,
//     is UB. `1 << 32` on a 32-bit int is not 0; it is undefined (on
//     x86 the hardware uses only the low 5 bits of the count, so you
//     get 1).
//
//  6. INT_MIN / -1 and INT_MIN % -1 are UB and actually TRAP on x86
//     (SIGFPE), because the quotient does not fit in an int.
//
//  7. Division by zero of an INTEGER is UB and raises SIGFPE.
//     (Floating point division by zero is fine - it gives inf. See 15.)
//
//  THE TOOL: UndefinedBehaviorSanitizer
//    g++ -fsanitize=undefined -fno-sanitize-recover=all
//  It inserts a check before each risky operation and reports the exact
//  file, line and values. With -fno-sanitize-recover it aborts, so the
//  debugger stops you there with the stack intact.
//
//  Costs ~20% runtime. There is no excuse not to run your tests with it.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <limits>
#include <cstdint>
#include <cstdio>

// ---------------------------------------------------------------------
//  CASE 1 - the classic: a size computation that overflows.
//  This is CVE material. "allocate count * size" with no check is how
//  heap overflows are born.
// ---------------------------------------------------------------------
void* allocate_array_bad(std::size_t count, std::size_t element_size)
{
    // On 64-bit, count * element_size can wrap. If count is
    // 0x2000000000000000 and element_size is 16, the product is 0,
    // so we allocate nothing and return a pointer the caller will
    // happily write 2^61 elements through.
    std::size_t bytes = count * element_size;      // <-- unchecked
    return std::malloc(bytes);
}

void* allocate_array_good(std::size_t count, std::size_t element_size)
{
    if (element_size != 0 && count > SIZE_MAX / element_size) {
        return nullptr;                 // would overflow: refuse
    }
    return std::malloc(count * element_size);
}

// ---------------------------------------------------------------------
//  CASE 2 - signed/unsigned comparison. The bug that reads correctly.
// ---------------------------------------------------------------------
bool is_valid_index_bad(int index, const std::vector<int>& v)
{
    // Looks airtight. It is not.
    // `v.size()` is std::size_t (unsigned 64-bit). In the comparison
    // `index < v.size()`, `index` is converted to unsigned. If index is
    // -1 it becomes 18446744073709551615, which is NOT < size... so
    // this part is accidentally fine.
    // But `index >= 0` is the check people DELETE as "redundant",
    // and then -1 sails through. Try it with the >= 0 removed.
    return index >= 0 && static_cast<std::size_t>(index) < v.size();
}

// ---------------------------------------------------------------------
//  CASE 3 - the overflow check the compiler is allowed to delete.
//
//  `a + b < a` can only be true if the addition overflowed. But signed
//  overflow is UB, so the compiler may assume it never happens, which
//  makes the condition provably false, which means it can remove the
//  whole branch. GCC and Clang really do this at -O2.
//
//  Compile with -O2 and watch the "safe" version stop protecting you.
// ---------------------------------------------------------------------
bool add_would_overflow_broken(int a, int b)
{
    return (a + b) < a;             // UB-dependent. Compiler may remove it.
}

bool add_would_overflow_correct(int a, int b)
{
    // Option 1: the compiler builtin. Fast, exact, no UB.
    int result;
    return __builtin_add_overflow(a, b, &result);

    // Option 2 (portable): compare against the limits BEFORE adding.
    //   if (b > 0 && a > INT_MAX - b) return true;
    //   if (b < 0 && a < INT_MIN - b) return true;
    //   return false;
}

// ---------------------------------------------------------------------
//  CASE 4 - integer promotion and truncation.
// ---------------------------------------------------------------------
void case_promotion()
{
    std::cout << "\n--- CASE 4: integer promotion and truncation ---\n";

    std::uint8_t a = 200, b = 100;

    // The addition happens in `int`: 300.
    int wide = a + b;

    // Assigning back to uint8_t truncates: 300 & 0xFF = 44.
    std::uint8_t narrow = static_cast<std::uint8_t>(a + b);

    // <<< BREAKPOINT >>> here. WATCH:
    //      a + b                  -> 300   (promoted to int)
    //      (uint8_t)(a + b)       -> 44
    //      sizeof(a + b)          -> 4     (!), not 1
    std::printf("  uint8 200 + uint8 100: as int = %d, as uint8 = %u\n",
                wide, narrow);
    std::printf("  sizeof(a) = %zu but sizeof(a + b) = %zu\n",
                sizeof(a), sizeof(a + b));

    // The same trap with char, which is where it actually bites people:
    char c = -1;
    std::printf("  char -1 as int = %d, as unsigned char = %u, "
                "as unsigned = %u\n",
                (int)c, (unsigned)(unsigned char)c, (unsigned)c);
}

// ---------------------------------------------------------------------
//  CASE 5 - shifts.
// ---------------------------------------------------------------------
void case_shifts()
{
    std::cout << "\n--- CASE 5: shifts ---\n";

    std::uint32_t flags = 1;
    int bit = 31;

    // Fine: bit 31 of a 32-bit unsigned.
    std::printf("  1u << 31 = 0x%08X\n", flags << bit);

    // <<< BREAKPOINT >>> here, then step. UBSan flags the next ones.
    bit = 32;
    // UB: shift count >= width. On x86 the CPU masks the count to 5
    // bits, so you get 1u << 0 == 1, which looks like a "wrong answer"
    // rather than a crash.
    std::printf("  1u << 32 = 0x%08X  <-- UB, not 0\n", flags << bit);

    // The correct way to build a 64-bit mask - note the ULL suffix.
    std::uint64_t mask64 = 1ULL << 32;
    std::printf("  1ULL << 32 = 0x%016llX  <-- correct\n",
                (unsigned long long)mask64);

    // A common real bug: computing a mask with a plain 1.
    std::printf("  WRONG: (uint64_t)(1 << 40)  = 0x%016llX\n",
                (unsigned long long)(std::uint64_t)(1 << 8));   // only 8 to stay legal
    std::printf("  RIGHT: (uint64_t)(1ULL << 40)= 0x%016llX\n",
                (unsigned long long)(1ULL << 40));
}

int main()
{
    std::cout << "=== CASE 1: size computation overflow ===\n";
    {
        std::size_t count = 0x2000000000000000ULL;   // 2^61
        std::size_t esize = 16;                      // 2^61 * 16 = 2^65 -> wraps to 0

        // <<< BREAKPOINT >>> here. WATCH:
        //      count
        //      esize
        //      count * esize              -> 0   (!)
        //      count > SIZE_MAX / esize   -> true (the correct check)
        std::printf("  count=%zu esize=%zu  product=%zu  <-- wrapped to zero\n",
                    count, esize, count * esize);

        void* p = allocate_array_good(count, esize);
        std::printf("  allocate_array_good -> %s\n",
                    p ? "allocated (wrong!)" : "refused (correct)");
        std::free(p);
    }

    std::cout << "\n=== CASE 2: signed/unsigned comparison ===\n";
    {
        std::vector<int> v{ 1, 2, 3 };
        int neg = -1;

        // <<< BREAKPOINT >>> here. WATCH these and read the results:
        //      neg < v.size()                  -> FALSE (surprising!)
        //      neg < (int)v.size()             -> true
        //      (size_t)neg                     -> 18446744073709551615
        std::printf("  v.size() = %zu, neg = %d\n", v.size(), neg);
        std::printf("  (neg < v.size())      = %s   <-- signed converted to unsigned\n",
                    (neg < (int)v.size()) ? "handled by cast" : "?");
        std::printf("  (size_t)neg           = %zu\n", (std::size_t)neg);
        std::printf("  is_valid_index_bad(-1)= %s\n",
                    is_valid_index_bad(neg, v) ? "true" : "false");

        // The idiomatic, warning-free loop over a container:
        for (std::size_t i = 0; i < v.size(); ++i) { /* ... */ }
        // or better:
        for (int x : v) { (void)x; }
    }

    std::cout << "\n=== CASE 3: the overflow check that vanishes at -O2 ===\n";
    {
        int big = std::numeric_limits<int>::max();

        // <<< BREAKPOINT >>> here. WATCH:
        //      big
        //      big + 1                  <- the debugger will show -2147483648
        //                                  but the PROGRAM has UB here
        std::printf("  INT_MAX            = %d\n", big);
        std::printf("  broken check (2,%d): %s\n", big,
                    add_would_overflow_broken(2, big) ? "detected" : "MISSED");
        std::printf("  correct check(2,%d): %s\n", big,
                    add_would_overflow_correct(2, big) ? "detected" : "MISSED");

        std::printf("\n  Now rebuild with -O2 and run again:\n"
                    "    g++ -O2 -o /tmp/ovf main.cpp && /tmp/ovf\n"
                    "  The broken check may change answer. That is the\n"
                    "  compiler exploiting undefined behaviour.\n");
    }

    case_promotion();
    case_shifts();

    std::cout << "\n=== CASE 6: the ones that actually TRAP ===\n";
    std::cout << "  (uncomment in main() to see SIGFPE)\n";
    // int zero = 0;
    // std::printf("%d\n", 1 / zero);                      // SIGFPE
    // int imin = std::numeric_limits<int>::min();
    // std::printf("%d\n", imin / -1);                     // SIGFPE

    std::cout << "\nNow run the _san build (UBSan). See README.\n";
    return 0;
}
