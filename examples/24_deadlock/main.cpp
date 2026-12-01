// =====================================================================
//  EXAMPLE 24 - Deadlock: diagnosing a program that has stopped
// =====================================================================
//
//  A DEADLOCK IS THE EASIEST BUG TO DIAGNOSE AND THE HARDEST TO NOTICE
//  -------------------------------------------------------------------
//  The program does not crash. It does not print an error. It simply
//  stops making progress, at 0% CPU, forever. Your monitoring says the
//  process is alive and healthy. Requests pile up. Nothing in the log.
//
//  But once you attach a debugger, the diagnosis is almost mechanical:
//  every deadlocked thread is parked inside a lock call, and the stack
//  tells you which lock it wants. Match up who holds what, and you have
//  it.
//
//  THE FOUR CONDITIONS (all must hold for deadlock)
//     1. Mutual exclusion   - a resource can be held by one thread
//     2. Hold and wait      - a thread holds one and waits for another
//     3. No preemption      - you cannot take a lock away
//     4. Circular wait      - A waits for B, B waits for A
//  Break any one and deadlock is impossible. In practice we break #4,
//  by imposing a global lock ORDER.
//
//  THE DIAGNOSIS RECIPE - memorise this, you will use it
//     1. The program hangs. Press the PAUSE button in VS Code (or
//        Ctrl+C in gdb, or attach with gdb -p <pid>).
//     2. -exec thread apply all bt
//     3. Look for threads inside __lll_lock_wait / pthread_mutex_lock /
//        std::mutex::lock / futex_wait.
//     4. For each, find which mutex it wants (the argument) and which
//        it already holds (look up its stack).
//     5. Draw the cycle. Fix the order.
//
//  INSPECTING A MUTEX DIRECTLY
//     glibc's pthread_mutex_t has an __owner field containing the TID
//     of the holding thread:
//         -exec p mutex_a.native_handle()->__data.__owner
//     Match that TID against `info threads`. That is how you identify
//     the holder when the stacks are ambiguous.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <thread>
#include <mutex>
#include <shared_mutex>
#include <chrono>
#include <atomic>
#include <functional>
#include <pthread.h>

static void name_thread(const char* n) { pthread_setname_np(pthread_self(), n); }

// ---------------------------------------------------------------------
//  CLASSIC: the AB-BA deadlock.
//  Two accounts, two mutexes, two threads transferring in opposite
//  directions. Each grabs its source account's lock, then waits forever
//  for the destination's.
// ---------------------------------------------------------------------
struct Account {
    std::string  name;
    std::mutex   m;
    long         balance;
};

static Account g_alice{ "alice", {}, 1000 };
static Account g_bob  { "bob",   {}, 1000 };

// THE BROKEN VERSION
void transfer_deadlocking(Account& from, Account& to, long amount)
{
    std::lock_guard<std::mutex> l1(from.m);        // take source lock

    // The sleep just widens the window so the deadlock is reliable.
    // Remove it and the bug becomes intermittent - which is exactly how
    // it behaves in production.
    std::this_thread::sleep_for(std::chrono::milliseconds(50));

    // <<< BREAKPOINT >>> here. Two threads will be stopped on this
    // line, each holding the other's target. Then step once.
    std::lock_guard<std::mutex> l2(to.m);          // wait for dest lock

    from.balance -= amount;
    to.balance   += amount;
}

// FIX 1 - std::scoped_lock (C++17). Takes both atomically, using a
// deadlock-avoidance algorithm internally. This is the right answer.
void transfer_scoped_lock(Account& from, Account& to, long amount)
{
    std::scoped_lock lock(from.m, to.m);           // never deadlocks
    from.balance -= amount;
    to.balance   += amount;
}

// FIX 2 - a global lock ORDER. Always take the lower address first.
// Use this when you cannot take both at once (e.g. they are acquired in
// different functions).
void transfer_ordered(Account& from, Account& to, long amount)
{
    Account* first  = &from;
    Account* second = &to;
    if (first > second) std::swap(first, second);   // order by address

    std::lock_guard<std::mutex> l1(first->m);
    std::lock_guard<std::mutex> l2(second->m);
    from.balance -= amount;
    to.balance   += amount;
}

// FIX 3 - try_lock with backoff. For when you cannot impose an order.
bool transfer_try(Account& from, Account& to, long amount)
{
    for (int attempt = 0; attempt < 100; ++attempt) {
        std::unique_lock<std::mutex> l1(from.m, std::try_to_lock);
        if (!l1) { std::this_thread::yield(); continue; }

        std::unique_lock<std::mutex> l2(to.m, std::try_to_lock);
        if (!l2) {
            l1.unlock();                 // back off, release and retry
            std::this_thread::sleep_for(std::chrono::microseconds(100));
            continue;
        }
        from.balance -= amount;
        to.balance   += amount;
        return true;
    }
    return false;                        // gave up - report, do not hang
}

