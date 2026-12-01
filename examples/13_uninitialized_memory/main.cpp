// =====================================================================
//  EXAMPLE 13 - Uninitialised memory: the bug that changes when you
//               look at it
// =====================================================================
//
//  WHAT "UNINITIALISED" MEANS
//  --------------------------
//  C++ does not zero your variables. Allocating an object means
//  reserving bytes; those bytes contain whatever was there before.
//  For a stack local, that is the remains of the previous function
//  call. For heap memory, it is the remains of whatever was freed.
//
//  Reading an uninitialised value is UNDEFINED BEHAVIOUR, not merely
//  "you get a random number". The compiler is allowed to assume it
//  never happens, which means it can delete the branch you wrote to
//  handle it. That is why these bugs behave differently at -O0 and -O2.
//
//  WHY IT IS THE MOST FRUSTRATING BUG CLASS
//    - It is not reproducible. The garbage depends on what ran before.
//    - It changes when you add a print statement, because the print
//      statement changes what was on the stack.
//    - It often works in Debug and fails in Release, or the reverse.
//    - Attaching a debugger can make it disappear (the debugger changes
//      the environment, the stack layout, the allocator behaviour).
//
//  WHICH THINGS ARE AND ARE NOT ZEROED - memorise this table
//
//      int x;                    // INDETERMINATE (function scope)
//      int x{};                  // zero
//      int x = 0;                // zero
//      static int x;             // zero (static storage is zeroed)
//      int g;                    // zero (global = static storage)
//      int a[10];                // INDETERMINATE
//      int a[10] = {};           // all zero
//      int a[10] = {1};          // a[0]=1, rest ZERO
//      new int;                  // INDETERMINATE
//      new int();                // zero
//      new int[10];              // INDETERMINATE
//      new int[10]();            // all zero
//      malloc(n);                // INDETERMINATE
//      calloc(n, s);             // zero
//      struct S { int a; };      //
//        S s;                    // INDETERMINATE
//        S s{};                  // zero-initialised
//      std::vector<int> v(10);   // zero (vector value-initialises)
//      std::string s;            // always valid, always empty
//
//  THE TOOLS
//    Valgrind memcheck --track-origins=yes
//        Tracks every bit's "definedness" and tells you WHERE the
//        undefined value came from. This is the best tool for the job
//        and needs no rebuild.
//    MemorySanitizer (-fsanitize=memory)
//        Faster, but Clang-only and requires that ALL your libraries,
//        including libstdc++, are instrumented. Rarely practical.
//    -Wmaybe-uninitialized / -Wuninitialized
//        The compiler catches the easy cases. Free. Turn warnings into
//        errors.
//    Deliberate poisoning
//        memset your structs to 0xCD in debug builds, so that garbage
//        is recognisable and deterministic instead of random.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <cstring>
#include <cstdlib>
#include <cstdio>

// ---------------------------------------------------------------------
//  A struct whose fields are routinely forgotten.
// ---------------------------------------------------------------------
struct Options {
    int   max_retries;
    int   timeout_ms;
    bool  verbose;
    bool  dry_run;
    char  label[16];
};

// ---------------------------------------------------------------------
//  Helper that deliberately dirties the stack with a recognisable
//  pattern, so you can SEE the leftovers being inherited.
// ---------------------------------------------------------------------
static void dirty_the_stack()
{
    volatile long junk[24];
    for (int i = 0; i < 24; ++i)
        junk[i] = 0x0BADF00D0BADF00DL;
    (void)junk;
}

// ---------------------------------------------------------------------
//  CASE 1 - a partially initialised struct.
//  The author set the fields they cared about and forgot the rest.
// ---------------------------------------------------------------------
Options build_options_bad()
{
    Options o;                  // <-- no initialiser: all fields garbage
    o.max_retries = 3;
    o.timeout_ms  = 5000;
    // BUG: verbose, dry_run and label are never set.
    return o;
}

Options build_options_good()
{
    Options o{};                // <-- value-initialised: everything zero
    o.max_retries = 3;
    o.timeout_ms  = 5000;
    std::strncpy(o.label, "default", sizeof o.label - 1);
    return o;
}

// ---------------------------------------------------------------------
//  CASE 2 - the accumulator that was never zeroed.
//  At -O0 this usually gives a huge wrong number. At -O2 the compiler
//  may legally do something stranger.
// ---------------------------------------------------------------------
int sum_scores(const std::vector<int>& scores)
{
    int total;                  // <-- BUG: not initialised to 0
    for (int s : scores) total += s;
    return total;
}

