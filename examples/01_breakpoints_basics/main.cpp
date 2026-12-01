// =====================================================================
//  EXAMPLE 01 - Breakpoints: making the program stop where you want
// =====================================================================
//
//  WHAT A DEBUGGER ACTUALLY IS
//  ---------------------------
//  Your program is a stream of machine instructions. A debugger is a
//  second process that is allowed to control the first one: it can
//  freeze it, read and write its memory and registers, and resume it.
//  On Linux that power comes from one kernel call, ptrace(2). GDB uses
//  it; VS Code's C/C++ extension drives GDB for you and draws the result
//  as panels. So "the VS Code debugger" is really: VS Code -> GDB ->
//  ptrace -> your process.
//
//  A BREAKPOINT is GDB overwriting one instruction in your program with
//  a trap instruction (0xCC on x86). When execution reaches it the CPU
//  raises a signal, the kernel stops your process and tells GDB. GDB
//  puts the original instruction back, and you get a frozen program you
//  can inspect. That is why breakpoints are free when not hit, and why
//  they need debug info (-g) to map "line 57" to an address.
//
//  WHAT TO DO IN THIS EXAMPLE
//  --------------------------
//  Read README.md next to this file. Short version:
//    1. Click to the LEFT of a line number -> a red dot appears.
//    2. Press F5.
//    3. The line turns yellow: that line has NOT run yet.
//    4. Look at the VARIABLES panel on the left.
//
//  The bug: the total for the order below is wrong. You will find it by
//  stopping the program and looking, not by reading harder.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <iomanip>

struct LineItem {
    std::string sku;
    int         quantity;
    double      unit_price;
    double      discount_pct;   // 0.0 .. 100.0
};

// ---------------------------------------------------------------------
//  <<< BREAKPOINT 1 >>>  Put a breakpoint on the "double gross" line.
//
//  When you stop here, the VARIABLES panel shows the parameter `item`.
//  Expand it. You are looking at a real object in the frozen process's
//  memory - not a printout, the actual thing. Everything you see is
//  live: you can even double-click a value and change it.
// ---------------------------------------------------------------------
double line_total(const LineItem& item)
{
    double gross = item.quantity * item.unit_price;

    // <<< BREAKPOINT 2 >>> Put one here too.
    // Hover your mouse over `discount` after it is assigned. A tooltip
    // appears with its value. Hovering is the fastest inspection there
    // is - no typing, no panel.
    //
    // THE BUG LIVES ON THE NEXT LINE. Do not fix it by reading. Stop
    // here, look at `item.discount_pct` and at `discount`, and decide
    // whether the number you see is the number you wanted.
    double discount = gross * item.discount_pct;   // <-- suspicious

    return gross - discount;
}

double order_total(const std::vector<LineItem>& items)
{
    double total = 0.0;

    // <<< BREAKPOINT 3 >>> Put a breakpoint on the `total += ...` line.
    //
    // It will be hit once per item. Press F5 (Continue) to go from one
    // hit to the next. Watch `total` grow in the VARIABLES panel: VS Code
    // highlights values that changed since the last stop, which is the
    // single most useful visual cue in the whole UI.
    for (const LineItem& item : items) {
        total += line_total(item);
    }

    return total;
}

int main()
{
    std::vector<LineItem> order = {
        //  sku        qty   unit price   discount %
        { "KB-104",     1,     49.99,        10.0 },   // 10% off
        { "MS-OPT",     2,     19.50,         0.0 },
        { "CBL-USB",    3,      7.25,         5.0 },   // 5% off
    };

    // Expected by hand:
    //   KB-104 : 49.99 * 1 = 49.99, minus 10%  = 44.991
    //   MS-OPT : 19.50 * 2 = 39.00, minus 0%   = 39.00
    //   CBL-USB:  7.25 * 3 = 21.75, minus 5%   = 20.6625
    //   -------------------------------------------------
    //   total                                  = 104.64 (approx)
    //
    // <<< BREAKPOINT 4 >>> Put one on the next line, then press F5 to
    // reach it and compare the printed number with the one above.
    double total = order_total(order);

    std::cout << std::fixed << std::setprecision(2)
              << "Order total: " << total << '\n'
              << "Expected   : 104.64\n";

    // A failing self-check. Programs in the real world tell you they are
    // broken like this; the debugger tells you WHY.
    if (total < 100.0 || total > 110.0) {
        std::cout << "*** WRONG. Go find out why. ***\n";
        return 1;
    }
    return 0;
}

// =====================================================================
//  THE FIX (do not read until you have found it yourself)
//
//  `discount_pct` is a percentage (10.0 means 10%), but the code
//  multiplies by it directly instead of by discount_pct / 100.0.
//  So a 10% discount removed 1000% of the price, pushing the line total
//  deeply negative. Change the line to:
//
//      double discount = gross * (item.discount_pct / 100.0);
//
//  Then press F5 again and watch the numbers agree.
//
//  The lesson is not "percentages are tricky". It is that you located a
//  wrong value by stopping at the place it was computed and *looking*
//  at the inputs and the output side by side.
// =====================================================================
