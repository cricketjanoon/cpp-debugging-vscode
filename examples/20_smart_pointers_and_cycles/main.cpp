// =====================================================================
//  EXAMPLE 20 - Smart pointers: ownership, reference counts, and the
//               shared_ptr cycle that never frees
// =====================================================================
//
//  SMART POINTERS ARE AN ANSWER TO THE QUESTION "WHO OWNS THIS?"
//  -------------------------------------------------------------
//    std::unique_ptr<T>   exactly one owner. Moving transfers it.
//                         Zero overhead - the same size and speed as a
//                         raw pointer. This should be your default.
//
//    std::shared_ptr<T>   shared ownership via a reference count. The
//                         object dies when the last shared_ptr does.
//                         Costs: 16 bytes (object ptr + control block
//                         ptr), an atomic increment/decrement on every
//                         copy, and a heap allocation for the control
//                         block.
//
//    std::weak_ptr<T>     observes a shared_ptr without owning it.
//                         You must lock() it to use it, which tells you
//                         whether the object is still alive. This is
//                         the tool that breaks cycles.
//
//  THE CONTROL BLOCK - the thing you inspect when debugging
//      shared_ptr<T> holds two pointers:
//          _M_ptr      -> your object
//          _M_refcount -> a control block containing
//                            use_count   (how many shared_ptr)
//                            weak_count  (how many weak_ptr, +1)
//                            the deleter
//      The OBJECT is destroyed when use_count hits 0.
//      The CONTROL BLOCK is freed when weak_count also hits 0.
//      That is why a weak_ptr keeps a small allocation alive after the
//      object is gone - and why make_shared (one allocation for both)
//      can hold the object's MEMORY alive even after its destructor ran.
//
//  THE BUG THIS EXAMPLE IS REALLY ABOUT: REFERENCE CYCLES
//      A -> B and B -> A, both shared_ptr. Each keeps the other alive.
//      use_count never reaches zero. Neither destructor ever runs.
//      Valgrind calls it "still reachable" or "definitely lost"
//      depending on whether anything outside points in.
//      No tool will tell you "this is a cycle" - you have to recognise
//      the shape. Learning to read use_count in the debugger is how.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <map>

static int g_live_nodes = 0;      // leaky Node
static int g_live_good  = 0;      // GoodNode (weak parent link)

// ---------------------------------------------------------------------
//  A tree/graph node. The parent link is where the cycle lives.
// ---------------------------------------------------------------------
struct Node {
    explicit Node(std::string n) : name(std::move(n))
    {
        ++g_live_nodes;
        std::cout << "    + Node(" << name << ")  live=" << g_live_nodes << '\n';
    }
    ~Node()
    {
        --g_live_nodes;
        std::cout << "    - ~Node(" << name << ") live=" << g_live_nodes << '\n';
    }

    std::string                          name;
    std::vector<std::shared_ptr<Node>>   children;

    // THE BUG: a shared_ptr back to the parent creates a cycle.
    std::shared_ptr<Node>                parent;

    // THE FIX (used in the second half of this file):
    // std::weak_ptr<Node>               parent;
};

// The same node type, but with a weak parent link.
struct GoodNode {
    explicit GoodNode(std::string n) : name(std::move(n))
    {
        ++g_live_good;
        std::cout << "    + GoodNode(" << name << ") live=" << g_live_good << '\n';
    }
    ~GoodNode()
    {
        --g_live_good;
        std::cout << "    - ~GoodNode(" << name << ") live=" << g_live_good << '\n';
    }

    std::string                              name;
    std::vector<std::shared_ptr<GoodNode>>   children;
    std::weak_ptr<GoodNode>                  parent;      // <-- weak!
};

