// =====================================================================
//  EXAMPLE 23 - Data races: multithreaded debugging and ThreadSanitizer
// =====================================================================
//
//  WHAT A DATA RACE IS, PRECISELY
//  ------------------------------
//  Two threads access the same memory location, at least one access is
//  a WRITE, and there is no synchronisation ordering them. That is the
//  definition. If it holds, your program has UNDEFINED BEHAVIOUR - not
//  "an unpredictable value", undefined behaviour for the whole program.
//
//  WHY `counter++` IS NOT ATOMIC
//      load   eax, [counter]      <- thread B can run here
//      add    eax, 1              <- and here
//      store  [counter], eax      <- and here
//  Two threads interleaving those three instructions lose updates. With
//  two threads each adding 1,000,000 you typically see ~1.3 million,
//  not 2 million - and a different number every run.
//
//  WHY DEBUGGING THIS BY HAND BARELY WORKS
//    - Setting a breakpoint SERIALISES the threads, so the race stops
//      happening. This is the classic "heisenbug".
//    - Adding a print statement does the same.
//    - The failure rate may be 1 in 10,000 runs, and 1 in 10 under load.
//    - The corruption may surface in a completely different subsystem.
//
//  THE TOOL THAT ACTUALLY WORKS: ThreadSanitizer
//      g++ -fsanitize=thread -g
//  TSan tracks a "happens-before" relation over every memory access and
//  every synchronisation operation. It reports a race even when the bad
//  interleaving did NOT occur on this run - it reasons about the
//  ordering, not the timing. That is why it finds races that have never
//  been observed in production.
//
//  Costs: 5-15x slower, 5-10x more memory. Run your test suite under it
//  in CI, not your production binary.
//  TSan cannot be combined with ASan.
//
//  VS CODE'S THREAD SUPPORT
//    The CALL STACK panel lists every thread. Click one to inspect its
//    stack and locals. When you hit a breakpoint, by default ALL
//    threads stop (that is cpptools' "all" stop mode). The DEBUG
//    toolbar's step buttons apply to the selected thread.
//    Essential GDB commands:
//        -exec info threads
//        -exec thread 3
//        -exec thread apply all bt
//        -exec set scheduler-locking on     <- step ONE thread only
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <map>
#include <thread>
#include <mutex>
#include <shared_mutex>
#include <atomic>
#include <chrono>
#include <algorithm>

// ---------------------------------------------------------------------
//  RACE 1 - the unsynchronised counter. The canonical example.
// ---------------------------------------------------------------------
static long g_racy_counter = 0;        // <-- no protection at all

void race_increment(int iterations)
{
    for (int i = 0; i < iterations; ++i) {
        // <<< BREAKPOINT >>> here, then look at CALL STACK: you will
        // see all four threads. Click between them. Notice that just
        // by stopping here you have probably made the race vanish.
        ++g_racy_counter;             // load, add, store - not atomic
    }
}

// The two correct versions, for comparison.
static std::atomic<long> g_atomic_counter{ 0 };
static long              g_locked_counter = 0;
static std::mutex        g_counter_mutex;

void atomic_increment(int iterations)
{
    for (int i = 0; i < iterations; ++i)
        g_atomic_counter.fetch_add(1, std::memory_order_relaxed);
}

void locked_increment(int iterations)
{
    for (int i = 0; i < iterations; ++i) {
        std::lock_guard<std::mutex> lock(g_counter_mutex);
        ++g_locked_counter;
    }
}

// ---------------------------------------------------------------------
//  RACE 2 - an unsynchronised container. Far worse than a counter:
//  this corrupts the structure itself, and crashes somewhere else.
// ---------------------------------------------------------------------
static std::vector<int> g_shared_vector;     // <-- unprotected

void race_push(int n)
{
    for (int i = 0; i < n; ++i) {
        // Two threads reallocating concurrently -> double free, lost
        // elements, or a size that does not match the buffer.
        // This is how a "random crash inside std::vector" is born.
        g_shared_vector.push_back(i);
    }
}

// ---------------------------------------------------------------------
//  RACE 3 - the "benign" race that is not benign: a stop flag.
//
//  A plain bool read in a loop may be hoisted out of the loop by the
//  optimiser, because without synchronisation the compiler is entitled
//  to assume nothing else changes it. The loop becomes infinite.
//  At -O0 it usually works. At -O2 it may hang forever.
// ---------------------------------------------------------------------
static bool              g_stop_plain  = false;     // BROKEN
static std::atomic<bool> g_stop_atomic{ false };    // correct

void worker_plain(long& spins)
{
    while (!g_stop_plain) { ++spins; }      // may never see the write
}

void worker_atomic(long& spins)
{
    while (!g_stop_atomic.load(std::memory_order_acquire)) { ++spins; }
}

// ---------------------------------------------------------------------
//  RACE 4 - check-then-act. The lock is held for the check but not for
//  the action, so the state can change in between.
// ---------------------------------------------------------------------
class BrokenBank {
public:
    void deposit(int amount)
    {
        std::lock_guard<std::mutex> lock(m_);
        balance_ += amount;
    }

