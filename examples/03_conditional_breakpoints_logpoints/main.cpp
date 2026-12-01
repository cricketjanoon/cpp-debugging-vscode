// =====================================================================
//  EXAMPLE 03 - Conditional breakpoints, hit counts, and logpoints
// =====================================================================
//
//  THE PROBLEM THIS SOLVES
//  -----------------------
//  A plain breakpoint inside a loop that runs 250,000 times is useless.
//  You press F5 until your finger hurts and then stop paying attention.
//  Real code processes millions of records and fails on exactly one.
//
//  VS Code gives you three upgrades, all behind the SAME gesture:
//  right-click in the gutter -> "Add Conditional Breakpoint...",
//  or right-click an existing red dot -> "Edit Breakpoint...".
//
//    1. EXPRESSION      stop only when `record.id == 73421`
//    2. HIT COUNT       stop only on the 5000th time this line runs
//    3. LOGPOINT        do not stop at all; print a message and continue
//
//  HOW THEY WORK (and why it matters)
//  ----------------------------------
//  A conditional breakpoint is still a real trap. The program stops
//  EVERY time, gdb evaluates your condition, and if it is false gdb
//  silently resumes. So a condition on a hot line can slow your program
//  by 100x or more. That is fine for 250k iterations; it is not fine for
//  a line executed 50 million times.
//
//  When a condition is too slow, the professional move is to put the
//  condition in the source as an `if` with a dummy statement and
//  breakpoint *that* - the CPU evaluates it at full speed:
//
//      if (record.id == 73421) { volatile int here = 1; (void)here; }
//                                ^-- breakpoint on this line
//
//  A LOGPOINT is printf-debugging without recompiling. Write a message
//  with {expressions} in braces; they are evaluated and substituted.
//  Nothing stops. Output appears in the DEBUG CONSOLE. This is the right
//  tool when the bug only reproduces at full speed, or when stopping
//  would break a timeout somewhere.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <cstdint>

struct Record {
    std::uint32_t id;
    std::string   name;
    std::int32_t  balance_cents;
    bool          active;
};

// Generate a big, boring dataset with one poisoned entry hiding in it.
std::vector<Record> load_records(std::size_t count)
{
    std::vector<Record> records;
    records.reserve(count);

    for (std::size_t i = 0; i < count; ++i) {
        Record r;
        r.id            = static_cast<std::uint32_t>(i);
        r.name          = "user_" + std::to_string(i);
        r.balance_cents = static_cast<std::int32_t>((i * 37) % 100000);
        r.active        = (i % 3) != 0;

        // The poison: one record with a negative balance that the rest
        // of the program does not expect. Finding "which i" by stepping
        // is hopeless; a conditional breakpoint finds it instantly.
        if (i == 73421) {
            r.balance_cents = -4200;
            r.name          = "ghost_account";
        }
        records.push_back(r);
    }
    return records;
}

// The running total goes wrong exactly once. Where?
std::int64_t sum_active_balances(const std::vector<Record>& records,
                                 std::size_t& inspected)
{
    std::int64_t total = 0;

    for (const Record& r : records) {
        ++inspected;

        // =============================================================
        //  <<< CONDITIONAL BREAKPOINT >>>
        //  Right-click the gutter on the next line ->
        //      "Add Conditional Breakpoint..." -> Expression
        //  and enter:
        //
        //      r.balance_cents < 0
        //
        //  Press F5. You stop ONCE, on the one bad record out of
        //  250,000, with `r` fully visible in the VARIABLES panel.
        //  This is the moment people decide debuggers are worth it.
        //
        //  Other conditions worth trying on this same line:
        //      r.id == 73421
        //      r.name == "ghost_account"       (string compare works)
        //      total > 1000000000              (catch the overflow point)
        //      inspected % 50000 == 0          (periodic sampling)
        // =============================================================
        if (r.active) {
            total += r.balance_cents;
        }

        // =============================================================
        //  <<< HIT COUNT BREAKPOINT >>>
        //  Right-click the next line -> Add Conditional Breakpoint ->
        //  change the dropdown to "Hit Count" and enter:
        //
        //      100000
        //
        //  gdb accepts plain numbers ("stop on the 100000th hit") and,
        //  through VS Code, forms like  >5  or  %1000  (every 1000th).
        //  Use this when you know roughly how deep the problem is but
        //  not what distinguishes the bad iteration.
        // =============================================================
        (void)0;   // a harmless line to hang the hit-count breakpoint on
    }

    return total;
}

int main()
{
    const std::size_t N = 250000;

    std::cout << "loading " << N << " records...\n";
    std::vector<Record> records = load_records(N);

    // =================================================================
    //  <<< LOGPOINT >>>
    //  Right-click the gutter on the `std::int64_t total = ...` line
    //  below -> "Add Logpoint..." and type (braces included):
    //
    //      about to sum {records.size()} records, first id {records[0].id}
    //
    //  Press F5: the message appears in the DEBUG CONSOLE and the
    //  program never pauses. Logpoints are the only form of printf
    //  debugging that does not require editing and rebuilding code -
    //  which matters enormously when a build takes 20 minutes.
    //
    //  A logpoint inside the loop in sum_active_balances, with the
    //  condition `r.balance_cents < 0`, gives you a filtered log of a
    //  quarter-million iterations and costs you nothing in source churn.
    // =================================================================
    std::size_t inspected = 0;
    std::int64_t total = sum_active_balances(records, inspected);

    std::cout << "inspected " << inspected << " records\n"
              << "total of active balances: " << total << " cents\n";

    // Business rule: balances are never negative. Something slipped in.
    if (total < 0) {
        std::cout << "*** negative total - impossible ***\n";
    }
    std::cout << "(there is exactly one bad record. Find its id.)\n";
    return 0;
}