// ---------------------------------------------------------------------
//  CASE 3 - the conditionally-initialised variable.
//  The compiler's -Wmaybe-uninitialized exists for exactly this.
// ---------------------------------------------------------------------
int classify(int value, bool& ok)
{
    int category;

    if (value < 0)        category = -1;
    else if (value < 100) category = 0;
    else if (value < 1000) category = 1;
    // BUG: no else. value >= 1000 leaves `category` indeterminate.

    ok = true;
    return category;
}

// ---------------------------------------------------------------------
//  CASE 4 - uninitialised heap memory.
//  `new T[n]` does NOT zero. `new T[n]()` does.
// ---------------------------------------------------------------------
void case_heap()
{
    std::cout << "\n--- CASE 4: uninitialised heap memory ---\n";

    // Dirty the heap first: allocate, scribble, free. The next
    // allocation of the same size very likely gets the same block back.
    {
        int* scratch = new int[64];
        for (int i = 0; i < 64; ++i) scratch[i] = 0x0BADF00D;
        delete[] scratch;
    }

    int* a = new int[64];        // NOT zeroed
    int* b = new int[64]();      // zeroed

    // <<< BREAKPOINT >>> here. In the DEBUG CONSOLE:
    //     -exec p *a@16
    //     -exec p/x *a@16
    //     -exec p *b@16
    // `a` will very likely show 0x0badf00d repeated. `b` is all zeros.
    std::printf("  new int[64]   -> a[0]=0x%08X a[1]=0x%08X a[2]=0x%08X\n",
                a[0], a[1], a[2]);
    std::printf("  new int[64]() -> b[0]=0x%08X b[1]=0x%08X b[2]=0x%08X\n",
                b[0], b[1], b[2]);

    unsigned char* m = static_cast<unsigned char*>(std::malloc(32));
    unsigned char* c = static_cast<unsigned char*>(std::calloc(32, 1));
    std::printf("  malloc(32)    -> m[0]=0x%02X m[1]=0x%02X\n", m[0], m[1]);
    std::printf("  calloc(32,1)  -> c[0]=0x%02X c[1]=0x%02X\n", c[0], c[1]);

    delete[] a; delete[] b; std::free(m); std::free(c);
}

// ---------------------------------------------------------------------
//  THE DEFENSIVE TECHNIQUE: poison instead of leaving it to chance.
//  0xCD is Microsoft's debug-heap fill for "clean memory"; 0xDD is
//  "dead memory". Pick patterns that are (a) obviously not valid data,
//  (b) an invalid pointer if interpreted as one, (c) recognisable at a
//  glance in a hex dump.
// ---------------------------------------------------------------------
template <typename T>
static void poison(T& obj)
{
#ifndef NDEBUG
    std::memset(&obj, 0xCD, sizeof obj);
#else
    (void)obj;
#endif
}

int main()
{
    std::cout << "=== CASE 1: partially initialised struct ===\n";

    dirty_the_stack();
    Options bad = build_options_bad();

    // <<< BREAKPOINT >>> here. Expand `bad` in VARIABLES.
    // max_retries and timeout_ms are correct. Look at `verbose`,
    // `dry_run` and `label`: junk, and possibly 0x0BADF00D fragments
    // left by dirty_the_stack().
    std::printf("  bad : retries=%d timeout=%d verbose=%d dry_run=%d label='%.16s'\n",
                bad.max_retries, bad.timeout_ms,
                (int)bad.verbose, (int)bad.dry_run, bad.label);

    Options good = build_options_good();
    std::printf("  good: retries=%d timeout=%d verbose=%d dry_run=%d label='%s'\n",
                good.max_retries, good.timeout_ms,
                (int)good.verbose, (int)good.dry_run, good.label);

    // The poisoning technique in action.
    Options poisoned;
    poison(poisoned);
    std::printf("  poisoned: retries=%d (0x%08X) - unmistakably wrong\n",
                poisoned.max_retries, poisoned.max_retries);

    std::cout << "\n=== CASE 2: uninitialised accumulator ===\n";
    std::vector<int> scores{ 10, 20, 30, 40 };
    dirty_the_stack();
    std::cout << "  sum_scores = " << sum_scores(scores)
              << "   (expected 100)\n";
    std::cout << "  run this program several times - the number changes\n";

    std::cout << "\n=== CASE 3: conditionally initialised ===\n";
    bool ok = false;
    for (int v : { -5, 42, 500, 5000 }) {
        dirty_the_stack();
        int c = classify(v, ok);
        std::cout << "  classify(" << v << ") = " << c
                  << (v >= 1000 ? "   <-- indeterminate!" : "") << '\n';
    }

    case_heap();

    std::cout << "\nRun under valgrind --track-origins=yes. See README.\n";
    return 0;
}
