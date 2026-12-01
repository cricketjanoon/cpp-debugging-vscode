// =====================================================================
//  EXAMPLE 11 - Use-after-free, double-free, and ownership confusion
// =====================================================================
//
//  WHY THIS IS THE BUG THAT EATS WEEKS
//  -----------------------------------
//  `delete p` does not erase anything and does not return memory to the
//  operating system. It hands the block back to the allocator's free
//  list. The bytes are still there. The page is still mapped and
//  writable. So:
//
//      - reading freed memory usually SUCCEEDS and returns stale data
//      - writing freed memory usually SUCCEEDS and corrupts either the
//        allocator's bookkeeping or whoever got the block next
//      - the crash happens later, elsewhere, in innocent code
//      - whether it happens at all depends on allocation timing, which
//        depends on load, which is why it only reproduces in production
//
//  THE FOUR FACES OF THE SAME MISTAKE
//
//    USE AFTER FREE   read or write through a pointer after delete
//    DOUBLE FREE      delete the same block twice. The allocator's free
//                     list becomes a loop; later allocations hand the
//                     same block to two different owners.
//    MISMATCHED FREE  new/delete[], new[]/delete, malloc/delete,
//                     new/free. Different bookkeeping, undefined result.
//    OWNERSHIP BUG    two objects both think they own one block. One
//                     deletes; the other has a dangling pointer. This
//                     is the root cause of most of the above.
//
//  THE REAL FIX IS NOT "BE CAREFUL"
//  It is to make ownership explicit in the type system:
//      std::unique_ptr<T>   exactly one owner, freed automatically
//      std::shared_ptr<T>   shared ownership, reference counted
//      std::vector<T>       owns its elements
//      T&  /  T*  / span    observers that own NOTHING
//  See example 20.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <cstring>
#include <cstdlib>
#include <cstdio>

// ---------------------------------------------------------------------
//  A deliberately 1990s-style resource class with a broken ownership
//  model. Every bug below follows from the missing rule-of-three.
// ---------------------------------------------------------------------
class Buffer {
public:
    explicit Buffer(std::size_t n)
        : data_(new unsigned char[n]), size_(n)
    {
        std::memset(data_, 0xAA, n);
        std::cout << "    Buffer(" << n << ") allocated at "
                  << static_cast<void*>(data_) << '\n';
    }

    ~Buffer()
    {
        std::cout << "    ~Buffer freeing " << static_cast<void*>(data_) << '\n';
        delete[] data_;
        // Defensive habit: poison the pointer so a later use crashes
        // immediately and loudly instead of silently succeeding.
        // data_ = nullptr;      <-- uncomment to see the difference
    }

    // NOTE: no copy constructor and no copy assignment are declared.
    // The compiler generates MEMBERWISE copies, which copy the POINTER.
    // Two Buffers now own the same block. This is the bug factory.

    unsigned char*  data()  { return data_; }
    std::size_t     size() const { return size_; }

private:
    unsigned char* data_;
    std::size_t    size_;
};

// ---------------------------------------------------------------------
//  CASE 1 - plain use after free.
// ---------------------------------------------------------------------
struct Connection {
    int          fd;
    std::string  peer;
    std::size_t  bytes_sent;
};

void case_use_after_free()
{
    std::cout << "\n--- CASE 1: use after free ---\n";

    Connection* c = new Connection{ 42, "10.0.0.7", 0 };

    // <<< BREAKPOINT >>> Note c's address and expand *c.
    std::cout << "  live: " << static_cast<void*>(c)
              << " fd=" << c->fd << " peer=" << c->peer << '\n';

    delete c;
    // c is NOT changed by delete. It still points at the freed block.

    // <<< BREAKPOINT >>> Expand *c again. Often still readable.
    // In the DEBUG CONSOLE:  -exec p *c
    // You will frequently see the data intact. That is the trap.
    std::cout << "  freed, pointer still = " << static_cast<void*>(c) << '\n';

    // The dangerous part: WRITING through it.
    c->bytes_sent = 99999;          // corrupts the allocator or a neighbour

    std::cout << "  read back after free: bytes_sent=" << c->bytes_sent << '\n';
}

