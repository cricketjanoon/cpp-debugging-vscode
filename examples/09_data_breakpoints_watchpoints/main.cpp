// =====================================================================
//  EXAMPLE 09 - Data breakpoints (watchpoints):
//               "WHO is changing my variable?"
// =====================================================================
//
//  THE QUESTION NO ORDINARY BREAKPOINT CAN ANSWER
//  ----------------------------------------------
//  A field holds a sane value at the start of a request and garbage by
//  the end. Fifty functions ran in between. A line breakpoint requires
//  you to already know WHERE it happened - which is precisely what you
//  do not know.
//
//  A DATA BREAKPOINT inverts the question. Instead of "stop at this
//  line", you say "stop when these bytes change", and the debugger
//  tells you the line.
//
//  HOW IT WORKS (and why there are only four)
//  ------------------------------------------
//  x86-64 CPUs have four dedicated debug registers, DR0-DR3. Each can
//  hold one address and watch 1, 2, 4 or 8 bytes for read, write or
//  both. When the CPU touches that address it raises a debug exception.
//  This is a HARDWARE WATCHPOINT: it costs literally zero performance.
//
//  Ask for a fifth, or for a region larger than 8 bytes, and GDB falls
//  back to a SOFTWARE WATCHPOINT: it single-steps the entire program
//  and compares the value after every instruction. That is correct but
//  roughly 1000x slower. GDB will tell you which kind you got -
//  "Hardware watchpoint 2" vs "Watchpoint 2". Always read that line.
//
//  THE THREE FLAVOURS (GDB names)
//      watch  EXPR     stop when the value CHANGES   (write watchpoint)
//      rwatch EXPR     stop when it is READ
//      awatch EXPR     stop on read OR write
//
//  IN THE VS CODE UI
//      Right-click a variable in the VARIABLES panel ->
//          "Break on Value Change"
//      It appears in the BREAKPOINTS panel as a data breakpoint.
//      For anything more specific (an address, a read watch, a
//      condition) use the DEBUG CONSOLE:
//          -exec watch config.max_connections
//          -exec watch -l *(int*)0x41eeb0        # -l = watch the LOCATION
//          -exec rwatch g_shutdown_flag
//          -exec watch ptr->field if ptr->field > 100
//
//  THE SCOPE TRAP
//  A watchpoint on a local dies when its frame returns, and GDB says
//  "Watchpoint 2 deleted because the program has left the block in
//  which its expression is valid." To follow a specific memory location
//  regardless of scope, watch the ADDRESS, not the name:
//      -exec watch -l *(int*)&obj.field
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <cstring>
#include <cstdint>

// ---------------------------------------------------------------------
//  A configuration object. One of its fields gets corrupted somewhere
//  in the middle of a long sequence of plausible-looking calls.
// ---------------------------------------------------------------------
struct Config {
    char          name[16];
    std::int32_t  max_connections;    // <-- the victim
    std::int32_t  timeout_ms;
    std::int32_t  retry_count;
};

static Config g_config;

// Some perfectly innocent-looking helpers.
static void apply_defaults()
{
    std::memset(&g_config, 0, sizeof g_config);
    std::strncpy(g_config.name, "production", sizeof g_config.name - 1);
    g_config.max_connections = 256;
    g_config.timeout_ms      = 5000;
    g_config.retry_count     = 3;
}

static void tune_for_latency()      { g_config.timeout_ms = 1500; }
static void tune_for_reliability()  { g_config.retry_count = 5; }
static void log_config()
{
    std::cout << "  config: name=" << g_config.name
              << " max_conn=" << g_config.max_connections
              << " timeout=" << g_config.timeout_ms
              << " retry=" << g_config.retry_count << '\n';
}

