// =====================================================================
//  EXAMPLE 26 - Attaching to an already-running process
// =====================================================================
//
//  WHY YOU NEED THIS
//  -----------------
//  Many of the bugs that matter cannot be reproduced by pressing F5:
//
//    - a service that misbehaves only after six hours of uptime
//    - a daemon started by systemd with a specific environment
//    - a process that is hung RIGHT NOW in production
//    - a bug that depends on real traffic, real data, real timing
//    - a program whose startup you cannot easily replicate
//
//  Attaching lets you walk up to a living process, freeze it, look
//  around, change things, and let it go again.
//
//  HOW IT WORKS
//  GDB calls ptrace(PTRACE_ATTACH, pid). The kernel stops the target
//  and makes GDB its tracer. Detaching resumes it. The process does not
//  know (mostly - see "detectable" below).
//
//  THE PERMISSION PROBLEM YOU WILL HIT ON THE FIRST TRY
//  Most Linux distributions set:
//      /proc/sys/kernel/yama/ptrace_scope = 1
//  which means "you may only attach to your own DESCENDANTS". Since
//  VS Code did not start your process, the attach fails with:
//      "ptrace: Operation not permitted."
//
//  Three fixes, in order of preference:
//      1. Run the attach as root (VS Code will prompt for a password,
//         if you set "pickerSupportsDebugging"/use sudo).
//      2. Temporarily allow it:
//             sudo sysctl kernel.yama.ptrace_scope=0
//         (resets on reboot; set it back to 1 when done)
//      3. Give gdb the capability:
//             sudo setcap cap_sys_ptrace+ep /usr/bin/gdb
//
//  THINGS TO KNOW BEFORE YOU ATTACH TO PRODUCTION
//    - Attaching STOPS the process. Every request in flight stalls.
//    - A health check may time out and get your container restarted.
//    - If you detach badly (kill gdb), the process may stay stopped.
//      Recover with:  kill -CONT <pid>
//    - `gcore <pid>` takes a snapshot and lets the process continue -
//      usually the better production choice. See example 27.
//    - A process CAN detect it is traced (TracerPid in /proc/self/status).
//
//  THIS PROGRAM
//  A long-running "service" with several named threads and a slowly
//  developing bug. Start it in a terminal, then attach from VS Code.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <thread>
#include <mutex>
#include <atomic>
#include <chrono>
#include <csignal>
#include <unistd.h>
#include <pthread.h>

static void name_thread(const char* n) { pthread_setname_np(pthread_self(), n); }

// ---------------------------------------------------------------------
//  Shared service state - exactly the sort of thing you want to inspect
//  on a live process.
// ---------------------------------------------------------------------
struct ServiceState {
    std::atomic<long>              requests_handled{ 0 };
    std::atomic<long>              requests_failed { 0 };
    std::atomic<long>              queue_depth     { 0 };
    std::atomic<bool>              shutdown        { false };

    std::mutex                     cache_mutex;
    std::map<std::string, long>    cache;             // guarded by cache_mutex
    long                           cache_hits  = 0;   // guarded by cache_mutex
    long                           cache_misses = 0;  // guarded by cache_mutex

    // A deliberately mutable "config" so you can change it from the
    // debugger and watch the running program's behaviour change.
    std::atomic<int>               log_level       { 1 };
    std::atomic<int>               max_queue_depth { 100 };
    std::atomic<bool>              feature_enabled { false };
};

static ServiceState g_state;

// A global you will flip from the debugger. `volatile` here only stops
// the compiler caching it in a register across the loop - it is not a
// thread-safety tool.
static volatile bool g_verbose_dump = false;

