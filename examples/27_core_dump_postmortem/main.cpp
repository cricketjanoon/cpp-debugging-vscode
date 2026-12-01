// =====================================================================
//  EXAMPLE 27 - Post-mortem debugging: core dumps
// =====================================================================
//
//  WHAT A CORE DUMP IS
//  -------------------
//  When a process dies from certain signals (SIGSEGV, SIGABRT, SIGBUS,
//  SIGFPE, SIGILL, SIGQUIT), the kernel can write a snapshot of its
//  entire memory to a file: every thread's stack and registers, the
//  heap, globals, and the list of loaded libraries.
//
//  Open that file with GDB and the program's final moment is frozen in
//  amber. You can walk the stack, inspect every variable, follow
//  pointers, print containers - everything except continue execution.
//
//  WHY IT MATTERS
//  A crash that happens once a week at 3am, on a customer's machine, in
//  a configuration you cannot reproduce, is not debuggable by any other
//  means. A core dump turns it into an ordinary debugging session.
//
//  GETTING CORES ENABLED - the part that trips everyone up
//
//    1. The size limit is usually 0, meaning "do not write cores":
//           ulimit -c              # shows 0
//           ulimit -c unlimited    # for this shell and its children
//
//    2. The destination is set by a kernel sysctl:
//           cat /proc/sys/kernel/core_pattern
//       If it starts with '|', cores are PIPED to a program. On modern
//       RHEL/Fedora/Ubuntu that is systemd-coredump, so there is no
//       `core` file in your directory - the dump is in the journal:
//           coredumpctl list
//           coredumpctl info <pid>
//           coredumpctl debug <pid>        # opens gdb directly
//           coredumpctl dump <pid> -o core # extract the file
//
//       To get plain files in the working directory instead (needs root):
//           sudo sysctl -w kernel.core_pattern=core.%e.%p
//       Useful %-codes: %e executable, %p pid, %t time, %s signal,
//                       %h hostname, %u uid
//
//    3. You can also make a core on demand, without a crash:
//           gcore <pid>                    # process keeps running
//           kill -QUIT <pid>               # SIGQUIT dumps and dies
//
//  THE RULE THAT MAKES CORES USELESS IF YOU GET IT WRONG
//    The binary you debug with MUST be the exact binary that crashed,
//    with its debug info. Rebuild between the crash and the analysis
//    and the addresses no longer line up: you get nonsense stacks.
//    In production: ship stripped binaries, keep the unstripped ones
//    (or separate .debug files) archived by build ID.
//          objcopy --only-keep-debug prog prog.debug
//          objcopy --strip-debug prog
//          objcopy --add-gnu-debuglink=prog.debug prog
//    Match them later with: file core.1234     (shows the build ID)
//                           readelf -n prog | grep -i "build id"
//
//  THIS PROGRAM CRASHES ON PURPOSE, in several different ways, so you
//  can practise reading each kind of core.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <cstring>
#include <cstdlib>
#include <cstdarg>
#include <cstdio>
#include <csignal>
#include <sys/resource.h>
#include <unistd.h>

// ---------------------------------------------------------------------
//  Realistic application state. The whole point of a core dump is that
//  all of this survives the crash and can be inspected.
// ---------------------------------------------------------------------
struct Order {
    long          id;
    std::string   customer;
    double        total;
    std::vector<std::string> items;
};

struct AppContext {
    std::string                   config_path;
    std::string                   build_version;
    long                          orders_processed = 0;
    std::map<std::string, long>   counters;
    std::vector<Order>            recent_orders;
    Order*                        current_order = nullptr;
};

static AppContext g_ctx;

// ---------------------------------------------------------------------
//  Breadcrumbs. A cheap, enormously effective technique: keep a small
//  ring buffer of "what was I doing" strings in a global. It costs
//  nothing at runtime and appears in every core dump.
// ---------------------------------------------------------------------
static char  g_breadcrumbs[16][128];
static int   g_breadcrumb_index = 0;

static void breadcrumb(const char* fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(g_breadcrumbs[g_breadcrumb_index % 16],
                   sizeof g_breadcrumbs[0], fmt, args);
    va_end(args);
    ++g_breadcrumb_index;
}