    bool withdraw(int amount)
    {
        // BUG: the lock is released at the end of this scope...
        bool ok;
        {
            std::lock_guard<std::mutex> lock(m_);
            ok = balance_ >= amount;
        }
        // ...and HERE another thread can withdraw the same money.
        // The yield just widens the window so the bug is reproducible;
        // without it the failure is rare and load-dependent, which is
        // exactly how it behaves in production.
        std::this_thread::yield();

        if (ok) {
            std::lock_guard<std::mutex> lock(m_);
            balance_ -= amount;          // may go negative
            return true;
        }
        return false;
    }

    int balance() { std::lock_guard<std::mutex> lock(m_); return balance_; }

private:
    std::mutex m_;
    int        balance_ = 0;
};

class CorrectBank {
public:
    void deposit(int amount)
    {
        std::lock_guard<std::mutex> lock(m_);
        balance_ += amount;
    }
    bool withdraw(int amount)
    {
        // The check AND the action under ONE lock acquisition.
        std::lock_guard<std::mutex> lock(m_);
        if (balance_ < amount) return false;
        balance_ -= amount;
        return true;
    }
    int balance() { std::lock_guard<std::mutex> lock(m_); return balance_; }
private:
    std::mutex m_;
    int        balance_ = 0;
};

// ---------------------------------------------------------------------
//  Naming threads makes the debugger enormously easier to use.
//  pthread_setname_np shows up in `info threads` and in the VS Code
//  CALL STACK panel. Do this in every real program.
// ---------------------------------------------------------------------
#include <pthread.h>
static void name_this_thread(const char* name)
{
    pthread_setname_np(pthread_self(), name);   // max 15 chars + NUL
}

int main()
{
    const int ITER = 200000;
    const int NTHREADS = 4;

    std::cout << "=== RACE 1: unsynchronised counter ===\n";
    {
        std::vector<std::thread> ts;
        for (int i = 0; i < NTHREADS; ++i)
            ts.emplace_back([&, i] {
                name_this_thread(("racer-" + std::to_string(i)).c_str());
                race_increment(ITER);
            });
        for (auto& t : ts) t.join();

        std::cout << "  expected : " << (long)NTHREADS * ITER << '\n';
        std::cout << "  got      : " << g_racy_counter
                  << "   <-- run it again, you get a different number\n";
        std::cout << "  lost     : " << ((long)NTHREADS * ITER - g_racy_counter)
                  << " updates\n";
    }

    {
        std::vector<std::thread> ts;
        for (int i = 0; i < NTHREADS; ++i) ts.emplace_back(atomic_increment, ITER);
        for (auto& t : ts) t.join();
        std::cout << "  atomic   : " << g_atomic_counter.load() << "  (correct)\n";
    }
    {
        std::vector<std::thread> ts;
        for (int i = 0; i < NTHREADS; ++i) ts.emplace_back(locked_increment, ITER);
        for (auto& t : ts) t.join();
        std::cout << "  mutex    : " << g_locked_counter << "  (correct)\n";
    }

    std::cout << "\n=== RACE 3: the stop flag ===\n";
    {
        long spins_a = 0;
        std::thread t([&] { name_this_thread("spinner"); worker_atomic(spins_a); });
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        g_stop_atomic.store(true, std::memory_order_release);
        t.join();
        std::cout << "  atomic flag: thread stopped after " << spins_a << " spins\n";
        std::cout << "  (the plain `bool` version is in the source; at -O2 it\n"
                     "   can spin forever because the load is hoisted out of\n"
                     "   the loop. Never use a plain bool as a stop flag.)\n";
    }

    std::cout << "\n=== RACE 4: check-then-act ===\n";
    {
        BrokenBank bank;
        bank.deposit(1000);

        std::vector<std::thread> ts;
        for (int i = 0; i < 8; ++i)
            ts.emplace_back([&] {
                name_this_thread("withdrawer");
                for (int k = 0; k < 500; ++k) bank.withdraw(10);
            });
        for (auto& t : ts) t.join();

        std::cout << "  BrokenBank final balance: " << bank.balance()
                  << "   <-- negative means money was withdrawn twice\n";

        CorrectBank good;
        good.deposit(1000);
        std::vector<std::thread> ts2;
        for (int i = 0; i < 8; ++i)
            ts2.emplace_back([&] { for (int k = 0; k < 500; ++k) good.withdraw(10); });
        for (auto& t : ts2) t.join();
        std::cout << "  CorrectBank final balance: " << good.balance()
                  << "   (never below 0)\n";
    }

    std::cout << "\n=== RACE 2: unsynchronised vector ===\n";
    std::cout << "  (enabled only under TSan/valgrind - it corrupts the heap)\n";
    // Uncomment to see a crash inside std::vector:
    // { std::vector<std::thread> ts;
    //   for (int i = 0; i < 4; ++i) ts.emplace_back(race_push, 10000);
    //   for (auto& t : ts) t.join(); }

    std::cout << "\nNow run the _san build (ThreadSanitizer). See README.\n";
    return 0;
}