// ---------------------------------------------------------------------
//  CASE 1 - unique_ptr: ownership you can see move.
// ---------------------------------------------------------------------
void case_unique_ptr()
{
    std::cout << "\n--- CASE 1: unique_ptr ---\n";

    auto a = std::make_unique<Node>("unique-A");

    // <<< BREAKPOINT >>> here. In VARIABLES:
    //      a    -> std::unique_ptr<Node> = {get() = 0x...}
    //      b    -> {get() = 0x0}      (empty)
    std::unique_ptr<Node> b;

    b = std::move(a);          // ownership transfers

    // <<< BREAKPOINT >>> here. `a` is now {get() = 0x0}. `b` holds the
    // pointer. Nothing was copied; the raw pointer simply moved and the
    // source was nulled. unique_ptr is exactly this and nothing more.
    std::cout << "    a is " << (a ? "non-null" : "null")
              << ", b is " << (b ? "non-null" : "null") << '\n';

    std::cout << "    sizeof(unique_ptr<Node>) = " << sizeof(a)
              << "  (same as a raw pointer: " << sizeof(Node*) << ")\n";
    std::cout << "    sizeof(shared_ptr<Node>) = "
              << sizeof(std::shared_ptr<Node>) << "  (two pointers)\n";
    // b's destructor deletes the Node here.
}

// ---------------------------------------------------------------------
//  CASE 2 - shared_ptr reference counting, visible.
// ---------------------------------------------------------------------
void case_shared_count()
{
    std::cout << "\n--- CASE 2: watching use_count ---\n";

    auto p1 = std::make_shared<Node>("shared");
    std::cout << "    after make_shared : use_count=" << p1.use_count() << '\n';

    {
        auto p2 = p1;                    // copy: atomic increment
        std::cout << "    after copy        : use_count=" << p1.use_count() << '\n';

        auto p3 = p1;
        std::cout << "    after 2nd copy    : use_count=" << p1.use_count() << '\n';

        std::weak_ptr<Node> w = p1;      // weak: does NOT affect use_count
        // <<< BREAKPOINT >>> here. WATCH:
        //      p1.use_count()        -> 3
        //      w.use_count()         -> 3
        //      w.expired()           -> false
        //      p1                    -> the pretty-printer shows
        //                               "(use count 3, weak count 2)"
        std::cout << "    after weak_ptr    : use_count=" << p1.use_count()
                  << " (unchanged), weak expired=" << w.expired() << '\n';

        auto p4 = std::move(p1);         // MOVE: count unchanged, p1 nulled
        std::cout << "    after move        : use_count=" << p4.use_count()
                  << ", p1 is " << (p1 ? "non-null" : "null") << '\n';
        p1 = p4;
    }

    std::cout << "    back in outer scope: use_count=" << p1.use_count() << '\n';
    // The Node dies when p1 goes out of scope.
}

// ---------------------------------------------------------------------
//  CASE 3 - THE CYCLE. The destructors never run.
// ---------------------------------------------------------------------
void case_cycle()
{
    std::cout << "\n--- CASE 3: a shared_ptr cycle ---\n";

    {
        auto parent = std::make_shared<Node>("cycle-parent");
        auto child  = std::make_shared<Node>("cycle-child");

        parent->children.push_back(child);   // parent -> child (count 2)
        child->parent = parent;              // child -> parent (count 2)

        // <<< BREAKPOINT >>> here. WATCH:
        //      parent.use_count()               -> 2
        //      child.use_count()                -> 2
        //      parent->children[0].use_count()  -> 2
        //      child->parent.use_count()        -> 2
        //
        // Two local shared_ptrs, two internal shared_ptrs. When the
        // locals go out of scope each count drops to 1, not 0.
        std::cout << "    inside scope: parent.use_count()=" << parent.use_count()
                  << " child.use_count()=" << child.use_count() << '\n';
    }

    // <<< BREAKPOINT >>> here. The scope ended. Check the console:
    // NO ~Node messages appeared. g_live_nodes is still 2.
    std::cout << "    after scope: live nodes = " << g_live_nodes
              << "   <-- should be 0. THE CYCLE LEAKED.\n";
}

