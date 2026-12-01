// =====================================================================
//  EXAMPLE 22 - Recursion, deep stacks, and stack overflow
// =====================================================================
//
//  THE STACK IS A FIXED-SIZE BUFFER
//  --------------------------------
//  Each thread gets a stack with a hard limit. On Linux:
//      main thread   : `ulimit -s`, usually 8192 KB (8 MB)
//      other threads : set by pthread_attr_setstacksize, default 8 MB
//
//  The kernel maps a guard page just past the end. Touching it raises
//  SIGSEGV. That is a stack overflow: not "the stack grew too big" but
//  "you walked into the guard page".
//
//  WHY IT IS CONFUSING IN A DEBUGGER
//    1. The faulting address is a STACK address (0x7ff...), so it looks
//       like an ordinary null/wild pointer bug.
//    2. The call stack has 100,000 identical frames. VS Code shows the
//       first 20 and you cannot see the bottom.
//    3. The crash is inside the function PROLOGUE (`push rbp` or
//       `sub rsp, N`) - before any of your code in that frame runs.
//
//  THE RECOGNITION RULE
//    SIGSEGV + an enormous call stack of repeating frames + a faulting
//    address just below $rsp = stack overflow. Nothing else looks like
//    that.
//
//  HOW MUCH STACK DOES A FRAME COST?
//    Frame size = parameters + locals + saved registers + alignment.
//    A function with a `char buf[4096]` local uses 4 KB PER CALL. With
//    an 8 MB stack that is ~2000 levels of recursion. With no large
//    locals you might manage 200,000.
//    You can MEASURE it - see measure_frame_size() below.
//
//  THE FIXES, IN ORDER OF PREFERENCE
//    1. Make it iterative with an explicit std::vector as the stack.
//       No limit but memory, and you can inspect the stack as data.
//    2. Add a depth limit and throw. Always do this when the depth is
//       driven by untrusted input - a deeply nested JSON document is a
//       classic denial-of-service vector.
//    3. Tail-call optimisation (-O2 may turn tail recursion into a
//       loop) - but NEVER rely on it: it is not guaranteed, and it does
//       not happen at -O0, so your debug build overflows where release
//       does not.
//    4. Increase the stack (`ulimit -s`, or pthread attributes). A last
//       resort that moves the cliff rather than removing it.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <stdexcept>
#include <cstring>
#include <cstdint>
#include <sys/resource.h>

static long g_depth_reached = 0;

// ---------------------------------------------------------------------
//  Measure one frame's stack cost by comparing addresses across a call.
//  Crude but exact enough, and a genuinely useful trick.
// ---------------------------------------------------------------------
static const char* g_outer_addr = nullptr;

static void inner_probe()
{
    char here;
    std::ptrdiff_t delta = g_outer_addr - &here;
    std::cout << "  one frame of this shape costs about " << delta
              << " bytes of stack\n";
}

static void measure_frame_size()
{
    char here;
    g_outer_addr = &here;
    inner_probe();
}

// ---------------------------------------------------------------------
//  CASE 1 - unbounded recursion with a small frame.
// ---------------------------------------------------------------------
long recurse_small(long depth)
{
    g_depth_reached = depth;

    // <<< CONDITIONAL BREAKPOINT >>> Set one here with the condition
    //     depth == 10000
    // and inspect the CALL STACK. Then try depth == 100000.
    //
    // Also useful in the DEBUG CONSOLE while stopped:
    //     -exec bt 10                 first 10 frames
    //     -exec bt -10                LAST 10 frames (the bottom!)
    //     -exec frame 50000           jump to a specific depth
    //     -exec info frame            this frame's size and saved regs
    //     -exec p $sp                 current stack pointer
    return recurse_small(depth + 1);
}

// ---------------------------------------------------------------------
//  CASE 2 - the same recursion, but each frame holds a 4 KB buffer.
//  It overflows ~1000x sooner. This is how "it worked in testing"
//  happens: a colleague adds a local buffer and the depth limit
//  collapses.
// ---------------------------------------------------------------------
long recurse_big_frame(long depth)
{
    char scratch[4096];
    std::memset(scratch, static_cast<int>(depth & 0xFF), sizeof scratch);
    g_depth_reached = depth;
    if (static_cast<unsigned char>(scratch[0]) == 0xFFu) return depth;  // not elided
    return recurse_big_frame(depth + 1);
}

// ---------------------------------------------------------------------
//  CASE 3 - a REAL recursive algorithm with a correctness bug: the
//  base case is wrong, so it never terminates on some inputs.
//  This is far more common than deliberate infinite recursion.
// ---------------------------------------------------------------------
struct TreeNode {
    int                     value;
    std::vector<TreeNode>   children;
};

int sum_tree_buggy(const TreeNode& node, int depth = 0)
{
    int total = node.value;
    for (std::size_t i = 0; i < node.children.size(); ++i) {
        // BUG: passes `node` instead of `node.children[i]`. Infinite
        // recursion on any node that has children. A one-word typo.
        total += sum_tree_buggy(node, depth + 1);
    }
    return total;
}

