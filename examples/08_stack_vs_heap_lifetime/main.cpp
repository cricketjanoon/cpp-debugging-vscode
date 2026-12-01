// =====================================================================
//  EXAMPLE 08 - Object lifetime: stack frames, dangling references,
//               and why your vector element moved
// =====================================================================
//
//  "LIFETIME" IS THE CENTRAL CONCEPT OF C++
//  ----------------------------------------
//  Every object exists over a span of time. Touching it outside that
//  span is undefined behaviour. There is no garbage collector to save
//  you and, crucially, no runtime check: the memory is usually still
//  mapped and readable, so the program just keeps going with wrong data.
//
//  THE THREE STORAGE DURATIONS
//
//    AUTOMATIC (stack)   lives from its declaration to the closing brace
//                        of its scope. Destroyed in reverse order of
//                        construction. The memory is reused by the very
//                        next function call.
//
//    DYNAMIC (heap)      lives from `new` to `delete` (or from the
//                        smart pointer's construction to its last owner
//                        going away). You control it; you can get it
//                        wrong.
//
//    STATIC              globals, `static` locals, string literals.
//                        Lives for the whole program.
//
//  WHY STACK DANGLING IS SO DECEPTIVE
//  A returned stack address points into the current stack frame region.
//  It is still perfectly mapped memory. Reading it gives you whatever
//  the NEXT function call wrote there. So:
//
//      print(get_name());         // often "works"
//      print(get_name()); log();  // now it is garbage
//
//  The behaviour depends on what else you call. That is why this bug
//  "appears" when someone adds a harmless logging line.
//
//  WATCH FOR: ASAN_OPTIONS=detect_stack_use_after_return=1 catches
//  exactly this and is enabled in the sanitized launch config.
// =====================================================================

#include <iostream>
#include <string>
#include <vector>
#include <functional>
#include <cstdio>
#include <cstring>

// ---------------------------------------------------------------------
//  BUG 1 - returning the address of a local.
//  GCC warns (-Wreturn-local-addr). The warning IS the lesson.
// ---------------------------------------------------------------------
const char* make_greeting_bad(const std::string& who)
{
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "hello, %s!", who.c_str());

    // <<< BREAKPOINT >>> here. In VARIABLES, note the address of
    // `buffer` - something like 0x7ffd.... Remember it.
    return buffer;          // <-- buffer dies at the closing brace
}

// The fix, for comparison. Same address question, different answer.
std::string make_greeting_good(const std::string& who)
{
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "hello, %s!", who.c_str());
    return std::string(buffer);     // a COPY escapes, not the address
}

// A function whose only job is to scribble on the stack, so you can see
// the dangling data get overwritten.
long stomp_the_stack()
{
    volatile long junk[16];
    for (int i = 0; i < 16; ++i) junk[i] = 0x4141414141414141L;  // "AAAA..."
    long s = 0;
    for (int i = 0; i < 16; ++i) s += junk[i];
    return s;
}

// ---------------------------------------------------------------------
//  BUG 2 - a reference into a vector, invalidated by growth.
//
//  std::vector guarantees contiguous storage. When it runs out of
//  capacity it allocates a BIGGER block, moves everything across, and
//  frees the old one. Every pointer, reference and iterator into the
//  old block is now dangling.
//
//  This is the most common lifetime bug in modern C++, because the
//  code that holds the reference and the code that calls push_back()
//  are usually in different functions written by different people.
// ---------------------------------------------------------------------
struct Node {
    int         id;
    std::string label;
};

