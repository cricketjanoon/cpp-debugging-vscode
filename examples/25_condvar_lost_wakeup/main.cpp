// =====================================================================
//  EXAMPLE 25 - Condition variables: lost wakeups and spurious wakeups
// =====================================================================
//
//  A CONDITION VARIABLE IS NOT A SIGNAL. IT IS A WAITING ROOM.
//  -----------------------------------------------------------
//  notify_one() wakes a thread that is ALREADY WAITING. If no thread is
//  waiting at that instant, the notification is simply discarded. There
//  is no queue, no memory, no "pending" state.
//
//  That single fact causes the LOST WAKEUP bug:
//
//      producer                      consumer
//      --------                      --------
//      queue.push(item)
//      cv.notify_one()      <-- nobody is waiting yet; dropped
//                                    cv.wait(lock)   <-- waits forever
//
//  THE FIX IS ALWAYS THE SAME: a PREDICATE.
//  The condition variable is only an optimisation that saves you from
//  polling. The real state lives in a variable you own, protected by
//  the mutex. You must:
//      1. hold the mutex while CHANGING the state
//      2. hold the mutex while CHECKING the state
//      3. re-check the state in a LOOP after every wake
//
//      while (!predicate()) cv.wait(lock);        // the manual form
//      cv.wait(lock, predicate);                  // the same thing
//
//  SPURIOUS WAKEUPS
//  pthread_cond_wait may return WITHOUT any notify at all. This is
//  permitted by POSIX and really happens (signals, futex requeue, some
//  kernel paths). A wait without a loop is therefore broken even in the
//  absence of lost wakeups. The predicate form handles both.
//
//  THE OTHER CLASSIC: notify_one() WITH MULTIPLE DIFFERENT CONDITIONS.
//  If waiters are waiting for different predicates on the same cv,
//  notify_one may wake a thread whose predicate is still false; it goes
//  back to sleep, and the thread that could have made progress never
//  gets told. Use notify_all, or a separate cv per condition.
//
//  DEBUGGING THEM
//    A thread blocked in a condition variable shows this stack:
//        futex_wait
//        __pthread_cond_wait_common
//        pthread_cond_wait
//        std::condition_variable::wait
//        your_function
//    It is NOT holding the mutex while parked - cv.wait() releases it
//    and re-acquires it on wake. That is the difference between a
//    deadlock (holding and waiting) and a lost wakeup (waiting for
//    something nobody will send).
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <deque>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <chrono>
#include <pthread.h>

static void name_thread(const char* n) { pthread_setname_np(pthread_self(), n); }

// =====================================================================
//  BROKEN QUEUE #1 - no predicate. Loses wakeups, and breaks on
//  spurious wakeups.
// =====================================================================
template <typename T>
class BrokenQueue {
public:
    void push(T item)
    {
        {
            std::lock_guard<std::mutex> lock(m_);
            q_.push_back(std::move(item));
        }
        cv_.notify_one();        // if nobody is waiting yet -> dropped
    }

    T pop()
    {
        std::unique_lock<std::mutex> lock(m_);

        // BUG 1: an `if` instead of a `while`. A spurious wakeup, or a
        //        wakeup consumed by another thread, drops you through
        //        with an empty queue.
        // BUG 2: no check BEFORE waiting. If push() already happened,
        //        the notify is long gone and we wait forever.
        //
        // <<< BREAKPOINT >>> here. When the program hangs, pause and
        // look at this thread's stack - it is parked in pthread_cond_wait.
        cv_.wait(lock);

        T item = std::move(q_.front());    // UB if q_ is empty!
        q_.pop_front();
        return item;
    }

private:
    std::mutex              m_;
    std::condition_variable cv_;
    std::deque<T>           q_;
};

