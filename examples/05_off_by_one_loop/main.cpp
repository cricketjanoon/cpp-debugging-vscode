// =====================================================================
//  EXAMPLE 05 - Off-by-one errors, and the discipline of loop invariants
// =====================================================================
//
//  Off-by-one is the most common logic bug in C++ and the one beginners
//  fix by "trying +1 and -1 until the tests pass". That works until the
//  day the array is not zero-based, or the window is half-open, or the
//  index is unsigned and wraps to 18 quintillion.
//
//  The debugging technique that actually scales is:
//
//      1. Write down the invariant BEFORE you look at the code.
//         "at the top of each iteration, i indexes a valid element"
//      2. Put the invariant in the WATCH panel as a boolean expression.
//      3. Step. The iteration where it flips to false is your bug.
//
//  This file contains four separate off-by-one bugs of different
//  flavours. Fix them one at a time; each one teaches a different thing.
//
//  THE UNSIGNED TRAP, stated once so it sticks:
//    `std::vector::size()` returns std::size_t, which is UNSIGNED.
//    For an empty vector, `v.size() - 1` is not -1. It is 18446744073709551615.
//    A loop `for (size_t i = 0; i <= v.size() - 1; ++i)` on an empty
//    vector therefore runs essentially forever, reading garbage.
//    You will see this live below.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <cstring>

// ---------------------------------------------------------------------
//  BUG 1: classic <= instead of < - reads one past the end.
//
//  In a Debug build this usually does NOT crash. std::vector over-
//  allocates, so index [n] is very often readable memory containing
//  junk. That is exactly what makes this bug dangerous: it is silent.
// ---------------------------------------------------------------------
int sum_all(const std::vector<int>& v)
{
    int sum = 0;

    // WATCH THIS:   i < v.size()
    // Step with F10. On the last iteration it turns false while the loop
    // body still runs. That is the bug, visible as a boolean.
    for (std::size_t i = 0; i <= v.size(); ++i) {     // <-- BUG: <=
        sum += v[i];
    }
    return sum;
}

// ---------------------------------------------------------------------
//  BUG 2: the unsigned underflow. Call it with an EMPTY vector.
// ---------------------------------------------------------------------
int last_element_or_zero(const std::vector<int>& v)
{
    // WATCH THIS:   v.size()
    //               v.size() - 1
    // On an empty vector the second one shows 18446744073709551615.
    // Set a conditional breakpoint `v.empty()` on the line below to jump
    // straight to the dangerous call.
    if (v.size() - 1 >= 0) {          // <-- BUG: always true, unsigned
        return v[v.size() - 1];       //     and this indexes v[huge]
    }
    return 0;
}

// ---------------------------------------------------------------------
//  BUG 3: half-open vs closed ranges. The function claims [begin, end)
//  but implements [begin, end].
// ---------------------------------------------------------------------
int count_in_range(const std::vector<int>& v, std::size_t begin, std::size_t end)
{
    int count = 0;
    // Documented contract: end is EXCLUSIVE.
    // WATCH THIS:   i, end, i < end
    for (std::size_t i = begin; i <= end; ++i) {      // <-- BUG: <=
        if (v[i] > 0) ++count;
    }
    return count;
}

// ---------------------------------------------------------------------
//  BUG 4: the C-string NUL terminator. Space for n characters is not
//  space for an n-character string.
// ---------------------------------------------------------------------
void copy_name(char* dest, std::size_t dest_capacity, const char* src)
{
    std::size_t n = std::strlen(src);

    // WATCH THIS:   n
    //               dest_capacity
    //               n < dest_capacity          <- the CORRECT invariant
    //               n <= dest_capacity         <- what the code checks
    if (n <= dest_capacity) {                   // <-- BUG: off by the NUL
        std::memcpy(dest, src, n);
        dest[n] = '\0';                         // writes dest[dest_capacity]
    } else {
        std::memcpy(dest, src, dest_capacity - 1);
        dest[dest_capacity - 1] = '\0';
    }
}

int main()
{
    std::vector<int> data{ 10, 20, 30, 40, 50 };
    std::vector<int> empty;

    std::cout << "--- bug 1: sum_all ---\n";
    std::cout << "sum_all(data)  = " << sum_all(data)
              << "   (expected 150)\n";

    std::cout << "\n--- bug 3: count_in_range ---\n";
    // Ask for elements [1, 3) == indices 1 and 2 == two elements.
    std::cout << "count_in_range(data,1,3) = " << count_in_range(data, 1, 3)
              << "   (expected 2)\n";

    std::cout << "\n--- bug 4: copy_name ---\n";
    struct Guarded {
        char name[8];
        char canary[8];     // we will watch this get clobbered
    } g;
    std::memset(&g, 0, sizeof g);
    std::memcpy(g.canary, "SAFE!!!", 8);

    // "abcdefgh" is 8 chars + NUL = 9 bytes, into an 8-byte buffer.
    // <<< BREAKPOINT >>> on the next line.
    // Add `g` to WATCH, expand it, note canary == "SAFE!!!".
    // Step over the call. Watch the first byte of canary become 0.
    copy_name(g.name, sizeof g.name, "abcdefgh");
    std::cout << "name   = " << g.name << '\n';
    std::cout << "canary = " << g.canary
              << "   (expected SAFE!!! - if it changed, you overran)\n";

    std::cout << "\n--- bug 2: last_element_or_zero on an EMPTY vector ---\n";
    std::cout << "(this one may crash or print garbage - that is the point)\n";
    std::cout.flush();
    std::cout << "last_element_or_zero(empty) = "
              << last_element_or_zero(empty) << '\n';

    return 0;
}

// =====================================================================
//  THE FIXES
//    BUG 1:  for (std::size_t i = 0; i < v.size(); ++i)
//            better:  for (int x : v) sum += x;
//    BUG 2:  if (!v.empty()) return v.back();
//            never write `size() - 1` without checking emptiness first
//    BUG 3:  for (std::size_t i = begin; i < end; ++i)
//    BUG 4:  if (n < dest_capacity)      // room for n chars PLUS the NUL
//
//  THE META-LESSON
//    Every one of these is invisible on a casual read and obvious in a
//    WATCH panel. Express the invariant, then let the machine check it.
// =====================================================================