// ---------------------------------------------------------------------
//  Worker: simulates handling requests, and slowly leaks cache entries.
// ---------------------------------------------------------------------
static void worker(int id)
{
    name_thread(("worker-" + std::to_string(id)).c_str());

    long local_counter = 0;
    while (!g_state.shutdown.load()) {
        ++local_counter;

        std::string key = "key-" + std::to_string(local_counter % 500);

        {
            std::lock_guard<std::mutex> lock(g_state.cache_mutex);
            auto it = g_state.cache.find(key);
            if (it != g_state.cache.end()) {
                ++g_state.cache_hits;
                it->second += 1;
            } else {
                ++g_state.cache_misses;
                // THE SLOW BUG: this cache has no eviction. Over hours,
                // it grows without bound. Attaching lets you SEE the
                // size on a process that has been running for six hours,
                // which is exactly what you cannot do by restarting it.
                g_state.cache[key] = 1;
            }
        }

        g_state.requests_handled.fetch_add(1);
        if (local_counter % 97 == 0) g_state.requests_failed.fetch_add(1);
        g_state.queue_depth.store((local_counter * id) % 60);

        // <<< ATTACH TARGET >>> Put a breakpoint on the next line AFTER
        // you have attached. Note: a breakpoint in a hot loop will slow
        // the process to a crawl - use a condition.
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

// ---------------------------------------------------------------------
//  Reporter: prints a heartbeat so you can see the process is alive,
//  and so you notice when the debugger freezes it.
// ---------------------------------------------------------------------
static void reporter()
{
    name_thread("reporter");
    int tick = 0;
    while (!g_state.shutdown.load()) {
        std::this_thread::sleep_for(std::chrono::seconds(2));
        ++tick;

        std::size_t cache_size;
        long hits, misses;
        {
            std::lock_guard<std::mutex> lock(g_state.cache_mutex);
            cache_size = g_state.cache.size();
            hits   = g_state.cache_hits;
            misses = g_state.cache_misses;
        }

        std::cout << "[tick " << tick << "] "
                  << "handled=" << g_state.requests_handled.load()
                  << " failed=" << g_state.requests_failed.load()
                  << " qdepth=" << g_state.queue_depth.load()
                  << " cache=" << cache_size
                  << " hits=" << hits << " misses=" << misses
                  << " loglevel=" << g_state.log_level.load()
                  << " feature=" << g_state.feature_enabled.load()
                  << '\n';

        if (g_verbose_dump) {
            std::cout << "   verbose dump requested from the debugger!\n";
            g_verbose_dump = false;
        }
        std::cout.flush();
    }
}

// A function you can call from the debugger: -exec call dump_state()
// Having one of these in any long-running service is a cheap superpower.
extern "C" void dump_state()
{
    std::lock_guard<std::mutex> lock(g_state.cache_mutex);
    std::cout << "=== dump_state() called from the debugger ===\n"
              << "  requests_handled : " << g_state.requests_handled.load() << '\n'
              << "  requests_failed  : " << g_state.requests_failed.load()  << '\n'
              << "  cache entries    : " << g_state.cache.size()            << '\n'
              << "  cache hits       : " << g_state.cache_hits              << '\n'
              << "  cache misses     : " << g_state.cache_misses            << '\n'
              << "  log level        : " << g_state.log_level.load()        << '\n';
    std::cout.flush();
}

// Another classic: a signal handler that dumps state. Then you do not
// even need a debugger - `kill -USR1 <pid>` prints the diagnostics.
extern "C" void on_sigusr1(int) { g_verbose_dump = true; }

int main(int argc, char** argv)
{
    int seconds = (argc > 1) ? std::atoi(argv[1]) : 300;

    std::signal(SIGUSR1, on_sigusr1);

    std::cout << "=====================================================\n"
              << " long-running service, PID = " << getpid() << '\n'
              << "=====================================================\n"
              << " Attach with VS Code:\n"
              << "   Run & Debug -> 'C++: Attach to a running process'\n"
              << "   -> pick PID " << getpid() << '\n'
              << '\n'
              << " Or from a terminal:\n"
              << "   gdb -p " << getpid() << '\n'
              << '\n'
              << " Or dump every thread's stack without stopping for long:\n"
              << "   gdb -p " << getpid() << " -batch -ex 'thread apply all bt'\n"
              << '\n'
              << " Or ask it to report via signal:\n"
              << "   kill -USR1 " << getpid() << '\n'
              << '\n'
              << " Running for " << seconds << " seconds.\n"
              << "=====================================================\n";
    std::cout.flush();

    std::vector<std::thread> workers;
    for (int i = 1; i <= 3; ++i) workers.emplace_back(worker, i);
    std::thread rep(reporter);

    std::this_thread::sleep_for(std::chrono::seconds(seconds));
    g_state.shutdown.store(true);

    for (auto& t : workers) t.join();
    rep.join();

    std::cout << "shutting down. final cache size: "
              << g_state.cache.size() << '\n';
    return 0;
}