// ---------------------------------------------------------------------
//  SELF-DEADLOCK: locking the same non-recursive mutex twice.
//  Happens when a public method that locks calls another public method
//  that also locks. Extremely common in class design.
// ---------------------------------------------------------------------
class BrokenCache {
public:
    void put(const std::string& k, int v)
    {
        std::lock_guard<std::mutex> lock(m_);
        data_.push_back({ k, v });
        // BUG: this public method locks m_ again. std::mutex is NOT
        // recursive -> undefined behaviour, in practice a hang.
        // evict_if_needed();            // <-- uncomment to deadlock
    }

    void evict_if_needed()
    {
        std::lock_guard<std::mutex> lock(m_);       // same mutex, again
        if (data_.size() > 100) data_.erase(data_.begin());
    }

private:
    std::mutex m_;
    std::vector<std::pair<std::string,int>> data_;
};

// THE FIX: split into a public locking method and a private non-locking
// one. The naming convention "_locked" means "caller must hold the lock".
class CorrectCache {
public:
    void put(const std::string& k, int v)
    {
        std::lock_guard<std::mutex> lock(m_);
        data_.push_back({ k, v });
        evict_if_needed_locked();        // no second lock
    }
    void evict_if_needed()
    {
        std::lock_guard<std::mutex> lock(m_);
        evict_if_needed_locked();
    }
private:
    void evict_if_needed_locked()        // PRECONDITION: m_ is held
    {
        if (data_.size() > 100) data_.erase(data_.begin());
    }
    std::mutex m_;
    std::vector<std::pair<std::string,int>> data_;
};

// ---------------------------------------------------------------------
//  LOCK + CALLBACK: holding a lock while calling unknown code.
//  The callback may lock something else, or call back into you.
//  This is the most common deadlock in real systems.
// ---------------------------------------------------------------------
class EventBus {
public:
    using Handler = std::function<void()>;

    void subscribe(Handler h)
    {
        std::lock_guard<std::mutex> lock(m_);
        handlers_.push_back(std::move(h));
    }

    // BROKEN: calls user code while holding the lock. If a handler
    // calls subscribe(), you self-deadlock. If it takes another lock,
    // you have an unknown lock order.
    void publish_broken()
    {
        std::lock_guard<std::mutex> lock(m_);
        for (auto& h : handlers_) h();
    }

    // CORRECT: copy under the lock, call outside it.
    void publish()
    {
        std::vector<Handler> snapshot;
        {
            std::lock_guard<std::mutex> lock(m_);
            snapshot = handlers_;
        }
        for (auto& h : snapshot) h();    // no lock held here
    }

private:
    std::mutex           m_;
    std::vector<Handler> handlers_;
};

int main(int argc, char** argv)
{
    bool do_deadlock = (argc > 1 && std::string(argv[1]) == "--deadlock");

    std::cout << "=== correct transfers (scoped_lock) ===\n";
    {
        std::vector<std::thread> ts;
        for (int i = 0; i < 4; ++i) {
            ts.emplace_back([i] {
                name_thread(("xfer-ab-" + std::to_string(i)).c_str());
                for (int k = 0; k < 1000; ++k)
                    transfer_scoped_lock(g_alice, g_bob, 1);
            });
            ts.emplace_back([i] {
                name_thread(("xfer-ba-" + std::to_string(i)).c_str());
                for (int k = 0; k < 1000; ++k)
                    transfer_scoped_lock(g_bob, g_alice, 1);
            });
        }
        for (auto& t : ts) t.join();
        std::cout << "  alice=" << g_alice.balance
                  << " bob=" << g_bob.balance
                  << " total=" << (g_alice.balance + g_bob.balance)
                  << "  (total must stay 2000)\n";
    }

    std::cout << "\n=== ordered transfers ===\n";
    {
        std::vector<std::thread> ts;
        ts.emplace_back([] { for (int k=0;k<1000;++k) transfer_ordered(g_alice,g_bob,1); });
        ts.emplace_back([] { for (int k=0;k<1000;++k) transfer_ordered(g_bob,g_alice,1); });
        for (auto& t : ts) t.join();
        std::cout << "  total=" << (g_alice.balance + g_bob.balance) << '\n';
    }

    std::cout << "\n=== event bus ===\n";
    {
        EventBus bus;
        std::atomic<int> fired{ 0 };
        bus.subscribe([&] { ++fired; });
        bus.subscribe([&] { ++fired; });
        bus.publish();
        std::cout << "  handlers fired: " << fired.load() << '\n';
    }

    if (!do_deadlock) {
        std::cout << "\n=== deadlock demo ===\n"
                     "  Run with --deadlock to hang the program on purpose,\n"
                     "  then follow the README to diagnose it.\n"
                     "  (Set \"args\": [\"--deadlock\"] in launch.json.)\n";
        return 0;
    }

    std::cout << "\n=== DEADLOCKING NOW - the program will hang ===\n";
    std::cout << "  Press the PAUSE button in VS Code, then run\n"
                 "      -exec thread apply all bt\n"
                 "  in the DEBUG CONSOLE.\n";
    std::cout.flush();

    std::thread t1([] {
        name_thread("alice->bob");
        transfer_deadlocking(g_alice, g_bob, 100);
    });
    std::thread t2([] {
        name_thread("bob->alice");
        transfer_deadlocking(g_bob, g_alice, 100);
    });

    t1.join();      // never returns
    t2.join();
    std::cout << "  never reached\n";
    return 0;
}