// =====================================================================
//  CORRECT QUEUE - predicate, loop, shutdown flag.
//  This is the shape every production queue should have.
// =====================================================================
template <typename T>
class CorrectQueue {
public:
    void push(T item)
    {
        {
            std::lock_guard<std::mutex> lock(m_);
            q_.push_back(std::move(item));
        }
        // Notifying OUTSIDE the lock avoids the woken thread immediately
        // blocking on a mutex we still hold ("hurry up and wait").
        // Notifying INSIDE is also correct, just slightly slower.
        cv_.notify_one();
    }

    // Returns false when the queue is shut down and drained.
    bool pop(T& out)
    {
        std::unique_lock<std::mutex> lock(m_);

        // THE PREDICATE FORM. Equivalent to:
        //     while (!(!q_.empty() || closed_)) cv_.wait(lock);
        // It re-checks after every wake, so spurious wakeups and
        // already-satisfied conditions are both handled.
        cv_.wait(lock, [this] { return !q_.empty() || closed_; });

        if (q_.empty()) return false;      // closed and drained
        out = std::move(q_.front());
        q_.pop_front();
        return true;
    }

    // A timed version. Use this in production: it turns an eternal hang
    // into a log line you can alert on.
    bool pop_for(T& out, std::chrono::milliseconds timeout)
    {
        std::unique_lock<std::mutex> lock(m_);
        if (!cv_.wait_for(lock, timeout,
                          [this] { return !q_.empty() || closed_; })) {
            return false;                  // timed out
        }
        if (q_.empty()) return false;
        out = std::move(q_.front());
        q_.pop_front();
        return true;
    }

    void close()
    {
        {
            std::lock_guard<std::mutex> lock(m_);
            closed_ = true;
        }
        // notify_ALL: every waiter must learn about the shutdown, not
        // just one of them. Using notify_one here leaks threads.
        cv_.notify_all();
    }

    std::size_t size()
    {
        std::lock_guard<std::mutex> lock(m_);
        return q_.size();
    }

private:
    std::mutex              m_;
    std::condition_variable cv_;
    std::deque<T>           q_;
    bool                    closed_ = false;     // guarded by m_
};

// =====================================================================
//  THE OTHER CLASSIC: notify_one with two different predicates.
//  A bounded buffer where producers wait for space and consumers wait
//  for items, all on ONE condition variable.
// =====================================================================
class BoundedBufferBroken {
public:
    explicit BoundedBufferBroken(std::size_t cap) : cap_(cap) {}

    void put(int v)
    {
        std::unique_lock<std::mutex> lock(m_);
        cv_.wait(lock, [this] { return q_.size() < cap_; });
        q_.push_back(v);
        cv_.notify_one();      // BUG: may wake another PRODUCER, which
                               // sees the buffer still full and sleeps
                               // again - while a consumer waits forever.
    }

    int get()
    {
        std::unique_lock<std::mutex> lock(m_);
        cv_.wait(lock, [this] { return !q_.empty(); });
        int v = q_.front();
        q_.pop_front();
        cv_.notify_one();      // same bug in the other direction
        return v;
    }

private:
    std::mutex              m_;
    std::condition_variable cv_;
    std::deque<int>         q_;
    std::size_t             cap_;
};

// THE FIX: two condition variables, one per condition.
class BoundedBufferCorrect {
public:
    explicit BoundedBufferCorrect(std::size_t cap) : cap_(cap) {}

    void put(int v)
    {
        std::unique_lock<std::mutex> lock(m_);
        not_full_.wait(lock, [this] { return q_.size() < cap_; });
        q_.push_back(v);
        lock.unlock();
        not_empty_.notify_one();      // wakes a CONSUMER specifically
    }

    int get()
    {
        std::unique_lock<std::mutex> lock(m_);
        not_empty_.wait(lock, [this] { return !q_.empty(); });
        int v = q_.front();
        q_.pop_front();
        lock.unlock();
        not_full_.notify_one();       // wakes a PRODUCER specifically
        return v;
    }

private:
    std::mutex              m_;
    std::condition_variable not_full_, not_empty_;
    std::deque<int>         q_;
    std::size_t             cap_;
};