void bug_vector_reallocation()
{
    std::cout << "\n--- BUG 2: reference invalidated by vector growth ---\n";

    std::vector<Node> nodes;
    nodes.reserve(4);                  // capacity 4
    nodes.push_back({ 1, "alpha" });
    nodes.push_back({ 2, "beta"  });

    Node& first = nodes[0];            // a reference into the buffer

    // <<< BREAKPOINT >>> here.
    // WATCH these, they are the whole story:
    //      nodes.size()
    //      nodes.capacity()
    //      nodes.data()        <- the buffer's address
    //      &first              <- should equal nodes.data()
    std::cout << "before: data=" << static_cast<void*>(nodes.data())
              << " &first=" << static_cast<void*>(&first)
              << " size=" << nodes.size()
              << " cap=" << nodes.capacity()
              << " first.label=" << first.label << '\n';

    nodes.push_back({ 3, "gamma" });
    nodes.push_back({ 4, "delta" });
    nodes.push_back({ 5, "epsilon" });   // size 5 > capacity 4 -> REALLOCATE

    // <<< BREAKPOINT >>> here.
    // nodes.data() has CHANGED. &first has not. `first` now refers to
    // freed memory. Expand `first` in VARIABLES: often still readable,
    // often still says "alpha", and completely invalid.
    std::cout << "after:  data=" << static_cast<void*>(nodes.data())
              << " &first=" << static_cast<void*>(&first)
              << " size=" << nodes.size()
              << " cap=" << nodes.capacity() << '\n';
    std::cout << "first.label (DANGLING) = " << first.label << '\n';
}

// ---------------------------------------------------------------------
//  BUG 3 - a pointer into a temporary.
//  The temporary std::string is destroyed at the end of the full
//  expression - i.e. at the semicolon. The char* outlives it by a line.
// ---------------------------------------------------------------------
std::string build_path(const std::string& dir, const std::string& file)
{
    return dir + "/" + file;
}

void bug_temporary_lifetime()
{
    std::cout << "\n--- BUG 3: pointer into a destroyed temporary ---\n";

    // The temporary returned by build_path() dies at the ';'.
    const char* path = build_path("/var/log", "app.log").c_str();   // <-- BUG

    // <<< BREAKPOINT >>> here. `path` holds a heap address whose block
    // was already freed. Print it and see what you get today.
    std::cout << "path = " << static_cast<const void*>(path) << '\n';
    std::cout << "contents: " << path << "   <-- undefined behaviour\n";

    // The fix: keep the string alive.
    std::string kept = build_path("/var/log", "app.log");
    const char* ok = kept.c_str();
    std::cout << "fixed:    " << ok << '\n';
}

// ---------------------------------------------------------------------
//  BUG 4 - a lambda capturing a local by reference, stored for later.
//  The classic "callback outlives its data" bug.
// ---------------------------------------------------------------------
std::function<int()> make_counter_bad()
{
    int count = 0;
    // [&] captures `count` BY REFERENCE. `count` dies when this returns.
    return [&]() { return ++count; };          // <-- BUG
}

std::function<int()> make_counter_good()
{
    int count = 0;
    // [=] / explicit copy capture: the lambda owns its own copy.
    return [count]() mutable { return ++count; };
}

void bug_lambda_capture()
{
    std::cout << "\n--- BUG 4: lambda capturing a dead local by reference ---\n";

    auto bad = make_counter_bad();

    // <<< BREAKPOINT >>> here, then F10 over each call.
    // The numbers will be nonsense, and WILL CHANGE depending on what
    // ran in between - call stomp_the_stack() between them to prove it.
    std::cout << "bad():  " << bad() << '\n';
    std::cout << "stomp:  " << stomp_the_stack() << '\n';
    std::cout << "bad():  " << bad() << "   <-- should have been 2\n";

    auto good = make_counter_good();
    std::cout << "good(): " << good() << '\n';
    std::cout << "good(): " << good() << '\n';
}

int main()
{
    std::cout << "--- BUG 1: returning the address of a local ---\n";

    const char* g = make_greeting_bad("world");

    // <<< BREAKPOINT >>> here. `g` holds a 0x7ff... stack address.
    // Step over the next two lines one at a time and watch the string
    // change from "hello, world!" to garbage as the stack is reused.
    std::cout << "immediately: " << g << '\n';
    long s = stomp_the_stack();
    std::cout << "after stomp: " << g << "   (sum=" << s << ")\n";

    std::string good = make_greeting_good("world");
    std::cout << "the fix:     " << good << '\n';

    bug_vector_reallocation();
    bug_temporary_lifetime();
    bug_lambda_capture();
    return 0;
}