// ---------------------------------------------------------------------
//  A realistic call chain leading to a crash.
// ---------------------------------------------------------------------
static double apply_discount(Order& order, double pct)
{
    breadcrumb("apply_discount order=%ld pct=%.1f", order.id, pct);
    order.total *= (1.0 - pct / 100.0);
    return order.total;
}

static Order* find_order(std::vector<Order>& orders, long id)
{
    breadcrumb("find_order id=%ld in %zu orders", id, orders.size());
    for (Order& o : orders)
        if (o.id == id) return &o;
    return nullptr;
}

static void process_order(long id, double discount_pct)
{
    breadcrumb("process_order id=%ld", id);

    Order* o = find_order(g_ctx.recent_orders, id);
    g_ctx.current_order = o;

    // The bug: no null check. When `id` is not found, this crashes -
    // and `o`, `id`, and the whole g_ctx are in the core dump.
    apply_discount(*o, discount_pct);

    ++g_ctx.orders_processed;
    g_ctx.counters["processed"]++;
}

// Different crash flavours, so you can practise reading each.
static void crash_segv()
{
    breadcrumb("crash_segv");
    process_order(99999, 10.0);         // id not present -> null deref
}

static void crash_abort()
{
    breadcrumb("crash_abort");
    // A failed assertion, a std::terminate, a detected heap corruption,
    // or a sanitizer error all arrive here.
    std::vector<int> v;
    std::cout << "  calling v.at(10) on an empty vector\n";
    std::cout << v.at(10) << '\n';      // throws -> uncaught -> SIGABRT
}

static void crash_fpe()
{
    breadcrumb("crash_fpe");
    volatile int zero = 0;
    std::cout << "  dividing by zero (integer)\n";
    std::cout << (42 / zero) << '\n';   // SIGFPE
}

static void crash_stack_smash()
{
    breadcrumb("crash_stack_smash");
    char buf[16];
    // -fstack-protector (default on RHEL) catches this and aborts with
    // "*** stack smashing detected ***", which is also a core dump.
    std::strcpy(buf, "a string far longer than sixteen bytes, obviously");
    std::cout << buf << '\n';
}

int main(int argc, char** argv)
{
    // Try to raise the core size limit from inside the program. This is
    // a good habit for any service: it means you get a core even if the
    // operator forgot `ulimit -c unlimited`.
    rlimit rl{};
    getrlimit(RLIMIT_CORE, &rl);
    std::cout << "RLIMIT_CORE soft=" << (long)rl.rlim_cur
              << " hard=" << (long)rl.rlim_max << '\n';
    rl.rlim_cur = rl.rlim_max;
    setrlimit(RLIMIT_CORE, &rl);
    getrlimit(RLIMIT_CORE, &rl);
    std::cout << "after raising: soft=" << (long)rl.rlim_cur << '\n';
    std::cout << "PID = " << getpid() << '\n';

    // Populate realistic state so the core has something worth reading.
    g_ctx.config_path   = "/etc/orders/config.yaml";
    g_ctx.build_version = "2.7.1-rc3+gitabc123";
    g_ctx.counters["received"] = 3;
    g_ctx.recent_orders = {
        { 1001, "alice", 249.99, { "keyboard", "mouse" } },
        { 1002, "bob",    89.50, { "cable" } },
        { 1003, "carol", 1299.00,{ "laptop", "sleeve", "dock" } },
    };

    breadcrumb("startup version=%s", g_ctx.build_version.c_str());

    // Process some orders successfully first, so the state is realistic.
    process_order(1001, 10.0);
    process_order(1002,  5.0);

    std::string mode = (argc > 1) ? argv[1] : "segv";
    std::cout << "\ncrash mode: " << mode << "\n\n";

    if      (mode == "segv")  crash_segv();
    else if (mode == "abort") crash_abort();
    else if (mode == "fpe")   crash_fpe();
    else if (mode == "smash") crash_stack_smash();
    else {
        std::cout << "usage: 27_core_dump_postmortem [segv|abort|fpe|smash]\n";
        return 0;
    }

    std::cout << "not reached\n";
    return 0;
}