// ---------------------------------------------------------------------
int main(int argc, char** argv)
{
    bool show_bug = (argc > 1 && std::string(argv[1]) == "--lost-wakeup");

    std::cout << "=== the CORRECT queue: producer/consumer ===\n";
    {
        CorrectQueue<int> q;
        std::atomic<long> consumed{ 0 }, sum{ 0 };

        std::vector<std::thread> consumers;
        for (int i = 0; i < 3; ++i) {
            consumers.emplace_back([&, i] {
                name_thread(("consumer-" + std::to_string(i)).c_str());
                int item;
                // <<< BREAKPOINT >>> inside this loop. Pause the program
                // at any time and look at CALL STACK: idle consumers are
                // parked in pthread_cond_wait, NOT holding the mutex.
                while (q.pop(item)) { sum += item; ++consumed; }
            });
        }

        std::vector<std::thread> producers;
        for (int i = 0; i < 2; ++i) {
            producers.emplace_back([&, i] {
                name_thread(("producer-" + std::to_string(i)).c_str());
                for (int k = 0; k < 5000; ++k) q.push(k);
            });
        }

        for (auto& t : producers) t.join();
        q.close();                       // notify_all - every consumer exits
        for (auto& t : consumers) t.join();

        std::cout << "  consumed " << consumed.load() << " items, sum=" << sum.load()
                  << "  (expected 10000 items)\n";
    }

    std::cout << "\n=== bounded buffer with two condition variables ===\n";
    {
        BoundedBufferCorrect buf(4);
        std::atomic<long> total{ 0 };

        std::thread prod([&] {
            name_thread("bb-producer");
            for (int i = 1; i <= 1000; ++i) buf.put(i);
            for (int i = 0; i < 2; ++i) buf.put(-1);      // sentinels
        });
        std::vector<std::thread> cons;
        for (int i = 0; i < 2; ++i)
            cons.emplace_back([&] {
                name_thread("bb-consumer");
                for (;;) { int v = buf.get(); if (v < 0) break; total += v; }
            });

        prod.join();
        for (auto& t : cons) t.join();
        std::cout << "  total = " << total.load() << "  (expected 500500)\n";
    }

    std::cout << "\n=== the TIMED wait: turning a hang into a log line ===\n";
    {
        CorrectQueue<int> q;
        int item;
        auto start = std::chrono::steady_clock::now();
        bool got = q.pop_for(item, std::chrono::milliseconds(200));
        auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - start);
        std::cout << "  pop_for on an empty queue returned " << got
                  << " after " << elapsed.count() << " ms\n";
        std::cout << "  In production, prefer wait_for + a log line over\n"
                     "  wait(), so a lost wakeup becomes an alert rather\n"
                     "  than a silent hang.\n";
    }

    if (show_bug) {
        std::cout << "\n=== THE LOST WAKEUP (this will hang) ===\n";
        std::cout << "  The producer pushes and notifies BEFORE the\n"
                     "  consumer starts waiting. The notification is\n"
                     "  discarded, and pop() waits forever.\n"
                     "  Pause the debugger and run:\n"
                     "      -exec thread apply all bt\n";
        std::cout.flush();

        BrokenQueue<int> bq;
        bq.push(1);                  // notify with nobody waiting -> lost

        std::thread consumer([&] {
            name_thread("stuck-consumer");
            int v = bq.pop();        // the first pop succeeds (item is there)
            std::cout << "  got " << v << '\n';
            v = bq.pop();            // this one waits forever
            std::cout << "  got " << v << '\n';
        });
        consumer.join();
    } else {
        std::cout << "\n=== lost wakeup demo ===\n"
                     "  Run with --lost-wakeup to hang on purpose.\n"
                     "  (Set \"args\": [\"--lost-wakeup\"] in launch.json.)\n";
    }

    return 0;
}