// ---------------------------------------------------------------------
//  CASE 4 - the fix: weak_ptr for the back-link.
// ---------------------------------------------------------------------
void case_cycle_fixed()
{
    std::cout << "\n--- CASE 4: the same graph with a weak parent link ---\n";

    {
        auto parent = std::make_shared<GoodNode>("good-parent");
        auto child  = std::make_shared<GoodNode>("good-child");

        parent->children.push_back(child);
        child->parent = parent;            // weak: does NOT increment

        // <<< BREAKPOINT >>> here. WATCH:
        //      parent.use_count()         -> 1  (only the local)
        //      child.use_count()          -> 2  (local + parent's vector)
        //      child->parent.use_count()  -> 1
        //      child->parent.expired()    -> false
        std::cout << "    parent.use_count()=" << parent.use_count()
                  << " child.use_count()=" << child.use_count() << '\n';

        // Using a weak_ptr: you must lock() it, which both checks
        // liveness and gives you a temporary strong reference.
        if (auto p = child->parent.lock()) {
            std::cout << "    child's parent is still alive: " << p->name
                      << " (locking bumped use_count to " << p.use_count()
                      << " temporarily)\n";
        }
    }

    std::cout << "    after scope: live GoodNodes = " << g_live_good
              << "   <-- correct, everything destroyed\n";
}

// ---------------------------------------------------------------------
//  CASE 5 - the classic mistakes.
// ---------------------------------------------------------------------
void case_mistakes()
{
    std::cout << "\n--- CASE 5: classic smart pointer mistakes ---\n";

    // MISTAKE 1: two independent control blocks for one object.
    {
        Node* raw = new Node("double-owned");
        std::shared_ptr<Node> s1(raw);
        // std::shared_ptr<Node> s2(raw);   // <-- UNCOMMENT TO SEE A
        //                                   //     DOUBLE FREE. Each has
        //                                   //     its own count of 1.
        std::cout << "    s1.use_count()=" << s1.use_count()
                  << "  (constructing a second shared_ptr from the same\n"
                     "     raw pointer creates a SECOND control block ->\n"
                     "     double free. Always use make_shared.)\n";
    }

    // MISTAKE 2: shared_ptr to a stack object.
    {
        // Node local("stack-node");
        // std::shared_ptr<Node> bad(&local);   // <-- deletes a stack address
        std::cout << "    never construct a shared_ptr from &stack_object\n";
    }

    // MISTAKE 3: .get() escaping the smart pointer's lifetime.
    Node* escaped = nullptr;
    {
        auto sp = std::make_shared<Node>("escaping");
        escaped = sp.get();          // a raw pointer with no ownership
    }
    // <<< BREAKPOINT >>> here. `escaped` is dangling - the shared_ptr
    // died at the brace. .get() is how you leave the safety of smart
    // pointers; do it only for a call that does not store the pointer.
    std::cout << "    `escaped` is now dangling (" << (void*)escaped << ")\n";

    // MISTAKE 4: unnecessary shared_ptr copies in parameters.
    //    void f(std::shared_ptr<Node> p)        <-- atomic inc + dec
    //    void f(const std::shared_ptr<Node>& p) <-- free, use this
    //    void f(Node& n)                        <-- better still: say
    //                                               you do not own it
    std::cout << "    pass shared_ptr by const& (or pass T& when the\n"
                 "    callee does not participate in ownership)\n";
}

// ---------------------------------------------------------------------
//  CASE 6 - custom deleters: RAII for things that are not memory.
// ---------------------------------------------------------------------
void case_custom_deleter()
{
    std::cout << "\n--- CASE 6: custom deleters ---\n";

    // A FILE* managed by unique_ptr. The deleter type is part of the
    // unique_ptr's type, so there is zero runtime overhead.
    auto closer = [](std::FILE* f) {
        if (f) { std::cout << "    closing FILE*\n"; std::fclose(f); }
    };
    std::unique_ptr<std::FILE, decltype(closer)> fp(
        std::fopen("/dev/null", "w"), closer);

    std::cout << "    FILE* is " << (fp ? "open" : "null")
              << " and will be closed automatically\n";

    // shared_ptr's deleter is type-erased into the control block, so
    // the shared_ptr type itself does not change.
    std::shared_ptr<int> arr(new int[10], [](int* p) {
        std::cout << "    deleting array with delete[]\n";
        delete[] p;
    });
    arr.get()[0] = 1;
}

int main()
{
    case_unique_ptr();
    case_shared_count();
    case_cycle();
    case_cycle_fixed();
    case_mistakes();
    case_custom_deleter();

    std::cout << "\n=== at exit: live Node=" << g_live_nodes
              << " (leaked by the cycle), live GoodNode=" << g_live_good
              << " (clean) ===\n";
    return 0;
}