int sum_tree_fixed(const TreeNode& node, int depth = 0)
{
    if (depth > 1000) throw std::runtime_error("tree too deep");
    int total = node.value;
    for (const TreeNode& c : node.children)
        total += sum_tree_fixed(c, depth + 1);
    return total;
}

// ---------------------------------------------------------------------
//  THE FIX: an explicit stack. No recursion, no limit but memory, and
//  the "call stack" becomes a data structure you can print.
// ---------------------------------------------------------------------
int sum_tree_iterative(const TreeNode& root)
{
    int total = 0;
    std::vector<const TreeNode*> stack{ &root };

    // <<< BREAKPOINT >>> here. WATCH `stack.size()` - this is your
    // recursion depth, as an ordinary variable you can inspect, log and
    // bound. That is the real advantage of the iterative form.
    while (!stack.empty()) {
        const TreeNode* n = stack.back();
        stack.pop_back();
        total += n->value;
        for (const TreeNode& c : n->children) stack.push_back(&c);
    }
    return total;
}

// ---------------------------------------------------------------------
//  Defensive: a depth guard. Use this whenever depth depends on input.
// ---------------------------------------------------------------------
class DepthGuard {
public:
    explicit DepthGuard(int& counter, int limit)
        : counter_(counter)
    {
        if (++counter_ > limit) {
            --counter_;
            throw std::runtime_error("recursion depth limit exceeded ("
                                     + std::to_string(limit) + ")");
        }
    }
    ~DepthGuard() { --counter_; }
private:
    int& counter_;
};

static int g_parse_depth = 0;

void parse_nested(const std::string& text, std::size_t& pos)
{
    DepthGuard guard(g_parse_depth, 200);      // bounded, and exception-safe
    while (pos < text.size()) {
        if (text[pos] == '[')      { ++pos; parse_nested(text, pos); }
        else if (text[pos] == ']') { ++pos; return; }
        else                       { ++pos; }
    }
}

static TreeNode make_tree(int depth, int branching)
{
    TreeNode n{ depth, {} };
    if (depth > 0)
        for (int i = 0; i < branching; ++i)
            n.children.push_back(make_tree(depth - 1, branching));
    return n;
}

int main(int argc, char** argv)
{
    // ---- what is my stack limit? ------------------------------------
    rlimit rl{};
    getrlimit(RLIMIT_STACK, &rl);
    std::cout << "=== stack facts ===\n";
    std::cout << "  RLIMIT_STACK soft = " << (rl.rlim_cur / 1024) << " KB"
              << "  hard = "
              << (rl.rlim_max == RLIM_INFINITY ? -1L
                                               : (long)(rl.rlim_max / 1024))
              << " KB\n";
    std::cout << "  (shell equivalent: ulimit -s)\n";
    measure_frame_size();

    char stack_marker;
    std::cout << "  a stack address right now: "
              << static_cast<void*>(&stack_marker) << '\n';

    // ---- a tree, summed three ways ----------------------------------
    std::cout << "\n=== recursion on a tree ===\n";
    TreeNode tree = make_tree(3, 3);
    std::cout << "  sum_tree_fixed     = " << sum_tree_fixed(tree) << '\n';
    std::cout << "  sum_tree_iterative = " << sum_tree_iterative(tree) << '\n';
    std::cout << "  (sum_tree_buggy would never return - see README)\n";

    // ---- the depth guard --------------------------------------------
    std::cout << "\n=== bounded recursion on untrusted input ===\n";
    std::string nasty(5000, '[');          // 5000 levels of nesting
    std::size_t pos = 0;
    try {
        parse_nested(nasty, pos);
        std::cout << "  parsed without hitting the limit\n";
    } catch (const std::exception& e) {
        std::cout << "  rejected safely: " << e.what() << '\n';
        std::cout << "  (without the guard this would be a crash, and on a\n"
                     "   network service, a denial-of-service vector)\n";
    }

    // ---- the actual overflow ----------------------------------------
    std::cout << "\n=== stack overflow ===\n";
    if (argc > 1 && std::string(argv[1]) == "--overflow") {
        std::cout << "  recursing until the stack dies...\n";
        std::cout.flush();
        recurse_small(0);          // SIGSEGV
    } else if (argc > 1 && std::string(argv[1]) == "--overflow-big") {
        std::cout << "  recursing with 4 KB frames...\n";
        std::cout.flush();
        recurse_big_frame(0);      // SIGSEGV much sooner
    } else {
        std::cout << "  run with --overflow or --overflow-big to crash\n"
                     "  (set \"args\" in launch.json, or use the\n"
                     "   'C++: Debug example by name (prompt)' config)\n";
    }

    std::cout << "\ndepth reached: " << g_depth_reached << '\n';
    return 0;
}