// ---------------------------------------------------------------------
//  CASE 2 - the copy that shares a pointer (the real-world root cause).
// ---------------------------------------------------------------------
void case_shallow_copy()
{
    std::cout << "\n--- CASE 2: shallow copy -> double free ---\n";

    Buffer original(64);

    {
        // <<< BREAKPOINT >>> on the next line, then F10 over it.
        // In WATCH, compare:
        //      original.data()
        //      copy.data()
        // They are the SAME ADDRESS. Two objects, one block.
        Buffer copy = original;      // implicit, memberwise, pointer copied

        std::cout << "  original.data()=" << static_cast<void*>(original.data())
                  << "  copy.data()=" << static_cast<void*>(copy.data())
                  << (original.data() == copy.data() ? "  <-- SAME!" : "")
                  << '\n';

        // `copy` dies here -> ~Buffer -> delete[] the shared block.
    }

    // `original.data_` is now dangling. Using it is UB...
    std::cout << "  writing through original after copy died...\n";
    std::memset(original.data(), 0xBB, 8);

    // ...and when `original` dies at the end of this function, the SAME
    // block is deleted a second time: a double free.
    std::cout << "  (original is about to be destroyed -> double free)\n";
}

// ---------------------------------------------------------------------
//  CASE 3 - mismatched allocation and deallocation.
// ---------------------------------------------------------------------
void case_mismatched_free()
{
    std::cout << "\n--- CASE 3: mismatched new/delete forms ---\n";

    int* arr = new int[10];
    arr[0] = 1;
    std::cout << "  allocated with new[] at " << static_cast<void*>(arr) << '\n';

    // BUG: array allocated with new[], released with scalar delete.
    // For trivially destructible types this often "works" by luck.
    // For types with destructors it skips all but the first, and for
    // some allocators it frees the wrong address entirely (new[] may
    // store an element count just before the data).
    delete arr;            // <-- should be delete[] arr;

    char* s = static_cast<char*>(std::malloc(16));
    std::strcpy(s, "malloc'd");
    std::cout << "  malloc'd '" << s << "'\n";
    // BUG: malloc paired with delete.
    // delete s;           // <-- uncomment to see ASan scream
    std::free(s);          // correct
}

// ---------------------------------------------------------------------
//  CASE 4 - a dangling pointer stored in a container. The realistic one.
// ---------------------------------------------------------------------
class Registry {
public:
    void add(Connection* c)        { entries_.push_back(c); }
    void remove_and_close(std::size_t i)
    {
        Connection* c = entries_[i];
        delete c;                  // freed...
        // BUG: ...but never removed from the vector. entries_[i] is a
        // dangling pointer that later code will happily dereference.
    }
    void report() const
    {
        for (Connection* c : entries_)
            std::cout << "    fd=" << c->fd << " peer=" << c->peer << '\n';
    }
    void close_all()
    {
        for (Connection* c : entries_) delete c;   // double-frees entry 1
        entries_.clear();
    }
private:
    std::vector<Connection*> entries_;
};

void case_registry()
{
    std::cout << "\n--- CASE 4: dangling pointer left in a container ---\n";
    Registry r;
    r.add(new Connection{ 10, "a.example", 0 });
    r.add(new Connection{ 11, "b.example", 0 });
    r.add(new Connection{ 12, "c.example", 0 });

    r.remove_and_close(1);         // frees entry 1, leaves it in the vector

    // <<< BREAKPOINT >>> here. The report below walks a dangling pointer.
    std::cout << "  report after close:\n";
    r.report();

    r.close_all();                 // deletes entry 1 a second time
}

// ---------------------------------------------------------------------
//  Cases 2 and 4 each KILL the process - one with a double free, one by
//  walking a dangling std::string. Only one of them can run per
//  execution, so they are selected by an argument. The first two cases
//  are survivable and run every time.
// ---------------------------------------------------------------------
int main(int argc, char** argv)
{
    // std::cout to a pipe is block-buffered, so a crash swallows the
    // last few lines. Unbuffering it means you see everything right up
    // to the fault. (This trap is example 29.)
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::cout.setf(std::ios::unitbuf);

    std::string mode = (argc > 1) ? argv[1] : "safe";

    case_use_after_free();         // survivable
    case_mismatched_free();        // survivable

    if (mode == "shallow") {
        case_shallow_copy();       // double free -> SIGABRT
    } else if (mode == "registry") {
        case_registry();           // dangling pointer -> SIGSEGV
    } else {
        std::cout << "\n--- the two FATAL cases ---\n"
                     "  Each one kills the process, so run them separately:\n"
                     "    ./build/bin/11_use_after_free shallow    (double free)\n"
                     "    ./build/bin/11_use_after_free registry   (dangling in a container)\n"
                     "  In launch.json set \"args\": [\"shallow\"] or [\"registry\"].\n";
    }

    std::cout << "\ndone\n";
    return 0;
}