// ---------------------------------------------------------------------
//  THE CULPRIT. It does not mention max_connections at all. It writes
//  past the end of `name`, and the next 4 bytes of the struct happen to
//  be max_connections.
//
//  Finding this by reading code means auditing every function that
//  touches g_config - including the ones that provably do not touch the
//  field. A watchpoint finds it in one keystroke.
// ---------------------------------------------------------------------
static void set_name(const char* new_name)
{
    // BUG: strcpy has no bounds. "staging-cluster-eu-west-1" is 25 bytes
    // and `name` is 16, so bytes 16..25 land in max_connections and
    // timeout_ms.
    std::strcpy(g_config.name, new_name);
}

// A second scenario: tracking a value through a container.
struct Account {
    std::string  owner;
    std::int64_t balance_cents;
};

static void apply_transaction(std::vector<Account>& accounts,
                              std::size_t idx, std::int64_t delta)
{
    accounts[idx].balance_cents += delta;
}

int main()
{
    std::cout << "=== scenario 1: a field corrupted by a neighbour ===\n";

    apply_defaults();
    std::cout << "after defaults:\n";
    log_config();

    // =================================================================
    //  <<< DATA BREAKPOINT >>>
    //  Put a LINE breakpoint on the next line and press F5 so the
    //  program is stopped and g_config exists. Then either:
    //
    //    (a) In VARIABLES, expand g_config, right-click
    //        `max_connections` -> "Break on Value Change"
    //    (b) Or in the DEBUG CONSOLE:
    //            -exec watch g_config.max_connections
    //
    //  Then press F5. The debugger stops INSIDE strcpy, called from
    //  set_name(), and prints:
    //
    //      Hardware watchpoint 2: g_config.max_connections
    //      Old value = 256
    //      New value = 1668178803
    //
    //  You have the culprit, the old value and the new value, without
    //  knowing in advance where to look.
    // =================================================================
    std::cout << "\nrunning a sequence of tuning calls...\n";

    tune_for_latency();
    log_config();

    tune_for_reliability();
    log_config();

    set_name("staging-cluster-eu-west-1");   // <-- the actual culprit
    log_config();

    tune_for_latency();
    log_config();

    std::cout << "\nmax_connections should still be 256. Is it?  "
              << g_config.max_connections << '\n';

    // -----------------------------------------------------------------
    std::cout << "\n=== scenario 2: watching an element inside a vector ===\n";

    std::vector<Account> accounts{
        { "alice", 100000 },
        { "bob",    50000 },
        { "carol",  75000 },
    };

    // =================================================================
    //  <<< ADDRESS WATCHPOINT >>>
    //  Breakpoint on the next line. Then in the DEBUG CONSOLE:
    //
    //      -exec watch -l accounts[1].balance_cents
    //
    //  The `-l` matters: it resolves the expression to an ADDRESS once
    //  and watches that address. Without it, GDB re-evaluates the
    //  expression (which involves calling into std::vector) at every
    //  step, and may fall back to a slow software watchpoint.
    //
    //  Then F5 repeatedly: you stop on every transaction that touches
    //  bob's balance and on nothing else.
    //
    //  A conditional version - only large movements:
    //      -exec watch -l accounts[1].balance_cents if accounts[1].balance_cents < 0
    // =================================================================
    std::cout << "applying transactions...\n";

    apply_transaction(accounts, 0,  -2500);
    apply_transaction(accounts, 1,  -1000);
    apply_transaction(accounts, 2, +12000);
    apply_transaction(accounts, 1, -60000);   // bob goes negative here
    apply_transaction(accounts, 0,  +3000);
    apply_transaction(accounts, 1,  +5000);

    for (const Account& a : accounts)
        std::cout << "  " << a.owner << ": " << a.balance_cents << '\n';

    // -----------------------------------------------------------------
    std::cout << "\n=== scenario 3: a READ watchpoint ===\n";
    //
    //  Sometimes the question is "who is READING this?" - for example,
    //  tracking down which subsystem still depends on a flag you want
    //  to delete.
    //
    //      -exec rwatch g_config.retry_count
    //
    //  Read watchpoints are hardware-only; GDB cannot emulate them in
    //  software, so you get at most 4 and they must be <= 8 bytes.
    std::cout << "retry_count read by log_config: ";
    log_config();

    return 0;
}
